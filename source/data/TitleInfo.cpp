#include "data/TitleInfo.hpp"

#include "config/config.hpp"
#include "control_blob.hpp"
#include "error.hpp"
#include "graphics/colors.hpp"
#include "graphics/gfxutil.hpp"
#include "logging/logger.hpp"
#include "nacp_block.hpp"
#include "nacp_compat.hpp"
#include "stringutil.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
    /// @brief Language slots to use when the system's desired language has no name.
    constexpr int PREFERRED_LANGUAGES[] = {SetLanguage_ENUS, SetLanguage_ENGB};

    /// @brief Copies the first language entry with a name into out.
    /// @param nacp NACP to read.
    /// @param out Entry to fill.
    /// @return True if a non-empty entry was found.
    bool copy_name_entry(NacpStruct &nacp, NacpLanguageEntry &out) noexcept
    {
        NacpLanguageEntry *desired{};
        const bool haveDesired = R_SUCCEEDED(nacpGetLanguageEntry(&nacp, &desired)) &&
                                 desired != nullptr && desired->name[0] != 0x00;
        if (haveDesired)
        {
            out = *desired;
            return true;
        }

        // nacpGetLanguageEntry can fail or point at an empty slot for a NACP
        // whose language block is compressed. Read the slots directly through
        // the compat helper, which inflates the 21.0.0+ layout.
        for (const int index : PREFERRED_LANGUAGES)
        {
            switch2::copy_nacp_language_entry(nacp, index, &out);
            if (out.name[0] != 0x00) { return true; }
        }

        for (int index = 0; index < static_cast<int>(switch2::NACP_LANG_SLOTS); index++)
        {
            switch2::copy_nacp_language_entry(nacp, index, &out);
            if (out.name[0] != 0x00) { return true; }
        }

        return false;
    }
} // namespace

//                      ---- Construction ----

data::TitleInfo::TitleInfo(uint64_t applicationID) noexcept
    : m_applicationID(applicationID)
{
    // This will filter from even trying to fetch control data for system titles.
    const bool isSystem = applicationID & 0x8000000000000000;

    switch2::ControlData controlData{};
    const bool hasData = !isSystem && switch2::read_control_data(m_applicationID, controlData) &&
                         TitleInfo::set_control_data(controlData);
    if (!hasData) { TitleInfo::set_fallback_title(); }

    TitleInfo::get_create_path_safe_title();
}

data::TitleInfo::TitleInfo(uint64_t applicationID, const switch2::ControlData &controlData) noexcept
    : m_applicationID(applicationID)
{
    if (!TitleInfo::set_control_data(controlData)) { TitleInfo::set_fallback_title(); }
    TitleInfo::get_create_path_safe_title();
}

//                      ---- Public functions ----

uint64_t data::TitleInfo::get_application_id() const noexcept { return m_applicationID; }

const NacpStruct *data::TitleInfo::get_nacp() const noexcept { return &m_nacp; }

const std::vector<uint8_t> &data::TitleInfo::get_icon_data() const noexcept { return m_iconData; }

bool data::TitleInfo::has_control_data() const noexcept { return m_hasData; }

const char *data::TitleInfo::get_title() const noexcept { return m_entry.name; }

const char *data::TitleInfo::get_path_safe_title() const noexcept { return m_pathSafeTitle; }

const char *data::TitleInfo::get_publisher() const noexcept { return m_entry.author; }

uint64_t data::TitleInfo::get_save_data_owner_id() const noexcept { return m_nacp.save_data_owner_id; }

int64_t data::TitleInfo::get_save_data_size(uint8_t saveType) const noexcept
{
    const NacpStruct &nacp = m_nacp;
    switch (saveType)
    {
        case FsSaveDataType_Account:   return nacp.user_account_save_data_size;
        case FsSaveDataType_Bcat:      return nacp.bcat_delivery_cache_storage_size;
        case FsSaveDataType_Device:    return nacp.device_save_data_size;
        case FsSaveDataType_Temporary: return nacp.temporary_storage_size;
        case FsSaveDataType_Cache:     return nacp.cache_storage_size;
    }

    return 0;
}

int64_t data::TitleInfo::get_save_data_size_max(uint8_t saveType) const noexcept
{
    const NacpStruct &nacp = m_nacp;
    switch (saveType)
    {
        case FsSaveDataType_Account:   return std::max(nacp.user_account_save_data_size, nacp.user_account_save_data_size_max);
        case FsSaveDataType_Bcat:      return nacp.bcat_delivery_cache_storage_size;
        case FsSaveDataType_Device:    return std::max(nacp.device_save_data_size, nacp.device_save_data_size_max);
        case FsSaveDataType_Temporary: return nacp.temporary_storage_size;
        case FsSaveDataType_Cache:     return std::max(nacp.cache_storage_size, nacp.cache_storage_data_and_journal_size_max);
    }

    return 0;
}

int64_t data::TitleInfo::get_journal_size(uint8_t saveType) const noexcept
{
    const NacpStruct &nacp = m_nacp;
    switch (saveType)
    {
        case FsSaveDataType_Account:   return nacp.user_account_save_data_journal_size;
        case FsSaveDataType_Bcat:      return nacp.bcat_delivery_cache_storage_size;
        case FsSaveDataType_Device:    return nacp.device_save_data_journal_size;
        case FsSaveDataType_Temporary: return nacp.temporary_storage_size;
        case FsSaveDataType_Cache:     return nacp.cache_storage_journal_size;
    }

    return 0;
}

int64_t data::TitleInfo::get_journal_size_max(uint8_t saveType) const noexcept
{
    const NacpStruct &nacp = m_nacp;
    switch (saveType)
    {
        case FsSaveDataType_Account:
            return std::max(nacp.user_account_save_data_journal_size, nacp.user_account_save_data_journal_size_max);
        case FsSaveDataType_Bcat:      return nacp.bcat_delivery_cache_storage_size;
        case FsSaveDataType_Device:
            return std::max(nacp.device_save_data_journal_size, nacp.device_save_data_journal_size_max);
        case FsSaveDataType_Temporary: return nacp.temporary_storage_size;
        case FsSaveDataType_Cache:
            return std::max(nacp.cache_storage_journal_size, nacp.cache_storage_data_and_journal_size_max);
    }

    return 0;
}

bool data::TitleInfo::has_save_data_type(uint8_t saveType) const noexcept
{
    const NacpStruct &nacp = m_nacp;
    switch (saveType)
    {
        case FsSaveDataType_Account: return nacp.user_account_save_data_size > 0 || nacp.user_account_save_data_size_max > 0;
        case FsSaveDataType_Bcat:    return nacp.bcat_delivery_cache_storage_size > 0;
        case FsSaveDataType_Device:  return nacp.device_save_data_size > 0 || nacp.device_save_data_size_max > 0;
        case FsSaveDataType_Cache:   return nacp.cache_storage_size > 0 || nacp.cache_storage_data_and_journal_size_max > 0;
    }

    return false;
}

sdl::SharedTexture data::TitleInfo::get_icon() const noexcept { return m_icon; }

void data::TitleInfo::set_path_safe_title(const char *newPathSafe) noexcept
{
    const size_t length = std::char_traits<char>::length(newPathSafe);
    if (length >= TitleInfo::SIZE_PATH_SAFE) { return; }

    std::memset(m_pathSafeTitle, 0x00, TitleInfo::SIZE_PATH_SAFE);
    std::memcpy(m_pathSafeTitle, newPathSafe, length);
}

void data::TitleInfo::load_icon()
{
    if (!m_iconData.empty())
    {
        const std::string textureName = stringutil::get_formatted_string("%016llX", m_applicationID);
        m_icon                        = sdl::TextureManager::load(textureName, m_iconData.data(), m_iconData.size());
        const bool decoded            = m_icon && m_icon->get() != nullptr;
        if (decoded)
        {
            // The Switch 2 path is visible in the log: a 384x384 icon proves the
            // larger control data buffer and the JPEG decode both worked.
            if (m_iconData.size() > 0x20000)
            {
                logger::log("Switch2: icon %016llX: 0x%llX bytes, %ix%i.",
                            static_cast<unsigned long long>(m_applicationID),
                            static_cast<unsigned long long>(m_iconData.size()),
                            m_icon->get_width(),
                            m_icon->get_height());
            }
            return;
        }

        logger::log("Switch2: icon %016llX failed to decode (0x%llX bytes).",
                    static_cast<unsigned long long>(m_applicationID),
                    static_cast<unsigned long long>(m_iconData.size()));
    }

    // A save-only title has no artwork. Show the low 32 bits of its application
    // id so two records that both used to read "0000" stay distinguishable; the
    // full id is still the title name.
    const uint64_t shortID = m_applicationID & 0xFFFFFFFF;
    const std::string text = stringutil::get_formatted_string("%08llX", static_cast<unsigned long long>(shortID));
    m_icon                 = gfxutil::create_generic_icon(text, 32, colors::DIALOG_DARK, colors::WHITE);
    logger::log("Switch2: generic icon for %016llX (%s).",
                static_cast<unsigned long long>(m_applicationID),
                m_hasData ? "no icon in control data" : "no control data, save-only record");
}

//                      ---- Private functions ----

bool data::TitleInfo::set_control_data(const switch2::ControlData &controlData) noexcept
{
    if (!switch2::nacp_has_name(controlData.nacp.data(), controlData.nacp.size())) { return false; }

    std::memcpy(&m_nacp, controlData.nacp.data(), sizeof(NacpStruct));
    m_iconData = controlData.icon;
    m_hasData  = true;

    if (!copy_name_entry(m_nacp, m_entry)) { return false; }

    return true;
}

void data::TitleInfo::set_fallback_title() noexcept
{
    m_hasData = false;
    m_iconData.clear();
    std::memset(&m_entry, 0x00, sizeof(m_entry));
    std::snprintf(m_entry.name, sizeof(m_entry.name), "%016lX", m_applicationID);
}

void data::TitleInfo::get_create_path_safe_title() noexcept
{
    // Check if the title has a custom output path instead.
    const bool hasCustom = config::has_custom_path(m_applicationID);
    if (hasCustom)
    {
        // Read it into our local buffer.
        config::get_custom_path(m_applicationID, m_pathSafeTitle, TitleInfo::SIZE_PATH_SAFE);
        return;
    }

    // This is whether or not to use the title ID. It's used to bypass the English check.
    const bool useTitleId = config::get_by_key(config::keys::USE_TITLE_IDS);
    const bool useEnglish = config::get_by_key(config::keys::ENGLISH_SAFE_TITLES);

    // Grab the English title in case it's needed.
    const char *englishTitle{};
    const bool hasEnglish = TitleInfo::get_english_title(&englishTitle);

    // Final condition for override.
    const bool englishSafeTitle = useEnglish && hasEnglish;

    // This is our final string to use.
    const char *safeTarget = englishSafeTitle ? englishTitle : m_entry.name;

    const bool sanitized = !useTitleId && stringutil::sanitize_string_for_path(safeTarget, m_pathSafeTitle, SIZE_PATH_SAFE);
    if (useTitleId || !sanitized) { std::snprintf(m_pathSafeTitle, TitleInfo::SIZE_PATH_SAFE, "%016lX", m_applicationID); }
}

bool data::TitleInfo::get_english_title(const char **titleOut) const noexcept
{
    // These are the indexes for the english titles.
    static constexpr uint8_t ENUS_INDEX = 0;
    static constexpr uint8_t ENGB_INDEX = 1;

    // Grab the pointers to them.
    const char *enUs = switch2::nacp_language_entry(m_nacp, ENUS_INDEX)->name;
    const char *enGb = switch2::nacp_language_entry(m_nacp, ENGB_INDEX)->name;

    // If they're both empty, return false.
    if (enUs[0] == 0x00 && enGb[0] == 0x00) { return false; }

    // Get the length. Assign whichever is longer.
    const size_t enUsLength = std::char_traits<char>::length(enUs);
    const size_t enGbLength = std::char_traits<char>::length(enGb);

    // Assign whichever is longer. EnUS wins on match.
    *titleOut = enUsLength >= enGbLength ? enUs : enGb;

    return true;
}
