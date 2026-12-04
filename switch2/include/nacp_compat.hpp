#pragma once
#include <switch.h>

// Switch 2 firmware 21.0.0+ can store an application's NACP language block in a
// compressed form (NacpStruct::titles_data_format == 1, NacpLanguageEntryData).
// libnx's Switch 1 NacpStruct (which JKSV's source was written against) only has
// the plain NacpLanguageEntry lang[16] array. libounce exposes the union instead,
// so JKSV's direct nacp.lang[N] accesses are replaced with these helpers.
namespace switch2
{
    /// @brief Returns the NACP language entry at index, or an empty entry if the
    /// block is compressed and cannot be inflated. The pointer is thread-local and
    /// stays valid until the next call on the same thread.
    const NacpLanguageEntry *nacp_language_entry(const NacpStruct &nacp, int index) noexcept;

    /// @brief Copies the NACP language entry at index into out. Safe to keep.
    void copy_nacp_language_entry(const NacpStruct &nacp, int index, NacpLanguageEntry *out) noexcept;
} // namespace switch2
