#include "control_data.hpp"

#include "control_blob.hpp"
#include "logging/logger.hpp"

#include <switch.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
    /// @brief Storages an application's control NCA can live in.
    constexpr NcmStorageId STORAGES[] = {NcmStorageId_BuiltInUser, NcmStorageId_SdCard, NcmStorageId_GameCard};

    /// @brief Icon names to try before falling back to a directory scan.
    constexpr const char *ICON_NAMES[] = {"/icon_AmericanEnglish.dat", "/icon_BritishEnglish.dat"};

    /// @brief How many NcmContentInfo entries to ask for per IPC call.
    constexpr s32 COUNT_CONTENT_INFO = 8;

    /// @brief Marks a probe step whose prerequisite failed. Formats as "-".
    constexpr Result RESULT_SKIPPED = 0xFFFFFFFF;

    /// @brief Last title NS served. The NCM probe is self-tested against it.
    uint64_t g_lastNsTitleID{};

    /// @brief Whether the NCM self-test has run this session.
    bool g_ncmSelfTestDone{};

    /// @brief Small append-only buffer for the long per-storage log lines.
    class TextBuffer
    {
        public:
            /// @brief Appends a formatted string, ignoring overflow.
            void appendf(const char *format, ...) noexcept
            {
                if (m_used >= SIZE_BUFFER) { return; }

                const size_t remaining = SIZE_BUFFER - m_used;
                std::va_list arguments{};
                va_start(arguments, format);
                const int written = std::vsnprintf(m_buffer + m_used, remaining, format, arguments);
                va_end(arguments);

                if (written > 0) { m_used += std::min(static_cast<size_t>(written), remaining - 1); }
            }

            /// @brief Returns the buffer.
            const char *get() const noexcept { return m_buffer; }

        private:
            /// @brief Enough for every field of a probe line.
            static constexpr size_t SIZE_BUFFER = 0x600;

            char m_buffer[SIZE_BUFFER]{};
            size_t m_used{};
    };

    /// @brief One NCM probe of one storage, with every intermediate result.
    struct ProbeStep
    {
        NcmStorageId storage{};
        Result databaseResult{RESULT_SKIPPED};
        Result keyResult{RESULT_SKIPPED};
        NcmContentMetaKey key{};
        Result contentResult{RESULT_SKIPPED};
        NcmContentId contentID{};
        Result infoResult{RESULT_SKIPPED};
        s32 infoCount{};
        bool controlFound{};
        u8 attributes{};
        Result pathResult{RESULT_SKIPPED};
        char path[FS_MAX_PATH]{};
        Result mountResult{RESULT_SKIPPED};
        FsFileSystem fileSystem{};
        Result nacpResult{RESULT_SKIPPED};
        s64 nacpSize{};
        bool nacpOk{};
        Result iconResult{RESULT_SKIPPED};
        s64 iconSize{};
        bool iconOk{};
    };

    /// @brief Initializes ncm on first use.
    ///
    /// libnx does not open ncm during runtime init, and JKSV never used it
    /// before this port, so every ncm call would fail without this.
    Result ncm_init_result() noexcept
    {
        static bool initialized = false;
        static Result result{};

        if (!initialized)
        {
            result      = ncmInitialize();
            initialized = true;
            logger::log("Switch2: ncmInitialize: 0x%X.", static_cast<unsigned>(result));
        }

        return result;
    }

    bool ensure_ncm() noexcept { return R_SUCCEEDED(ncm_init_result()); }

    /// @brief Returns a readable name for the NCM results this probe can produce.
    /// Values from switchbrew's Error codes page (module 5, NCM).
    const char *result_name(Result result) noexcept
    {
        switch (R_VALUE(result))
        {
            case 0xA05:  return " NCM/ContentNotFound";
            case 0xE05:  return " NCM/ContentMetaNotFound";
            case 0x1805: return " NCM/UnknownStorage";
            case 0xDC05: return " NCM/InvalidContentMetaDatabase";
        }

        return "";
    }

    /// @brief Formats a Horizon result as hex plus module/description.
    ///
    /// Layout: bits 8-0 module, bits 21-9 description (switchbrew Error codes;
    /// libnx's R_MODULE/R_DESCRIPTION). A module-16 result is from NS.
    void format_result(Result result, char *out, size_t outSize) noexcept
    {
        if (result == RESULT_SKIPPED)
        {
            std::snprintf(out, outSize, "-");
            return;
        }

        if (result == 0)
        {
            std::snprintf(out, outSize, "0x0");
            return;
        }

        std::snprintf(out,
                      outSize,
                      "0x%X (%u/%u%s)",
                      static_cast<unsigned>(result),
                      static_cast<unsigned>(R_MODULE(result)),
                      static_cast<unsigned>(R_DESCRIPTION(result)),
                      result_name(result));
    }

    /// @brief Returns the storage name used in the log.
    const char *storage_name(NcmStorageId storage) noexcept
    {
        switch (storage)
        {
            case NcmStorageId_BuiltInUser:   return "BuiltInUser";
            case NcmStorageId_SdCard:        return "SdCard";
            case NcmStorageId_GameCard:      return "GameCard";
            case NcmStorageId_BuiltInSystem: return "BuiltInSystem";
            case NcmStorageId_None:          return "None";
            case NcmStorageId_Host:          return "Host";
            case NcmStorageId_Any:           return "Any";
        }

        return "storage?";
    }

    /// @brief Logs one complete probe line: every result the probe saw.
    void log_probe(uint64_t applicationID, const char *tag, const ProbeStep &step) noexcept
    {
        char databaseText[64]{};
        char keyText[64]{};
        char contentText[64]{};
        char infoText[64]{};
        char pathText[64]{};
        char mountText[64]{};
        char nacpText[64]{};
        char iconText[64]{};

        format_result(step.databaseResult, databaseText, sizeof(databaseText));
        format_result(step.keyResult, keyText, sizeof(keyText));
        format_result(step.contentResult, contentText, sizeof(contentText));
        format_result(step.infoResult, infoText, sizeof(infoText));
        format_result(step.pathResult, pathText, sizeof(pathText));
        format_result(step.mountResult, mountText, sizeof(mountText));
        format_result(step.nacpResult, nacpText, sizeof(nacpText));
        format_result(step.iconResult, iconText, sizeof(iconText));

        TextBuffer line;
        line.appendf("Switch2: NCM %016llX %s%s%s: ",
                     static_cast<unsigned long long>(applicationID),
                     storage_name(step.storage),
                     tag != nullptr && tag[0] != 0 ? " " : "",
                     tag != nullptr ? tag : "");

        line.appendf("db %s | ", databaseText);
        if (R_SUCCEEDED(step.keyResult))
        {
            line.appendf("key v%u type 0x%X install %u | ",
                         step.key.version,
                         static_cast<unsigned>(step.key.type),
                         static_cast<unsigned>(step.key.install_type));
        }
        else { line.appendf("key %s | ", keyText); }

        if (step.contentResult == 0)
        {
            line.appendf("content ok%s | ", step.controlFound ? "" : " (not in content info)");
            line.appendf("contentid %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X | ",
                         step.contentID.c[0], step.contentID.c[1], step.contentID.c[2], step.contentID.c[3],
                         step.contentID.c[4], step.contentID.c[5], step.contentID.c[6], step.contentID.c[7],
                         step.contentID.c[8], step.contentID.c[9], step.contentID.c[10], step.contentID.c[11],
                         step.contentID.c[12], step.contentID.c[13], step.contentID.c[14], step.contentID.c[15]);
        }
        else { line.appendf("content %s | ", contentText); }

        line.appendf("info %s n=%i attr 0x%X | ",
                     infoText,
                     step.infoCount,
                     static_cast<unsigned>(step.attributes));
        line.appendf("path %s%s%s | ",
                     pathText,
                     step.pathResult == 0 && step.path[0] != 0 ? " " : "",
                     step.pathResult == 0 ? step.path : "");
        line.appendf("mount %s | ", mountText);
        line.appendf("nacp %s 0x%llX%s | ",
                     nacpText,
                     static_cast<unsigned long long>(step.nacpSize),
                     step.nacpOk ? " ok" : "");
        line.appendf("icon %s 0x%llX%s.",
                     iconText,
                     static_cast<unsigned long long>(step.iconSize),
                     step.iconOk ? " ok" : "");

        logger::log("%s", line.get());
    }

    /// @brief Result of reading one file from an FsFileSystem.
    struct FileRead
    {
        Result result{};
        size_t size{};
        bool ok{};
    };

    /// @brief Reads a whole file from an FsFileSystem.
    FileRead read_file(FsFileSystem &fs, const char *path, size_t maxSize, std::vector<uint8_t> &out) noexcept
    {
        FileRead read{};

        FsFile file{};
        read.result = fsFsOpenFile(&fs, path, FsOpenMode_Read, &file);
        if (R_FAILED(read.result)) { return read; }

        s64 size = 0;
        read.result = fsFileGetSize(&file, &size);
        if (R_SUCCEEDED(read.result))
        {
            read.size = size > 0 ? static_cast<size_t>(size) : 0;
            const bool sizeUsable = read.size > 0 && read.size <= maxSize;
            if (sizeUsable)
            {
                out.resize(read.size);
                u64 bytesRead = 0;
                read.result   = fsFileRead(&file, 0, out.data(), out.size(), FsReadOption_None, &bytesRead);
                read.ok       = R_SUCCEEDED(read.result) && bytesRead == out.size();
                if (!read.ok) { out.clear(); }
            }
        }

        fsFileClose(&file);
        return read;
    }

    /// @brief Finds the first icon_*.dat in the mounted control filesystem.
    FileRead read_any_icon(FsFileSystem &fs, std::vector<uint8_t> &out) noexcept
    {
        FileRead read{};

        FsDir dir{};
        read.result = fsFsOpenDirectory(&fs, "/", FsDirOpenMode_ReadFiles, &dir);
        if (R_FAILED(read.result)) { return read; }

        constexpr size_t COUNT_ENTRIES = 8;
        FsDirectoryEntry entries[COUNT_ENTRIES]{};
        bool found = false;
        while (!found)
        {
            s64 count = 0;
            if (R_FAILED(fsDirRead(&dir, &count, COUNT_ENTRIES, entries)) || count <= 0) { break; }

            for (s64 i = 0; i < count && !found; i++)
            {
                const char *name    = entries[i].name;
                const size_t length = std::char_traits<char>::length(name);
                const bool isIcon   = length > 9 && std::strncmp(name, "icon_", 5) == 0 &&
                                    std::strcmp(name + (length - 4), ".dat") == 0;
                if (!isIcon) { continue; }

                const std::string path = std::string{"/"} + name;
                read                   = read_file(fs, path.c_str(), switch2::CONTROL_ICON_SIZE_MAX, out);
                found                  = read.ok;
            }
        }

        fsDirClose(&dir);
        return read;
    }

    /// @brief Reads a control NCA's icon, preferring the US English one.
    FileRead read_icon(FsFileSystem &fs, std::vector<uint8_t> &out) noexcept
    {
        FileRead read{};
        for (const char *name : ICON_NAMES)
        {
            read = read_file(fs, name, switch2::CONTROL_ICON_SIZE_MAX, out);
            if (read.ok) { return read; }
        }

        // No localized icon matched; fall back to any icon file.
        return read_any_icon(fs, out);
    }

    /// @brief Resolves a title's control content and mounts it, storage by storage.
    ///
    /// Fills and logs a ProbeStep per storage; returns true when one mounted, in
    /// which case found holds the open filesystem for the caller to read.
    bool probe_storages(uint64_t applicationID, bool verbose, const char *tag, ProbeStep &found) noexcept
    {
        if (!ensure_ncm()) { return false; }

        for (const NcmStorageId storage : STORAGES)
        {
            ProbeStep step{};
            step.storage = storage;

            NcmContentMetaDatabase database{};
            step.databaseResult = ncmOpenContentMetaDatabase(&database, storage);
            if (R_SUCCEEDED(step.databaseResult))
            {
                step.keyResult = ncmContentMetaDatabaseGetLatestContentMetaKey(&database, &step.key, applicationID);
            }

            if (step.keyResult == 0)
            {
                step.contentResult =
                    ncmContentMetaDatabaseGetContentIdByType(&database, &step.contentID, &step.key, NcmContentType_Control);
            }

            if (step.contentResult == 0)
            {
                for (s32 start = 0;; start += COUNT_CONTENT_INFO)
                {
                    NcmContentInfo info[COUNT_CONTENT_INFO]{};
                    s32 written = 0;
                    step.infoResult =
                        ncmContentMetaDatabaseListContentInfo(&database, &written, info, COUNT_CONTENT_INFO, &step.key, start);
                    if (R_FAILED(step.infoResult)) { break; }

                    step.infoCount += written;
                    for (s32 i = 0; i < written; i++)
                    {
                        if (info[i].content_type != NcmContentType_Control) { continue; }
                        step.controlFound = true;
                        step.attributes   = info[i].attr;
                    }

                    if (step.controlFound || written < COUNT_CONTENT_INFO) { break; }
                }
            }

            if (R_SUCCEEDED(step.databaseResult)) { ncmContentMetaDatabaseClose(&database); }

            if (step.contentResult == 0)
            {
                NcmContentStorage contentStorage{};
                step.pathResult = ncmOpenContentStorage(&contentStorage, storage);
                if (R_SUCCEEDED(step.pathResult))
                {
                    step.pathResult = ncmContentStorageGetPath(&contentStorage, step.path, sizeof(step.path), &step.contentID);
                }
                if (R_SUCCEEDED(step.pathResult)) { ncmContentStorageClose(&contentStorage); }
            }

            if (step.pathResult == 0)
            {
                step.mountResult = fsOpenFileSystemWithId(&step.fileSystem,
                                                          applicationID,
                                                          FsFileSystemType_ContentControl,
                                                          step.path,
                                                          static_cast<FsContentAttributes>(step.attributes & 0x0F));
                if (R_FAILED(step.mountResult) && step.attributes != 0)
                {
                    // Retry without attributes: some control NCAs carry a byte
                    // the open command rejects.
                    step.mountResult = fsOpenFileSystemWithId(
                        &step.fileSystem, applicationID, FsFileSystemType_ContentControl, step.path, FsContentAttributes_None);
                }
            }

            if (step.mountResult == 0)
            {
                found = step;
                return true;
            }

            if (verbose) { log_probe(applicationID, tag, step); }
        }

        return false;
    }

    /// @brief NCM/fsp-srv path: mounts the title's control NCA and reads its files.
    /// @param nacpOnly Keep the caller's NACP and only fetch the icon.
    /// @param verbose Log every storage and every intermediate result.
    bool read_from_ncm(uint64_t applicationID, bool nacpOnly, bool verbose, switch2::ControlData &out) noexcept
    {
        if (!ensure_ncm())
        {
            if (verbose)
            {
                logger::log("Switch2: NCM %016llX: ncm is not initialized (0x%X); no NCA fallback.",
                            static_cast<unsigned long long>(applicationID),
                            static_cast<unsigned>(ncm_init_result()));
            }
            return false;
        }

        ProbeStep found{};
        if (!probe_storages(applicationID, verbose, nullptr, found))
        {
            if (verbose)
            {
                logger::log("Switch2: NCM %016llX: no control content on BuiltInUser, SdCard or GameCard.",
                            static_cast<unsigned long long>(applicationID));
            }
            return false;
        }

        std::vector<uint8_t> nacp;
        const FileRead nacpRead = read_file(found.fileSystem, "/control.nacp", switch2::CONTROL_NACP_SIZE, nacp);
        found.nacpResult        = nacpRead.result;
        found.nacpSize          = static_cast<s64>(nacpRead.size);
        found.nacpOk            = nacpRead.ok && nacp.size() == switch2::CONTROL_NACP_SIZE &&
                       switch2::nacp_has_name(nacp.data(), nacp.size());

        std::vector<uint8_t> icon;
        const FileRead iconRead = read_icon(found.fileSystem, icon);
        found.iconResult        = iconRead.result;
        found.iconSize          = static_cast<s64>(iconRead.size);

        size_t payloadSize = 0;
        found.iconOk       = iconRead.ok && switch2::jpeg_payload_size(icon.data(), icon.size(), payloadSize);

        fsFsClose(&found.fileSystem);

        if (found.iconOk)
        {
            icon.resize(payloadSize);
            found.iconSize = static_cast<s64>(payloadSize);
            out.icon       = std::move(icon);
        }

        if (verbose) { log_probe(applicationID, nullptr, found); }

        if (nacpOnly) { return found.iconOk; }
        if (!found.nacpOk) { return false; }

        std::memcpy(out.nacp.data(), nacp.data(), switch2::CONTROL_NACP_SIZE);
        return true;
    }

    /// @brief Probes one title NS already served, to prove the NCM path works.
    ///
    /// Without this, "no control content" is one assertion with no way to tell a
    /// genuinely absent NCA from a probe that never worked.
    void run_ncm_self_test() noexcept
    {
        if (g_lastNsTitleID == 0) { return; }
        g_ncmSelfTestDone = true;

        ProbeStep found{};
        const bool mounted = probe_storages(g_lastNsTitleID, true, "self-test", found);
        if (mounted)
        {
            log_probe(g_lastNsTitleID, "self-test", found);
            logger::log("Switch2: NCM self-test %016llX (NS served it): mounted on %s - the NCM probe works.",
                        static_cast<unsigned long long>(g_lastNsTitleID),
                        storage_name(found.storage));
            fsFsClose(&found.fileSystem);
            return;
        }

        logger::log("Switch2: NCM self-test %016llX (NS served it): no control content - the NCM probe does not work here.",
                    static_cast<unsigned long long>(g_lastNsTitleID));
    }

    /// @brief One NS request at one buffer size.
    bool read_from_ns_size(uint64_t applicationID, size_t requestSize, bool tryAcdIndex, switch2::ControlData &out) noexcept
    {
        std::vector<uint8_t> buffer(requestSize);
        auto *controlData = reinterpret_cast<NsApplicationControlData *>(buffer.data());
        char resultText[64]{};

        u64 actual    = 0;
        Result result = nsGetApplicationControlData(NsApplicationControlSource_Storage,
                                                    applicationID,
                                                    controlData,
                                                    buffer.size(),
                                                    &actual);
        format_result(result, resultText, sizeof(resultText));
        logger::log("Switch2: NS control data %016llX: cmd0 result %s, requested 0x%llX, actual 0x%llX.",
                    static_cast<unsigned long long>(applicationID),
                    resultText,
                    static_cast<unsigned long long>(buffer.size()),
                    static_cast<unsigned long long>(actual));

        bool ok = R_SUCCEEDED(result);
        if (!ok && tryAcdIndex)
        {
            // [19.0.0+] variant. acd_idx 0 is the title itself; 1 is a Switch 2
            // Edition upgrade of one.
            for (u8 acdIndex = 0; acdIndex < 2 && !ok; acdIndex++)
            {
                actual          = 0;
                u32 flags       = 0;
                const Result acdResult = nsGetApplicationControlData2(NsApplicationControlSource_Storage,
                                                                      applicationID,
                                                                      controlData,
                                                                      buffer.size(),
                                                                      0,
                                                                      acdIndex,
                                                                      &actual,
                                                                      &flags);
                format_result(acdResult, resultText, sizeof(resultText));
                logger::log("Switch2: NS control data %016llX: cmd2(acd %u) result %s, actual 0x%llX, flags 0x%X.",
                            static_cast<unsigned long long>(applicationID),
                            static_cast<unsigned>(acdIndex),
                            resultText,
                            static_cast<unsigned long long>(actual),
                            static_cast<unsigned>(flags));
                ok = R_SUCCEEDED(acdResult);
            }
        }

        if (!ok || actual < switch2::CONTROL_NACP_SIZE) { return false; }

        // NS reports the real size; never read past it even though the buffer is
        // larger than the title's data.
        const size_t size = static_cast<size_t>(std::min<u64>(actual, buffer.size()));
        if (!switch2::parse_control_buffer(buffer.data(), size, out)) { return false; }

        return true;
    }

    /// @brief NS path, first at the proven size and then with room for a larger icon.
    bool read_from_ns(uint64_t applicationID, switch2::ControlData &out) noexcept
    {
        if (read_from_ns_size(applicationID, switch2::CONTROL_NS_FIRST_SIZE, true, out)) { return true; }

        logger::log("Switch2: NS control data %016llX: retrying with a 0x%llX buffer (a 384x384 icon can exceed 0x30000).",
                    static_cast<unsigned long long>(applicationID),
                    static_cast<unsigned long long>(switch2::CONTROL_DATA_SIZE_MAX));
        if (read_from_ns_size(applicationID, switch2::CONTROL_DATA_SIZE_MAX, false, out)) { return true; }

        return false;
    }
} // namespace

bool switch2::read_control_data(uint64_t applicationID, ControlData &out) noexcept
{
    if (read_from_ns(applicationID, out))
    {
        g_lastNsTitleID = applicationID;

        // A Switch 2 icon can be larger than libnx's 128 KiB field, so NS may
        // hand back a truncated one. The NACP is still the real one; only the
        // icon needs the NCA read.
        if (out.icon.empty())
        {
            ControlData iconOnly{};
            if (read_from_ncm(applicationID, true, false, iconOnly) && !iconOnly.icon.empty())
            {
                out.icon = std::move(iconOnly.icon);
            }
            else
            {
                logger::log("Switch2: control data %016llX: NS gave no usable icon and NCM could not supply one.",
                            static_cast<unsigned long long>(applicationID));
            }
        }

        logger::log("Switch2: control data %016llX: source NS, icon 0x%llX.",
                    static_cast<unsigned long long>(applicationID),
                    static_cast<unsigned long long>(out.icon.size()));
        return true;
    }

    if (!g_ncmSelfTestDone) { run_ncm_self_test(); }

    if (read_from_ncm(applicationID, false, true, out))
    {
        logger::log("Switch2: control data %016llX: source NCM, icon 0x%llX.",
                    static_cast<unsigned long long>(applicationID),
                    static_cast<unsigned long long>(out.icon.size()));
        return true;
    }

    logger::log("Switch2: control data %016llX: no control data from NS or NCM.", static_cast<unsigned long long>(applicationID));
    return false;
}
