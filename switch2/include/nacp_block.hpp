#pragma once
#include <cstddef>
#include <cstdint>

// Pure parsing of the NACP language block. Deliberately free of libnx types so
// the host test in switch2/test can compile it without a console toolchain.
//
// A NACP is 0x4000 bytes: 16 NacpLanguageEntry slots of 0x300 at offset 0. On
// firmware 21.0.0+ (Switch 2 titles) the block may instead be one raw DEFLATE
// stream prefixed by a u16 size, with NacpStruct::titles_data_format (0x3215)
// set to 1. The decompressed block is the same 16 slots.
namespace switch2
{
    /// @brief Size of one NacpLanguageEntry (name 0x200 + author 0x100).
    inline constexpr size_t NACP_LANG_ENTRY_SIZE = 0x300;

    /// @brief Number of language slots in a NACP.
    inline constexpr size_t NACP_LANG_SLOTS = 16;

    /// @brief Size of the whole plain language block.
    inline constexpr size_t NACP_LANG_BLOCK_SIZE = NACP_LANG_SLOTS * NACP_LANG_ENTRY_SIZE;

    /// @brief Offset of NacpStruct::titles_data_format.
    inline constexpr size_t NACP_TITLE_FORMAT_OFFSET = 0x3215;

    /// @brief Returns the plain 16-entry language block for any NACP.
    /// @param nacp Pointer to the NACP (at least NACP_TITLE_FORMAT_OFFSET + 1 bytes).
    /// @param nacpSize Size of the buffer nacp points to.
    /// @param out Destination for NACP_LANG_BLOCK_SIZE bytes of plain entries.
    /// @param outSize Size of out. Must be >= NACP_LANG_BLOCK_SIZE.
    /// @return True if out holds the (possibly inflated) block. False on any
    /// malformed input; out is zeroed in that case.
    bool nacp_language_block(const uint8_t *nacp, size_t nacpSize, uint8_t *out, size_t outSize) noexcept;
} // namespace switch2
