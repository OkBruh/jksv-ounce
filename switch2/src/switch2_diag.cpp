#include "switch2_diag.hpp"

#include "logging/logger.hpp"

#include <SDL.h>
#include <switch.h>

namespace
{
    constexpr size_t DIAG_INFO_COUNT = 16;

    /// @brief Reads at most DIAG_INFO_COUNT entries and logs a small summary.
    /// @param space Save data space to read.
    /// @param label Name used in the log line.
    void log_space(FsSaveDataSpaceId space, const char *label) noexcept
    {
        FsSaveDataInfoReader reader{};
        const Result openResult = fsOpenSaveDataInfoReader(&reader, space);
        if (R_FAILED(openResult))
        {
            logger::log("Switch2: fsOpenSaveDataInfoReader(%s) failed: 0x%X", label, openResult);
            return;
        }

        FsSaveDataInfo info[DIAG_INFO_COUNT]{};
        s64 readCount = 0;
        const Result readResult = fsSaveDataInfoReaderRead(&reader, info, DIAG_INFO_COUNT, &readCount);
        fsSaveDataInfoReaderClose(&reader);

        if (R_FAILED(readResult))
        {
            logger::log("Switch2: fsSaveDataInfoReaderRead(%s) failed: 0x%X", label, readResult);
            return;
        }

        logger::log("Switch2: save info reader %s: open 0x0, first page read %lld entries.", label, readCount);
    }
} // namespace

void switch2::log_environment() noexcept
{
    logger::log("Switch2: applet type %u (3 = application, 0 = none/applet).", static_cast<unsigned>(appletGetAppletType()));

    const char *videoDriver = SDL_GetCurrentVideoDriver();
    const char *audioDriver = SDL_GetCurrentAudioDriver();
    logger::log("Switch2: SDL video driver: %s", videoDriver ? videoDriver : "(none)");
    logger::log("Switch2: SDL audio driver: %s", audioDriver ? audioDriver : "(none)");
}

void switch2::log_save_access() noexcept
{
    // User-space enumeration is what JKSV uses for account saves. The all-space
    // reader verifies access through the promoted FS root.
    log_space(FsSaveDataSpaceId_User, "User");
    log_space(FsSaveDataSpaceId_SdUser, "SdUser");
    log_space(FsSaveDataSpaceId_All, "All");

    // A successful account listing is also needed before any save is shown.
    s32 userCount = 0;
    const Result userResult = accountGetUserCount(&userCount);
    logger::log("Switch2: accountGetUserCount: 0x%X, %d users.", userResult, userCount);
}
