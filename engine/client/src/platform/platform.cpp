#include <engine/base/paths/utf8.hpp>
#include <engine/client/platform.hpp>

#include "sdl_events.hpp"

#include <algorithm>
#include <filesystem>
#include <limits>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace client {

using core::path_from_utf8;
using core::path_to_utf8;

bool save_png_rgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
#if defined(ENGINE_HAS_SDL3)
  #if SDL_VERSION_ATLEAST(3, 4, 0)
    if (path == nullptr || width == 0 || height == 0 || width > std::numeric_limits<int>::max() / 4 ||
        height > std::numeric_limits<int>::max() || static_cast<u64>(width) * height * 4 != pixels.size()) {
        return false;
    }
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height),
                                                 SDL_PIXELFORMAT_RGBA32, pixels.data(), static_cast<int>(width * 4));
    if (surface == nullptr) return false;
    const bool saved = SDL_SavePNG(surface, path);
    SDL_DestroySurface(surface);
    return saved;
  #endif
#endif
    (void)path;
    (void)width;
    (void)height;
    (void)pixels;
    return false;
}

u64 query_system_ram_mb() noexcept {
#if defined(ENGINE_HAS_SDL3)
    const int ram_mb = SDL_GetSystemRAM();
    return ram_mb > 0 ? static_cast<u64>(ram_mb) : 0u;
#else
    return 0u;
#endif
}

Str resolve_default_module_path(StrView compiled, StrView argv0) {
    if (compiled.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path module = path_from_utf8(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return Str{compiled};

    fs::path base;
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = path_from_utf8(dir);
#endif
    if (base.empty()) {
        const fs::path argv_path = path_from_utf8(argv0.empty() ? StrView{"openbof"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return Str{compiled};
    }
    return path_to_utf8((base / ".." / "lib" / module).lexically_normal());
}

bool HeadlessPlatform::initialize(const WindowDesc& desc) {
    size_ = UVec2{desc.width, desc.height};
    closed_ = false;
    return true;
}

void HeadlessPlatform::poll_events() {}

void HeadlessPlatform::shutdown() {
    closed_ = true;
}

SDLWindowPlatform::~SDLWindowPlatform() {
    shutdown();
}

bool SDLWindowPlatform::initialize(const WindowDesc& desc) {
#if defined(ENGINE_HAS_SDL3)
    shutdown();
    // Each owner holds a subsystem reference until its own shutdown.
    video_inited_ = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (!video_inited_) return false;
    gamepad_inited_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);

    const int w = static_cast<int>(desc.width > 0u ? desc.width : 1280u);
    const int h = static_cast<int>(desc.height > 0u ? desc.height : 720u);
    const SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | (desc.fullscreen ? SDL_WINDOW_FULLSCREEN : 0u);
    SDL_Window* win = SDL_CreateWindow(desc.title.c_str(), w, h, flags);
    if (win == nullptr) {
        shutdown();
        return false;
    }

    window_ = win;
    if (gamepad_inited_) detail::open_connected_gamepads(gamepads_);
    int px_w = w;
    int px_h = h;
    if (SDL_GetWindowSizeInPixels(win, &px_w, &px_h) && px_w > 0 && px_h > 0) {
        size_ = UVec2{static_cast<u32>(px_w), static_cast<u32>(px_h)};
    } else {
        size_ = UVec2{static_cast<u32>(w), static_cast<u32>(h)};
    }
    should_close_ = false;
    has_focus_ = true;
    input_mask_ = InputKeyNone;
    key_down_.fill(0u);
    return true;
#else
    (void)desc;
    return false;
#endif
}

void SDLWindowPlatform::wait_event_timeout_ms(i32 timeout_ms) {
#if defined(ENGINE_HAS_SDL3)
    // A null destination waits without removing the oldest input event.
    (void)SDL_WaitEventTimeout(nullptr, std::max<i32>(0, timeout_ms));
    poll_events();
#else
    (void)timeout_ms;
#endif
}

void SDLWindowPlatform::poll_events() {
    detail::PollState state{should_close_,      size_,
                            has_focus_,         gamepads_,
                            action_map_,        pressed_mask_,
                            mouse_mask_,        last_pressed_scancode_,
                            analog_move_,       key_down_.data(),
                            key_down_.size(),   text_input_enabled_,
                            text_input_buffer_, pressed_scancodes_};
    detail::poll_sdl_events(state, input_mask_);
}

void SDLWindowPlatform::set_text_input_enabled(bool enabled) noexcept {
    text_input_enabled_ = enabled;
    if (!enabled) text_input_buffer_.clear();
#if defined(ENGINE_HAS_SDL3)
    if (window_ == nullptr) return;
    auto* win = static_cast<SDL_Window*>(window_);
    if (enabled) {
        (void)SDL_StartTextInput(win);
    } else {
        (void)SDL_StopTextInput(win);
    }
#endif
}

Str SDLWindowPlatform::take_text_input() {
    Str out;
    out.swap(text_input_buffer_);
    return out;
}

std::vector<u32> SDLWindowPlatform::drain_pressed_scancodes() {
    std::vector<u32> out;
    out.swap(pressed_scancodes_);
    return out;
}

void SDLWindowPlatform::rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept {
    detail::rumble_gamepads(gamepads_, low_frequency, high_frequency, duration_ms);
}

void SDLWindowPlatform::shutdown() {
    detail::close_all_gamepads(gamepads_);
#if defined(ENGINE_HAS_SDL3)
    if (window_ != nullptr) {
        if (text_input_enabled_) (void)SDL_StopTextInput(static_cast<SDL_Window*>(window_));
        SDL_DestroyWindow(static_cast<SDL_Window*>(window_));
        window_ = nullptr;
    }
    if (gamepad_inited_) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        gamepad_inited_ = false;
    }
    if (video_inited_) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        video_inited_ = false;
    }
#endif
    should_close_ = true;
    text_input_enabled_ = false;
    mouse_mask_ = pressed_mask_ = input_mask_ = last_pressed_scancode_ = InputKeyNone;
    analog_move_ = Vec2{0.0f, 0.0f};
    key_down_.fill(0u);
    text_input_buffer_.clear();
    pressed_scancodes_.clear();
}

bool SDLWindowPlatform::is_key_down(u32 scancode) const noexcept {
    if (scancode >= key_down_.size()) return false;
    return key_down_[scancode] != 0u;
}

} // namespace client
