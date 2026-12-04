#pragma once

// Startup diagnostics for the Switch 2 port. Everything here only writes to
// sdmc:/config/JKSV/JKSV.log; nothing changes program behaviour.
namespace switch2
{
    /// @brief Logs the applet type and the SDL video/audio drivers that initialized.
    void log_environment() noexcept;

    /// @brief Logs whether fsp-srv will enumerate save data archives.
    ///
    /// This is the Switch 2 question that matters most for JKSV: on firmware
    /// 23.0.1 a fresh fsp-srv session refuses OpenSaveDataInfoReader (cmd 60/61)
    /// with 0x320002. kaiHEN hands homebrew a clone of its own FS root and
    /// installs it as the fsp-srv override, so JKSV's session may or may not be
    /// the promoted root. If these lines report failures, save enumeration will
    /// come back empty even though the saves exist.
    void log_save_access() noexcept;
} // namespace switch2
