#include "data/DataContext.hpp"

#include "config/config.hpp"
#include "control_blob.hpp"
#include "error.hpp"
#include "fs/fs.hpp"
#include "logging/logger.hpp"
#include "strings/strings.hpp"
#include "stringutil.hpp"

#include <cstring>

namespace
{
    /// @brief This is the path to the cache file.
    constexpr std::string_view PATH_CACHE_FILE = "sdmc:/config/JKSV/cache.zip";

    /// @brief Size of the NACP stored at the start of every cache/SVI entry.
    constexpr size_t SIZE_NACP = switch2::CONTROL_NACP_SIZE;

    /// @brief Size of libnx's legacy NACP + 128 KiB icon payload.
    constexpr size_t SIZE_CTRL_DATA_LEGACY = sizeof(NsApplicationControlData);

    /// @brief Size of the magic and application ID that prefix every SVI entry.
    constexpr size_t SIZE_SVI_HEADER = sizeof(uint32_t) + sizeof(uint64_t);

    /// @brief Size of the icon size field in a Switch 2 SVI entry.
    constexpr size_t SIZE_SVI_ICON_SIZE = sizeof(uint32_t);
}

//                      ---- Public functions ----

bool data::DataContext::load_create_users(sys::Task *task)
{
    static constexpr int32_t MAX_SWITCH_ACCOUNTS = 8;

    static constexpr AccountUid ID_SYSTEM_USER = {FsSaveDataType_System};
    static constexpr AccountUid ID_BCAT_USER   = {FsSaveDataType_Bcat};
    static constexpr AccountUid ID_DEVICE_USER = {FsSaveDataType_Device};
    static constexpr AccountUid ID_CACHE_USER  = {FsSaveDataType_Cache};

    static constexpr const char *systemSafe = "System";
    static constexpr const char *bcatSafe   = "BCAT";
    static constexpr const char *deviceSafe = "Device";
    static constexpr const char *cacheSafe  = "Cache";

    if (error::is_null(task) || !m_users.empty()) { return false; }

    const bool emplaceDevice = config::get_by_key(config::keys::SHOW_DEVICE_USER);
    const bool emplaceBCAT   = config::get_by_key(config::keys::SHOW_BCAT_USER);
    const bool emplaceCache  = config::get_by_key(config::keys::SHOW_CACHE_USER);
    const bool emplaceSystem = config::get_by_key(config::keys::SHOW_SYSTEM_USER);

    const char *statusLoading  = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 0);
    const char *statusCreating = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 1);
    const char *systemName     = strings::get_by_name(strings::names::SAVE_DATA_TYPES, 0);
    const char *bcatName       = strings::get_by_name(strings::names::SAVE_DATA_TYPES, 2);
    const char *deviceName     = strings::get_by_name(strings::names::SAVE_DATA_TYPES, 3);
    const char *cacheName      = strings::get_by_name(strings::names::SAVE_DATA_TYPES, 5);
    task->set_status(statusLoading);

    int total{};
    AccountUid accounts[8]{};
    const bool accountError = error::libnx(accountListAllUsers(accounts, MAX_SWITCH_ACCOUNTS, &total));
    const bool noAccounts   = total <= 0;
    if (accountError || noAccounts) { return false; }

    {
        std::lock_guard userGuard{m_userMutex};
        for (int i = 0; i < total; i++) { m_users.emplace_back(accounts[i], FsSaveDataType_Account); }

        task->set_status(statusCreating);
        if (emplaceDevice) { m_users.emplace_back(ID_DEVICE_USER, deviceName, deviceSafe, FsSaveDataType_Device); }
        if (emplaceBCAT) { m_users.emplace_back(ID_BCAT_USER, bcatName, bcatSafe, FsSaveDataType_Bcat); }
        if (emplaceCache) { m_users.emplace_back(ID_CACHE_USER, cacheName, cacheSafe, FsSaveDataType_Cache); }
        if (emplaceSystem) { m_users.emplace_back(ID_SYSTEM_USER, systemName, systemSafe, FsSaveDataType_System); }
    }

    std::lock_guard iconGuard{m_iconQueueMutex};
    for (data::User &user : m_users) { m_iconQueue.push_back(&user); }

    return true;
}

void data::DataContext::load_user_save_info(sys::Task *task)
{
    if (error::is_null(task)) { return; }

    const char *statusLoadingUserInfo = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 5);

    for (data::User &user : m_users)
    {
        std::lock_guard userGuard{m_userMutex};
        {
            const char *nickname = user.get_nickname();
            std::string status   = stringutil::get_formatted_string(statusLoadingUserInfo, nickname);
            task->set_status(status);
        }
        user.load_user_data();
    }
}

void data::DataContext::get_users(data::UserList &listOut)
{
    std::lock_guard userGuard{m_userMutex};
    for (data::User &user : m_users) { listOut.push_back(&user); }
}

void data::DataContext::load_application_records(sys::Task *task)
{
    if (error::is_null(task)) { return; }

    const char *statusLoadingRecords = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 2);

    int offset{}, count{};
    NsApplicationRecord record{};

    bool listError{};
    do {
        listError = error::libnx(nsListApplicationRecord(&record, 1, offset++, &count)) || count <= 0;
        if (listError) { break; }
        if (DataContext::title_is_loaded(record.application_id)) { continue; }

        {
            std::string status = stringutil::get_formatted_string(statusLoadingRecords, record.application_id);
            task->set_status(status);
        }
        DataContext::load_title(record.application_id);
    } while (!listError);
}

bool data::DataContext::title_is_loaded(uint64_t applicationID) noexcept
{
    const bool isSystem = applicationID & 0x8000000000000000;

    std::lock_guard titleGuard{m_titleMutex};
    const bool loaded = m_titleInfo.find(applicationID) != m_titleInfo.end();
    if (!isSystem && !loaded) { m_cacheIsValid = false; }
    return loaded;
}

void data::DataContext::load_title(uint64_t applicationID)
{
    std::scoped_lock titleGuard{m_titleMutex, m_iconQueueMutex};
    m_titleInfo.try_emplace(applicationID, applicationID);
    m_iconQueue.push_back(&m_titleInfo.at(applicationID));
}

data::TitleInfo *data::DataContext::get_title_by_id(uint64_t applicationID) noexcept
{
    std::lock_guard titleGuard{m_titleMutex};
    auto findTitle = m_titleInfo.find(applicationID);
    if (findTitle == m_titleInfo.end()) { return nullptr; }
    return &findTitle->second;
}

void data::DataContext::get_title_info_list(data::TitleInfoList &listOut)
{
    std::lock_guard titleGuard{m_titleMutex};
    for (auto &[applicationID, titleInfo] : m_titleInfo) { listOut.push_back(&titleInfo); }
}

void data::DataContext::get_title_info_list_by_type(FsSaveDataType type, data::TitleInfoList &listOut)
{
    std::lock_guard titleGuard{m_titleMutex};
    for (auto &[application, titleInfo] : m_titleInfo)
    {
        if (titleInfo.has_save_data_type(type)) { listOut.push_back(&titleInfo); }
    }
}

void data::DataContext::import_svi_files(sys::Task *task)
{
    if (error::is_null(task)) { return; }

    const char *statusLoadingSvi = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 3);

    const fslib::Path sviPath{config::get_working_directory() / "svi"};
    fslib::Directory sviDir{sviPath};
    if (error::fslib(sviDir.is_open())) { return; }

    task->set_status(statusLoadingSvi);

    for (const fslib::DirectoryEntry &entry : sviDir)
    {
        const fslib::Path target{sviPath / entry};
        fslib::File sviFile{target, FsOpenMode_Read};
        if (!sviFile.is_open()) { continue; }

        uint32_t magic{};
        uint64_t applicationID{};
        const bool magicRead = sviFile.read(&magic, sizeof(uint32_t)) == static_cast<ssize_t>(sizeof(uint32_t));
        const bool idRead    = magicRead && sviFile.read(&applicationID, sizeof(uint64_t)) == static_cast<ssize_t>(sizeof(uint64_t));
        if (!magicRead || !idRead) { continue; }
        if (DataContext::title_is_loaded(applicationID)) { continue; }

        const int64_t fileSize = sviFile.get_size();
        switch2::ControlData controlData{};

        // The original layout is a NACP plus libnx's 128 KiB icon field. A
        // Switch 2 icon does not fit that, so those entries use a longer layout
        // with the icon size in front of it.
        if (magic == fs::SAVE_META_MAGIC)
        {
            const bool validSize = fileSize == static_cast<int64_t>(SIZE_SVI_HEADER + SIZE_CTRL_DATA_LEGACY);
            if (!validSize) { continue; }

            NsApplicationControlData legacy{};
            if (sviFile.read(&legacy, SIZE_CTRL_DATA_LEGACY) != static_cast<ssize_t>(SIZE_CTRL_DATA_LEGACY)) { continue; }

            std::memcpy(controlData.nacp.data(), &legacy.nacp, SIZE_NACP);
            controlData.icon.assign(legacy.icon, legacy.icon + sizeof(legacy.icon));
        }
        else if (magic == fs::SAVE_META_MAGIC_SWITCH2)
        {
            uint32_t iconSize{};
            if (sviFile.read(&iconSize, sizeof(uint32_t)) != static_cast<ssize_t>(sizeof(uint32_t))) { continue; }

            const bool validSize = iconSize <= switch2::CONTROL_ICON_SIZE_MAX &&
                                   fileSize == static_cast<int64_t>(SIZE_SVI_HEADER + SIZE_SVI_ICON_SIZE + SIZE_NACP + iconSize);
            if (!validSize) { continue; }

            if (sviFile.read(controlData.nacp.data(), SIZE_NACP) != static_cast<ssize_t>(SIZE_NACP)) { continue; }

            controlData.icon.resize(iconSize);
            if (iconSize > 0 && sviFile.read(controlData.icon.data(), iconSize) != static_cast<ssize_t>(iconSize)) { continue; }
        }
        else { continue; }

        // The old fixed-size payloads zero-pad the icon; trim it to the EOI
        // marker and drop a truncated one.
        size_t payloadSize = 0;
        if (!switch2::jpeg_payload_size(controlData.icon.data(), controlData.icon.size(), payloadSize))
        {
            controlData.icon.clear();
        }
        else { controlData.icon.resize(payloadSize); }

        std::scoped_lock multiGuard{m_iconQueueMutex, m_titleMutex};
        m_titleInfo.try_emplace(applicationID, applicationID, controlData);
        m_iconQueue.push_back(&m_titleInfo.at(applicationID));
    }
}

void data::DataContext::delete_cache()
{
    const fslib::Path cachePath{PATH_CACHE_FILE};
    const bool cacheExists = fslib::file_exists(cachePath);
    if (cacheExists) { fslib::delete_file(cachePath); };
}

bool data::DataContext::read_cache(sys::Task *task)
{
    if (error::is_null(task)) { return false; }

    m_cacheIsValid = false;
    fs::MiniUnzip cacheZip{PATH_CACHE_FILE};
    if (!cacheZip.is_open()) { return false; }

    const char *statusLoadingCache = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 4);
    task->set_status(statusLoadingCache);

    do {
        // One entry per title: NACP first, then the icon. The icon length is
        // whatever the entry carries, so a Switch 1 (0x20000) and a Switch 2
        // (up to 0x30000) icon can both be cached.
        const uint64_t entrySize = cacheZip.get_uncompressed_size();
        if (entrySize < SIZE_NACP || entrySize > switch2::CONTROL_DATA_SIZE_MAX) { continue; }

        switch2::ControlData controlData{};
        const bool nacpRead = cacheZip.read(controlData.nacp.data(), SIZE_NACP) == static_cast<ssize_t>(SIZE_NACP);
        if (!nacpRead) { continue; }

        const size_t iconSize = static_cast<size_t>(entrySize) - SIZE_NACP;
        if (iconSize > 0)
        {
            controlData.icon.resize(iconSize);
            const bool iconRead = cacheZip.read(controlData.icon.data(), iconSize) == static_cast<ssize_t>(iconSize);

            size_t payloadSize = 0;
            if (!iconRead || !switch2::jpeg_payload_size(controlData.icon.data(), controlData.icon.size(), payloadSize))
            {
                controlData.icon.clear();
            }
            else { controlData.icon.resize(payloadSize); }
        }

        std::string_view filename{cacheZip.get_filename()};
        const size_t nameBegin = filename.find_first_not_of('/');
        if (nameBegin == filename.npos) { continue; }

        filename                     = filename.substr(nameBegin);
        const uint64_t applicationID = std::strtoull(filename.data(), nullptr, 16);

        std::scoped_lock multiGuard{m_iconQueueMutex, m_titleMutex};

        m_titleInfo.try_emplace(applicationID, applicationID, controlData);
        m_iconQueue.push_back(&m_titleInfo.at(applicationID));
    } while (cacheZip.next_file());
    m_cacheIsValid = true;
    return true;
}

bool data::DataContext::write_cache(sys::Task *task)
{
    if (error::is_null(task)) { return false; }

    const fslib::Path cachePath{PATH_CACHE_FILE};
    const bool cacheExists = fslib::file_exists(cachePath);
    if (cacheExists && m_cacheIsValid) { return true; }

    fs::MiniZip cacheZip{cachePath};
    if (!cacheZip.is_open()) { return false; }

    const char *statusWritingCache = strings::get_by_name(strings::names::DATA_LOADING_STATUS, 7);
    task->set_status(statusWritingCache);

    std::lock_guard titleGuard{m_titleMutex};
    for (auto &[applicationID, titleInfo] : m_titleInfo)
    {
        if (!titleInfo.has_control_data()) { continue; }

        const NacpStruct *nacp                      = titleInfo.get_nacp();
        const std::vector<uint8_t> &icon            = titleInfo.get_icon_data();
        const std::string cacheName                 = stringutil::get_formatted_string("//%016llX", applicationID);
        const bool opened                           = cacheZip.open_new_file(cacheName);
        if (!opened) { continue; }

        const bool nacpWritten = cacheZip.write(nacp, sizeof(NacpStruct));
        const bool iconWritten = !nacpWritten || icon.empty() || cacheZip.write(icon.data(), icon.size());
        if (!nacpWritten || !iconWritten) { logger::log("Error writing control data to cache!"); }
        cacheZip.close_current_file();
    }
    m_cacheIsValid = true;

    return true;
}

void data::DataContext::process_icon_queue()
{
    std::lock_guard multiGuard{m_iconQueueMutex};
    for (data::DataCommon *common : m_iconQueue) { common->load_icon(); }
    m_iconQueue.clear();
}
