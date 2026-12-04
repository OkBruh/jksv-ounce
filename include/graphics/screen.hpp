#pragma once

namespace graphics
{
    // Layout space. Every JKSV coordinate, size and font size is still authored at 1280x720; the SDL layer
    // (sdl::scale) maps these onto the real backbuffer. Do not change these to the window size: positions like
    // "right edge of the screen" are computed from them and are expected in UI units.
    inline constexpr int SCREEN_WIDTH  = 1280;
    inline constexpr int SCREEN_HEIGHT = 720;

    // Native window/backbuffer size. JKSV passes these to sdl::initialize, which derives the UI scale from the
    // height (1080 / 720 = 1.5). 16:9 is assumed.
    inline constexpr int WINDOW_WIDTH  = 1920;
    inline constexpr int WINDOW_HEIGHT = 1080;
} // namespace graphics
