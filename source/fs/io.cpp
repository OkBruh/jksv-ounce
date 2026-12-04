#include "fs/io.hpp"

#include "BufferQueue.hpp"
#include "error.hpp"
#include "fs/SaveMetaData.hpp"
#include "fslib.hpp"
#include "logging/logger.hpp"
#include "strings/strings.hpp"
#include "stringutil.hpp"
#include "sys/sys.hpp"
#include "ui/PopMessageManager.hpp"

#include <atomic>
#include <cstring>

namespace
{
    /// @brief Number of buffers before the queue is considered full.
    constexpr int SIZE_QUEUE_LIMIT = 128;

    // Size of buffer shared between threads.
    // constexpr size_t SIZE_FILE_BUFFER = 0x600000;
    // This one is just for testing something.
    constexpr size_t SIZE_FILE_BUFFER = 0x80000;

    // clang-format off
    struct FileThreadStruct : sys::threadpool::DataStruct
    {
        BufferQueue bufferQueue{SIZE_QUEUE_LIMIT};
        fslib::File *source{};
        int64_t fileSize{};
        std::atomic_bool done{false};
        std::atomic_bool failed{false};
    };
    // clang-format on
} // namespace

static void read_thread_function(sys::threadpool::JobData jobData)
{
    auto castData = std::static_pointer_cast<FileThreadStruct>(jobData);

    auto &bufferQueue      = castData->bufferQueue;
    fslib::File &source    = *castData->source;
    const int64_t fileSize = castData->fileSize;

    for (int64_t i = 0; i < fileSize;)
    {
        auto chunkBuffer       = std::make_unique<sys::Byte[]>(SIZE_FILE_BUFFER);
        const ssize_t readSize = source.read(chunkBuffer.get(), SIZE_FILE_BUFFER);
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

void fs::copy_file(const fslib::Path &source, const fslib::Path &destination, sys::ProgressTask *task)
{
    const char *statusTemplate = strings::get_by_name(strings::names::IO_STATUSES, 0);

    fslib::File sourceFile{source, FsOpenMode_Read};
    if (error::fslib(sourceFile.is_open())) { return; }

    const int64_t sourceSize = sourceFile.get_size();
    fslib::File destFile{destination, FsOpenMode_Create | FsOpenMode_Write, sourceSize};
    if (error::fslib(destFile.is_open())) { return; }

    if (task)
    {
        const std::string sourceString = source.string();
        std::string status             = stringutil::get_formatted_string(statusTemplate, sourceString.c_str());
        task->set_status(status);
        task->reset(static_cast<double>(sourceSize));
    }

    if (sourceSize <= 0) { return; }

    auto sharedData      = std::make_shared<FileThreadStruct>();
    sharedData->source   = &sourceFile;
    sharedData->fileSize = sourceSize;
    auto &bufferQueue    = sharedData->bufferQueue;

    sys::threadpool::push_job(read_thread_function, sharedData);
    for (int64_t i = 0; i < sourceSize;)
    {
        BufferQueue::QueuePair queuePair{};
        while (!bufferQueue.get_front(queuePair))
        {
            if (sharedData->done.load(std::memory_order_acquire) && !bufferQueue.get_front(queuePair)) { break; }
            BufferQueue::default_delay();
        }
        if (!queuePair.first) { break; }

        auto &[buffer, bufferSize] = queuePair;
        if (destFile.write(buffer.get(), bufferSize) < 0)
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

void fs::copy_file_commit(const fslib::Path &source,
                          const fslib::Path &destination,
                          int64_t journalSize,
                          sys::ProgressTask *task)
{
    const int popTicks                     = ui::PopMessageManager::DEFAULT_TICKS;
    const std::string_view popCommitFailed = strings::get_by_name(strings::names::IO_POPS, 0);
    const char *copyingStatus              = strings::get_by_name(strings::names::IO_STATUSES, 0);

    fslib::File sourceFile{source, FsOpenMode_Read};
    if (error::fslib(sourceFile.is_open())) { return; }

    const int64_t sourceSize = sourceFile.get_size();
    fslib::File destFile{destination, FsOpenMode_Create | FsOpenMode_Write, sourceSize};
    if (error::fslib(destFile.is_open())) { return; }

    if (task)
    {
        const std::string sourceString = source.string();
        std::string status             = stringutil::get_formatted_string(copyingStatus, sourceString.c_str());
        task->set_status(status);
        task->reset(static_cast<double>(sourceSize));
    }

    if (sourceSize > 0)
    {
        auto sharedData      = std::make_shared<FileThreadStruct>();
        sharedData->source   = &sourceFile;
        sharedData->fileSize = sourceSize;
        auto &bufferQueue    = sharedData->bufferQueue;

        const bool needCommits = journalSize > 0;
        int64_t journalCount{};
        sys::threadpool::push_job(read_thread_function, sharedData);
        for (int64_t i = 0; i < sourceSize;)
        {
            BufferQueue::QueuePair queuePair{};
            while (!bufferQueue.get_front(queuePair))
            {
                if (sharedData->done.load(std::memory_order_acquire) && !bufferQueue.get_front(queuePair)) { break; }
                BufferQueue::default_delay();
            }
            if (!queuePair.first) { break; }

            const auto &[buffer, bufferSize] = queuePair;
            const bool needsCommit           = needCommits && journalCount + static_cast<int64_t>(bufferSize) >= journalSize;
            if (needsCommit)
            {
                destFile.close();
                const bool commitError = error::fslib(fslib::commit_data_to_file_system(destination.get_device_name()));
                // To do: Handle this better. Threads current have no way of communicating errors.
                if (commitError) { ui::PopMessageManager::push_message(popTicks, popCommitFailed); }

                destFile.open(destination, FsOpenMode_Write);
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

        // Wait for the reader thread to finish before sourceFile is destroyed.
        while (!sharedData->done.load(std::memory_order_acquire)) { BufferQueue::default_delay(); }
    }
    destFile.close();

    const bool commitError = error::fslib(fslib::commit_data_to_file_system(destination.get_device_name()));
    if (commitError) { ui::PopMessageManager::push_message(popTicks, popCommitFailed); }
}

void fs::copy_directory(const fslib::Path &source, const fslib::Path &destination, sys::ProgressTask *task)
{
    fslib::Directory sourceDir{source};
    if (error::fslib(sourceDir.is_open())) { return; }

    for (const fslib::DirectoryEntry &entry : sourceDir)
    {
        const char *filename = entry.get_filename();
        if (filename == fs::NAME_SAVE_META) { continue; }

        const fslib::Path fullSource{source / filename};
        const fslib::Path fullDest{destination / filename};
        if (!fullSource.is_valid() || !fullDest.is_valid())
        {
            logger::log("Skipping entry exceeding FS_MAX_PATH under %s: %s", source.string().c_str(), filename);
            continue;
        }
        if (entry.is_directory())
        {
            const bool destExists  = fslib::directory_exists(fullDest);
            const bool createError = !destExists && error::fslib(fslib::create_directory(fullDest));
            if (!destExists && createError) { continue; }

            fs::copy_directory(fullSource, fullDest, task);
        }
        else { fs::copy_file(fullSource, fullDest, task); }
    }
}

void fs::copy_directory_commit(const fslib::Path &source,
                               const fslib::Path &destination,
                               int64_t journalSize,
                               sys::ProgressTask *task)
{
    fslib::Directory sourceDir{source};
    if (error::fslib(sourceDir.is_open())) { return; }

    for (const fslib::DirectoryEntry &entry : sourceDir)
    {
        const char *filename = entry.get_filename();
        if (filename == fs::NAME_SAVE_META) { continue; }

        const fslib::Path fullSource{source / filename};
        const fslib::Path fullDest{destination / filename};
        if (!fullSource.is_valid() || !fullDest.is_valid())
        {
            logger::log("Skipping entry exceeding FS_MAX_PATH under %s: %s", source.string().c_str(), filename);
            continue;
        }
        if (entry.is_directory())
        {
            const bool destExists  = fslib::directory_exists(fullDest);
            const bool createError = !destExists && error::fslib(fslib::create_directory(fullDest));
            const bool commitError =
                !createError && error::fslib(fslib::commit_data_to_file_system(fullDest.get_device_name()));
            if (!destExists && (createError || commitError)) { continue; }

            fs::copy_directory_commit(fullSource, fullDest, journalSize, task);
        }
        else { fs::copy_file_commit(fullSource, fullDest, journalSize, task); }
    }
}
