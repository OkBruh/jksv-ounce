#pragma once
#include "control_data.hpp"

#include <cstddef>
#include <cstdint>

// Host-testable half of the control-data loader: turning a raw NS buffer or a
// control-NCA pair of files into switch2::ControlData. No libnx types here, so
// switch2/test can exercise the exact code the console runs.
namespace switch2
{
    /// @brief Splits a raw NS control buffer into the NACP and its icon.
    ///
    /// NS lays the buffer out as NACP (0x4000) then the JPEG icon. A Switch 2
    /// icon is larger than libnx's 0x20000 icon field, so a truncated JPEG is
    /// dropped instead of being handed to SDL; a zero-padded one is trimmed.
    /// @param buffer Raw buffer returned by NS or read from a control NCA.
    /// @param size Number of valid bytes in buffer.
    /// @param out Receives the NACP and icon.
    /// @return True if buffer holds a NACP with at least one language name.
    bool parse_control_buffer(const uint8_t *buffer, size_t size, ControlData &out) noexcept;

    /// @brief Returns whether a NACP holds at least one non-empty language name.
    /// Handles both the plain and the compressed (21.0.0+) language block.
    bool nacp_has_name(const uint8_t *nacp, size_t nacpSize) noexcept;

    /// @brief Returns the length of the JPEG inside data, up to its EOI marker.
    ///
    /// NS reports the icon size and a control NCA stores the icon exactly, but
    /// libnx's 0x20000 field and every cache written before this port are
    /// zero-padded. Trimming to EOI keeps SDL out of the padding and lets a
    /// truncated (128 KiB) icon be detected: it has no EOI at its end.
    /// @param data Candidate JPEG bytes.
    /// @param size Size of data.
    /// @param payloadSize Set to the offset just after the EOI marker.
    /// @return True if data starts with SOI and ends with EOI (after zero padding).
    bool jpeg_payload_size(const uint8_t *data, size_t size, size_t &payloadSize) noexcept;
} // namespace switch2
