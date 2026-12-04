#include "nacp_compat.hpp"

#include "nacp_block.hpp"

#include <cstddef>
#include <cstring>

static_assert(sizeof(NacpStruct) == 0x4000, "a control NACP is 0x4000 bytes");
static_assert(sizeof(NacpLanguageEntry) == switch2::NACP_LANG_ENTRY_SIZE, "a language entry is 0x300 bytes");
static_assert(offsetof(NacpStruct, lang_data) == 0, "the language block starts the NACP");
static_assert(offsetof(NacpStruct, titles_data_format) == switch2::NACP_TITLE_FORMAT_OFFSET,
              "titles_data_format must be the byte the parser reads");

namespace
{
    /// @brief Decompressed language block for TitlesDataFormat 1.
    thread_local NacpLanguageEntry g_langBlock[switch2::NACP_LANG_SLOTS]{};

    /// @brief Whether g_langBlock holds the block of the NACP last inflated.
    thread_local bool g_langBlockValid = false;

    const NacpLanguageEntry &get_entry(const NacpStruct &nacp, int index) noexcept
    {
        static thread_local NacpLanguageEntry empty{};

        if (index < 0 || index >= static_cast<int>(switch2::NACP_LANG_SLOTS)) { return empty; }

        // 0 is the only format JKSV's source knew about; 1 is the raw DEFLATE
        // layout Switch 2 titles can use.
        if (nacp.titles_data_format == 0) { return nacp.lang_data.lang[index]; }

        // nacp_language_entry() rebuilds g_langBlock for every format-1 NACP it
        // is handed, so the only state to check here is whether that inflate
        // worked for this title.
        return g_langBlockValid ? g_langBlock[index] : empty;
    }
} // namespace

const NacpLanguageEntry *switch2::nacp_language_entry(const NacpStruct &nacp, int index) noexcept
{
    // Rebuild the block for every format-1 NACP the caller passes in. A plain
    // memcmp of the compressed bytes would be cheaper, but the block is at most
    // 12 KiB and this runs a couple of times per title, so correctness wins.
    if (nacp.titles_data_format != 0)
    {
        uint8_t block[switch2::NACP_LANG_BLOCK_SIZE]{};
        g_langBlockValid = nacp_language_block(reinterpret_cast<const uint8_t *>(&nacp), sizeof(nacp), block, sizeof(block));
        if (g_langBlockValid) { std::memcpy(g_langBlock, block, sizeof(g_langBlock)); }
    }

    return &get_entry(nacp, index);
}

void switch2::copy_nacp_language_entry(const NacpStruct &nacp, int index, NacpLanguageEntry *out) noexcept
{
    if (out == nullptr) { return; }

    if (nacp.titles_data_format != 0)
    {
        uint8_t block[switch2::NACP_LANG_BLOCK_SIZE]{};
        const bool valid = nacp_language_block(reinterpret_cast<const uint8_t *>(&nacp), sizeof(nacp), block, sizeof(block));
        if (valid && index >= 0 && index < static_cast<int>(switch2::NACP_LANG_SLOTS))
        {
            std::memcpy(out,
                        block + (static_cast<size_t>(index) * switch2::NACP_LANG_ENTRY_SIZE),
                        switch2::NACP_LANG_ENTRY_SIZE);
            return;
        }

        std::memset(out, 0x00, sizeof(NacpLanguageEntry));
        return;
    }

    if (index < 0 || index >= static_cast<int>(switch2::NACP_LANG_SLOTS))
    {
        std::memset(out, 0x00, sizeof(NacpLanguageEntry));
        return;
    }

    *out = nacp.lang_data.lang[index];
}
