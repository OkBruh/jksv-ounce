#include "fs/zip.hpp"

#include "BufferQueue.hpp"
#include "config/config.hpp"
#include "error.hpp"
#include "fs/SaveMetaData.hpp"
#include "logging/logger.hpp"
#include "strings/strings.hpp"
#include "stringutil.hpp"
#include "sys/sys.hpp"
#include "ui/PopMessageManager.hpp"

#include <atomic>
#include <cstring>
#include <ctime>

namespace
{
    /// @brief Buffer limit for queues.
    constexpr int SIZE_BUFFER_LIMIT = 128;

    /// @brief Buffer size used for writing files to ZIP.
    constexpr size_t SIZE_ZIP_BUFFER = 0x10000;

    /// @brief Buffer size used for decompressing files from ZIP.
    constexpr size_t SIZE_UNZIP_BUFFER = 0x80000;

    // Shared struct for Zip/File IO
    // clang-format off
    struct ZipReadStruct : sys::threadpool::DataStruct
    {
        fslib::File *source{};
        int64_t fileSize{};
        BufferQueue bufferQueue{SIZE_BUFFER_LIMIT};
        std::atomic_bool done{false};
        std::atomic_bool failed{false};
    };

    struct UnzipReadStruct : sys::threadpool::DataStruct
    {
        fs::MiniUnzip *unzip{};
        int64_t fileSize{};
        BufferQueue bufferQueue{SIZE_BUFFER_LIMIT};
        std::atomic_bool done{false};
        std::atomic_bool failed{false};
    };
    // clang-format on
} // namespace

// Function for reading files for Zipping.
static void zip_read_thread_function(sys::threadpool::JobData jobData)
{
    auto castData = std::static_pointer_cast<ZipReadStruct>(jobData);

    auto &bufferQueue      = castData->bufferQueue;
    fslib::File &source    = *castData->source;
    const int64_t fileSize = castData->fileSize;

    for (int64_t i = 0; i < fileSize;)
    {
        auto chunkBuffer       = std::make_unique<sys::Byte[]>(SIZE_ZIP_BUFFER);
        const ssize_t readSize = source.read(chunkBuffer.get(), SIZE_ZIP_BUFFER);
        if (readSize <= 0)
        {
            castData->failed.store(true, std::memory_order_release);
            break;
        }

        while (!bufferQueue.try_push(chunkBuffer, static_cast<size_t>(readSize)))
        {
            if (castData->failed.load(std::memory_order_acquire))
            {
                castData->done.store(true, std::memory_order_release);
                return;
            }
            BufferQueue::default_delay();
        }
        i += readSize;
    }

    castData->done.store(true, std::memory_order_release);
}

// Function for reading data from Zip to buffer.
static void unzip_read_thread_function(sys::threadpool::JobData jobData)
{
    auto castData = std::static_pointer_cast<UnzipReadStruct>(jobData);

    auto &bufferQueue      = castData->bufferQueue;
    fs::MiniUnzip &unzip   = *castData->unzip;
    const int64_t fileSize = castData->fileSize;

    for (int64_t i = 0; i < fileSize;)
    {
        auto chunkBuffer       = std::make_unique<sys::Byte[]>(SIZE_UNZIP_BUFFER);
        const ssize_t readSize = unzip.read(chunkBuffer.get(), SIZE_UNZIP_BUFFER);
        if (readSize <= 0)
        {
            castData->failed.store(true, std::memory_order_release);
            break;
        }

        while (!bufferQueue.try_push(chunkBuffer, static_cast<size_t>(readSize)))
        {
            if (castData->failed.load(std::memory_order_acquire))
            {
                castData->done.store(true, std::memory_order_release);
                return;
            }
            BufferQueue::default_delay();
        }
        i += readSize;
    }

    castData->done.store(true, std::memory_order_release);
}

void fs::copy_directory_to_zip(const fslib::Path &source, fs::MiniZip &dest, sys::ProgressTask *task)
{
    const char *ioStatus = strings::get_by_name(strings::names::IO_STATUSES, 1);

    fslib::Directory sourceDir{source};
    if (error::fslib(sourceDir.is_open())) { return; }

    for (const fslib::DirectoryEntry &entry : sourceDir)
    {
        const fslib::Path fullSource{source / entry};
        if (!fullSource.is_valid())
        {
            logger::log("Skipping entry exceeding FS_MAX_PATH under %s: %s", source.string().c_str(), entry.get_filename());
            continue;
        }
        if (entry.is_directory())
        {
            dest.add_directory(fullSource.string());
            fs::copy_directory_to_zip(fullSource, dest, task);
        }
        else
        {
            fslib::File sourceFile{fullSource, FsOpenMode_Read};
            if (error::fslib(sourceFile.is_open())) { continue; }

            const std::string sourceString = fullSource.string();
            if (!dest.open_new_file(sourceString)) { continue; }

            const int64_t fileSize = sourceFile.get_size();
            if (task)
            {
                std::string status = stringutil::get_formatted_string(ioStatus, sourceString.c_str());
                task->set_status(status);
                task->reset(static_cast<double>(fileSize));
            }

            if (fileSize > 0)
            {
                auto sharedData      = std::make_shared<ZipReadStruct>();
                sharedData->source   = &sourceFile;
                sharedData->fileSize = fileSize;
                auto &bufferQueue    = sharedData->bufferQueue;

                sys::threadpool::push_job(zip_read_thread_function, sharedData);
                for (int64_t i = 0; i < fileSize;)
                {
                    BufferQueue::QueuePair queuePair{};
                    while (!bufferQueue.get_front(queuePair))
                    {
                        if (sharedData->done.load(std::memory_order_acquire) && !bufferQueue.get_front(queuePair)) { break; }
                        BufferQueue::default_delay();
                    }
                    if (!queuePair.first) { break; }

                    auto &[buffer, bufferSize] = queuePair;
                    if (!dest.write(buffer.get(), bufferSize))
                    {
                        sharedData->failed.store(true, std::memory_order_release);
                        break;
                    }

                    i += static_cast<int64_t>(bufferSize);

                    if (task) { task->update_current(static_cast<double>(i)); }
                }

                // Wait for the reader thread to finish before sourceFile is destroyed.
                while (!sharedData->done.load(std::memory_order_acquire)) { BufferQueue::default_delay(); }
            }
            dest.close_current_file();
        }
    }
}

void fs::copy_zip_to_directory(fs::MiniUnzip &unzip, const fslib::Path &dest, int64_t journalSize, sys::ProgressTask *task)
{
    if (!unzip.reset()) { return; }
    const int popTicks          = ui::PopMessageManager::DEFAULT_TICKS;
    const char *popCommitFailed = strings::get_by_name(strings::names::IO_POPS, 0);
    const char *statusTemplate  = strings::get_by_name(strings::names::IO_STATUSES, 2);
    const bool needCommits      = journalSize > 0;

    do {
        if (unzip.get_filename() == fs::NAME_SAVE_META) { continue; }
        else if (unzip.is_directory())
        {
            // Just do this and continue.
            const fslib::Path dirPath{dest / unzip.get_filename()};
            error::fslib(fslib::create_directories_recursively(dirPath));
            continue;
        }

        fslib::Path fullDest{dest / unzip.get_filename()};
        const size_t lastDir = fullDest.find_last_of('/');
        if (lastDir == fullDest.NOT_FOUND) { continue; }

        if (lastDir > 0)
        {
            const fslib::Path dirPath{fullDest.sub_path(lastDir)};
            const bool isValid     = dirPath.is_valid();
            const bool exists      = isValid && fslib::directory_exists(dirPath);
            const bool createError = isValid && !exists && error::fslib(fslib::create_directories_recursively(dirPath));
            bool commitError       = !createError && error::fslib(fslib::commit_data_to_file_system(dirPath.get_device_name()));
            if (isValid && !exists && (createError || commitError)) { continue; }
        }

        const int64_t fileSize = unzip.get_uncompressed_size();
        fslib::File destFile{fullDest, FsOpenMode_Create | FsOpenMode_Write, fileSize};
        if (error::fslib(destFile.is_open())) { continue; }

        if (task)
        {
            std::string status = stringutil::get_formatted_string(statusTemplate, fullDest.get_filename());
            task->set_status(status);
            task->reset(static_cast<double>(fileSize));
        }

        if (fileSize > 0)
        {
            auto sharedData      = std::make_shared<UnzipReadStruct>();
            sharedData->unzip    = &unzip;
            sharedData->fileSize = fileSize;
            auto &bufferQueue    = sharedData->bufferQueue;

            int64_t journalCount{};
            sys::threadpool::push_job(unzip_read_thread_function, sharedData);
            for (int64_t i = 0; i < fileSize;)
            {
                BufferQueue::QueuePair queuePair{};
                while (!bufferQueue.get_front(queuePair))
                {
                    if (sharedData->done.load(std::memory_order_acquire) && !bufferQueue.get_front(queuePair)) { break; }
                    BufferQueue::default_delay();
                }
                if (!queuePair.first) { break; }

                auto &[buffer, bufferSize] = queuePair;
                const bool commitNeeded    = needCommits && journalCount + static_cast<int64_t>(bufferSize) >= journalSize;
                if (commitNeeded)
                {
                    destFile.close();
                    const bool commitError = error::fslib(fslib::commit_data_to_file_system(dest.get_device_name()));
                    if (commitError) { ui::PopMessageManager::push_message(popTicks, popCommitFailed); } // To do: How to recover?

                    destFile.open(fullDest, FsOpenMode_Write);
                    destFile.seek(i, destFile.BEGINNING);
                    journalCount = 0;
                }

                if (destFile.write(buffer.get(), bufferSize) < 0)
                {
                    sharedData->failed.store(true, std::memory_order_release);
                    break;
                }

                i += static_cast<int64_t>(bufferSize);
                journalCount += static_cast<int64_t>(bufferSize);

                if (task) { task->update_current(static_cast<double>(i)); }
            }

            // Wait for the reader thread to finish before advancing unzip to the next entry.
            while (!sharedData->done.load(std::memory_order_acquire)) { BufferQueue::default_delay(); }
        }
        destFile.close();

        const bool commitError = needCommits && error::fslib(fslib::commit_data_to_file_system(dest.get_device_name()));
        if (commitError) { ui::PopMessageManager::push_message(popTicks, popCommitFailed); }
    } while (unzip.next_file());
}

bool fs::zip_has_contents(const fslib::Path &zipPath)
{
    fs::MiniUnzip unzip{zipPath};
    if (!unzip.is_open()) { return false; }

    do {
        if (unzip.get_filename() != fs::NAME_SAVE_META) { return true; }
    } while (unzip.next_file());
    return false;
}
