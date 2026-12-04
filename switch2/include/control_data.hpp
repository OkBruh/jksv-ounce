#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Control data for one title: the 0x4000-byte NACP plus the title's JPEG icon.
//
// libnx's NsApplicationControlData assumes a 128 KiB icon (0x20000), which is
// what a Switch 1 title carries. On this console NS re-encodes every icon to
// 384x384 and the result can be larger than 0x30000 bytes, so the loader asks
// for a bigger buffer and treats the reply as a raw buffer rather than a
// NsApplicationControlData. When NS will not serve a title it falls back to
// reading the title's control NCA through ncm + fsp-srv.
namespace switch2
{
    /// @brief Size of the NACP at the start of NS control data.
    inline constexpr size_t CONTROL_NACP_SIZE = 0x4000;

    /// @brief Largest icon the loader accepts (384x384 JPEG).
    ///
    /// The observed NS replies top out just under 0x30000, but the console
    /// re-encodes icons and a busier one can exceed that, so the retry buffer
    /// leaves room above it.
    inline constexpr size_t CONTROL_ICON_SIZE_MAX = 0x40000;

    /// @brief Largest control buffer requested from NS and the cap for a parsed pair.
    inline constexpr size_t CONTROL_DATA_SIZE_MAX = CONTROL_NACP_SIZE + CONTROL_ICON_SIZE_MAX;

    /// @brief Size that the first NS request uses. Proven on hardware for 16 titles.
    inline constexpr size_t CONTROL_NS_FIRST_SIZE = 0x34000;

    /// @brief Control data ready to hand to data::TitleInfo.
    struct ControlData
    {
        /// @brief Raw NACP. May hold a plain or a DEFLATE language block.
        std::array<uint8_t, CONTROL_NACP_SIZE> nacp{};

        /// @brief Raw JPEG icon. Empty when the title has control data but no icon.
        std::vector<uint8_t> icon{};
    };

    /// @brief Loads the control data for a title.
    ///
    /// Order: NS with a Switch 2-sized buffer, then the title's control NCA via
    /// ncm + fsp-srv. A title whose NACP cannot be found returns false; callers
    /// keep their generic fallback only in that case.
    /// @param applicationID Title to load.
    /// @param out Receives the NACP and icon on success.
    /// @return True if a usable NACP was read.
    bool read_control_data(uint64_t applicationID, ControlData &out) noexcept;
} // namespace switch2
