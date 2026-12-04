#include "sdl.hpp"

#include "error.hpp"

#include <SDL2/SDL_image.h>
#include <cmath>
#include <memory>
#include <string>

namespace
{
    using Window   = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
    using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;

    Renderer s_renderer = Renderer(nullptr, SDL_DestroyRenderer);
    Window s_window     = Window(nullptr, SDL_DestroyWindow);
    SDL_AudioDeviceID s_audioDevice{}; // You can't really wrap this in a unique_ptr.

    // Ratio between the backbuffer and the logical UI resolution. Set in initialize().
    float s_scale = 1.0f;

    // SDL_image flags.
    constexpr int SDL_IMAGE_FLAGS = IMG_INIT_JPG | IMG_INIT_PNG;
} // namespace

bool sdl::initialize(const char *windowTitle, int windowWidth, int windowHeight)
{
    static constexpr uint32_t SDL_INIT_FLAGS   = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER;
    static constexpr SDL_AudioSpec AUDIO_SPECS = {.freq     = 11025,
                                                  .format   = AUDIO_U8,
                                                  .channels = 2,
                                                  .silence  = 0,
                                                  .samples  = 256};

    if (sdl::error::sdl(SDL_Init(SDL_INIT_FLAGS))) { return false; }

    SDL_Window *tempWindow = SDL_CreateWindow(windowTitle, 0, 0, windowWidth, windowHeight, SDL_WINDOW_SHOWN);
    if (sdl::error::is_null(tempWindow)) { return false; }
    s_window.reset(tempWindow);

    SDL_Renderer *tempRenderer = SDL_CreateRenderer(s_window.get(), -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    // Switch 2 port: SDL's accelerated renderer goes through EGL, which libounce
    // maps to OunceVK. If that fails, try whatever default backend SDL has rather
    // than aborting before anything is drawn.
    if (sdl::error::is_null(tempRenderer))
    {
        tempRenderer = SDL_CreateRenderer(s_window.get(), -1, 0);
        if (sdl::error::is_null(tempRenderer)) { return false; }
    }
    s_renderer.reset(tempRenderer);

    // The UI is authored at 1280x720 and the window is created at the native size. Everything below the UI is
    // drawn through this factor, so a 1920x1080 window renders natively instead of presenting a 720p framebuffer
    // scaled up. Prefer the renderer's real output size: if a backend clamps the window to 1280x720, the scale
    // falls back to 1.0 and the layout still fits instead of being clipped.
    s_scale = windowHeight > 0 ? static_cast<float>(windowHeight) / static_cast<float>(sdl::UI_HEIGHT) : 1.0f;
    {
        int outputWidth{}, outputHeight{};
        if (SDL_GetRendererOutputSize(s_renderer.get(), &outputWidth, &outputHeight) == 0 && outputHeight > 0)
        {
            s_scale = static_cast<float>(outputHeight) / static_cast<float>(sdl::UI_HEIGHT);
        }
    }
    if (s_scale <= 0.0f) { s_scale = 1.0f; }

    s_audioDevice = SDL_OpenAudioDevice(nullptr, 0, &AUDIO_SPECS, nullptr, 0);
    // Switch 2 port: audio is cosmetic in JKSV (menu sounds). A missing audio
    // device must not stop the app from starting; Sound::play() checks the
    // device and any SDL_QueueAudio failure is already non-fatal.
    if (s_audioDevice == 0) { SDL_ClearError(); }

    int imgError = IMG_Init(SDL_IMAGE_FLAGS);
    if (imgError != SDL_IMAGE_FLAGS) { return false; }

    // This makes the icons in JKSV look nicer when I scale them, but I'm not going to fatal for it failing.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "best");

    // This isn't fatal, but I'll record it
    sdl::error::sdl(SDL_SetRenderDrawBlendMode(s_renderer.get(), SDL_BLENDMODE_BLEND));

    return true;
}

void sdl::exit()
{
    if (s_audioDevice != 0)
    {
        SDL_CloseAudioDevice(s_audioDevice);
        s_audioDevice = 0;
    }
    IMG_Quit();
    SDL_Quit();
}

SDL_Renderer *sdl::get_renderer() noexcept { return s_renderer.get(); }

SDL_AudioDeviceID sdl::get_audio_device() noexcept { return s_audioDevice; }

float sdl::get_scale() noexcept { return s_scale; }

int sdl::scale(int value) noexcept { return static_cast<int>(std::lround(static_cast<double>(value) * s_scale)); }

SDL_Rect sdl::scale_rect(int x, int y, int width, int height) noexcept
{
    const int left   = sdl::scale(x);
    const int top    = sdl::scale(y);
    const int right  = sdl::scale(x + width);
    const int bottom = sdl::scale(y + height);
    return SDL_Rect{.x = left, .y = top, .w = right - left, .h = bottom - top};
}

bool sdl::frame_begin(sdl::Color color) noexcept
{
    // Set render target back to framebuffer.
    if (!sdl::set_render_target(sdl::Texture::Null) || !sdl::set_render_draw_color(color)) { return false; }
    SDL_Renderer *renderer = s_renderer.get();

    if (sdl::error::sdl(SDL_RenderClear(renderer))) { return false; }
    return true;
}

void sdl::frame_end() noexcept { SDL_RenderPresent(s_renderer.get()); }

bool sdl::set_render_target(sdl::SharedTexture &target) noexcept
{
    SDL_Renderer *renderer     = s_renderer.get();
    SDL_Texture *targetPointer = target->get();
    if (sdl::error::sdl(SDL_SetRenderTarget(renderer, targetPointer))) { return false; }
    return true;
}

bool sdl::set_render_draw_color(sdl::Color color) noexcept
{
    SDL_Renderer *renderer = s_renderer.get();
    const uint8_t red      = sdl::color::get_red(color);
    const uint8_t green    = sdl::color::get_green(color);
    const uint8_t blue     = sdl::color::get_blue(color);
    const uint8_t alpha    = sdl::color::get_alpha(color);

    if (sdl::error::sdl(SDL_SetRenderDrawColor(renderer, red, green, blue, alpha))) { return false; }
    return true;
}
bool sdl::render_line(sdl::SharedTexture &target, int xA, int yA, int xB, int yB, sdl::Color color) noexcept
{
    if (!sdl::set_render_target(target) || !sdl::set_render_draw_color(color)) { return false; }

    SDL_Renderer *renderer = s_renderer.get();
    if (sdl::error::sdl(SDL_RenderDrawLine(renderer, sdl::scale(xA), sdl::scale(yA), sdl::scale(xB), sdl::scale(yB))))
    {
        return false;
    }
    return true;
}

bool sdl::render_rect(sdl::SharedTexture &target, int x, int y, int width, int height, sdl::Color color) noexcept
{
    if (!sdl::set_render_target(target) || !sdl::set_render_draw_color(color)) { return false; }

    SDL_Renderer *renderer = s_renderer.get();
    const SDL_Rect rect    = sdl::scale_rect(x, y, width, height);
    if (sdl::error::sdl(SDL_RenderDrawRect(renderer, &rect))) { return false; }
    return true;
}

bool sdl::render_rect_fill(sdl::SharedTexture &target, int x, int y, int width, int height, sdl::Color color) noexcept
{
    if (!sdl::set_render_target(target) || !sdl::set_render_draw_color(color)) { return false; }

    SDL_Renderer *renderer = s_renderer.get();
    const SDL_Rect rect    = sdl::scale_rect(x, y, width, height);
    if (sdl::error::sdl(SDL_RenderFillRect(renderer, &rect))) { return false; }
    return true;
}
