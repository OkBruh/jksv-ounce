#include "control_blob.hpp"

#include "nacp_block.hpp"

#include <algorithm>
#include <cstring>

bool switch2::parse_control_buffer(const uint8_t *buffer, size_t size, ControlData &out) noexcept
{
    if (buffer == nullptr || size < CONTROL_NACP_SIZE) { return false; }

    std::memcpy(out.nacp.data(), buffer, CONTROL_NACP_SIZE);
    if (!nacp_has_name(out.nacp.data(), out.nacp.size())) { return false; }

    const size_t iconSize = std::min(size - CONTROL_NACP_SIZE, CONTROL_ICON_SIZE_MAX);
    if (iconSize > 0)
    {
        size_t payloadSize = 0;
        // A 128 KiB icon field truncates a 384x384 JPEG; never hand SDL half a
        // file. A missing icon is recoverable, a corrupt one is not.
        if (jpeg_payload_size(buffer + CONTROL_NACP_SIZE, iconSize, payloadSize))
        {
            out.icon.assign(buffer + CONTROL_NACP_SIZE, buffer + CONTROL_NACP_SIZE + payloadSize);
        }
    }

    return true;
}

bool switch2::nacp_has_name(const uint8_t *nacp, size_t nacpSize) noexcept
{
    if (nacp == nullptr) { return false; }

    uint8_t block[switch2::NACP_LANG_BLOCK_SIZE]{};
    if (!switch2::nacp_language_block(nacp, nacpSize, block, sizeof(block))) { return false; }

    for (size_t i = 0; i < switch2::NACP_LANG_SLOTS; i++)
    {
        const char *name = reinterpret_cast<const char *>(block + (i * switch2::NACP_LANG_ENTRY_SIZE));
        if (name[0] != 0x00) { return true; }
    }

    return false;
}

bool switch2::jpeg_payload_size(const uint8_t *data, size_t size, size_t &payloadSize) noexcept
{
    static constexpr uint8_t SOI_0 = 0xFF;
    static constexpr uint8_t SOI_1 = 0xD8;
    static constexpr uint8_t EOI_0 = 0xFF;
    static constexpr uint8_t EOI_1 = 0xD9;

    if (data == nullptr || size < 4) { return false; }
    if (data[0] != SOI_0 || data[1] != SOI_1) { return false; }

    size_t end = size;
    while (end > 2 && data[end - 1] == 0x00) { end--; }
    if (end < 4 || data[end - 2] != EOI_0 || data[end - 1] != EOI_1) { return false; }

    payloadSize = end;
    return true;
}
