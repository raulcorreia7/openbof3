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

using core::PathFromUtf8;
using core::PathToUtf8;

bool SavePngRgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
#if defined(ENGINE_HAS_SDL3)
  #if SDL_VERSION_ATLEAST(3, 4, 0)
    constexpr u32 kRgbaBytesPerPixel = 4u;
    if (path == nullptr || width == 0 || height == 0 ||
        width > static_cast<u32>(std::numeric_limits<int>::max()) / kRgbaBytesPerPixel ||
        height > static_cast<u32>(std::numeric_limits<int>::max()) ||
        static_cast<u64>(width) * height * kRgbaBytesPerPixel != pixels.size()) {
        return false;
    }
    SDL_Surface* surface =
        SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32, pixels.data(),
                              static_cast<int>(width * kRgbaBytesPerPixel));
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

u64 QuerySystemRamMb() noexcept {
#if defined(ENGINE_HAS_SDL3)
    const int ram_mb = SDL_GetSystemRAM();
    return ram_mb > 0 ? static_cast<u64>(ram_mb) : 0u;
#else
    return 0u;
#endif
}

Str ResolveDefaultModulePath(StrView compiled, StrView argv0) {
    if (compiled.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path module = PathFromUtf8(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return Str{compiled};

    fs::path base;
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = PathFromUtf8(dir);
#endif
    if (base.empty()) {
        const fs::path argv_path = PathFromUtf8(argv0.empty() ? StrView{"openbof"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return Str{compiled};
    }
    return PathToUtf8((base / ".." / "lib" / module).lexically_normal());
}

bool HeadlessPlatform::Initialize(const WindowDesc& desc) {
    m_size = UVec2{desc.width, desc.height};
    const i32 w = static_cast<i32>(desc.width);
    const i32 h = static_cast<i32>(desc.height);
    m_display_input = DisplayInput{};
    m_display_input.drawable_width = w;
    m_display_input.drawable_height = h;
    m_display_input.logical_width = w;
    m_display_input.logical_height = h;
    m_display_input.safe_area_logical = DisplayRectPx{0, 0, w, h};
    m_display_layout = DetectWidescreenLayout(m_display_input);
    m_closed = false;
    return true;
}

void HeadlessPlatform::PollEvents() {}

void HeadlessPlatform::Shutdown() {
    m_closed = true;
}

SDLWindowPlatform::~SDLWindowPlatform() {
    Shutdown();
}

bool SDLWindowPlatform::Initialize(const WindowDesc& desc) {
#if defined(ENGINE_HAS_SDL3)
    Shutdown();
    // Each owner holds a subsystem reference until its own shutdown.
    m_video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (!m_video_inited) return false;
    m_gamepad_inited = SDL_InitSubSystem(SDL_INIT_GAMEPAD);

    const int w = static_cast<int>(desc.width > 0u ? desc.width : kDefaultWindowWidth);
    const int h = static_cast<int>(desc.height > 0u ? desc.height : kDefaultWindowHeight);
    const SDL_WindowFlags flags =
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (desc.fullscreen ? SDL_WINDOW_FULLSCREEN : 0u);
    SDL_Window* win = SDL_CreateWindow(desc.title.c_str(), w, h, flags);
    if (win == nullptr) {
        Shutdown();
        return false;
    }

    m_window = win;
    if (m_gamepad_inited) detail::OpenConnectedGamepads(m_gamepads);
    m_size = UVec2{static_cast<u32>(w), static_cast<u32>(h)};
    m_display_input = DisplayInput{};
    m_display_input.drawable_width = w;
    m_display_input.drawable_height = h;
    m_display_input.logical_width = w;
    m_display_input.logical_height = h;
    m_display_input.safe_area_logical = DisplayRectPx{0, 0, w, h};
    detail::RefreshWindowDisplayMetrics(win, m_size, m_display_input, m_display_layout);
    m_should_close = false;
    m_has_focus = true;
    m_input_mask = InputKeyNone;
    m_key_down.fill(0u);
    return true;
#else
    (void)desc;
    return false;
#endif
}

void SDLWindowPlatform::WaitEventTimeoutMs(i32 timeout_ms) {
#if defined(ENGINE_HAS_SDL3)
    // A null destination waits without removing the oldest input event.
    (void)SDL_WaitEventTimeout(nullptr, std::max<i32>(0, timeout_ms));
    PollEvents();
#else
    (void)timeout_ms;
#endif
}

void SDLWindowPlatform::PollEvents() {
    detail::PollState state{m_window,
                            m_should_close,
                            m_size,
                            m_display_input,
                            m_display_layout,
                            m_has_focus,
                            m_gamepads,
                            m_action_map,
                            m_pressed_mask,
                            m_mouse_mask,
                            m_last_pressed_scancode,
                            m_analog_move,
                            m_mouse_state,
                            m_editor_toggle_pressed,
                            m_key_down.data(),
                            m_key_down.size(),
                            m_text_input_enabled,
                            m_text_input_buffer,
                            m_pressed_scancodes};
    detail::PollSdlEvents(state, m_input_mask);
}

void SDLWindowPlatform::SetTextInputEnabled(bool enabled) noexcept {
    m_text_input_enabled = enabled;
    if (!enabled) m_text_input_buffer.clear();
#if defined(ENGINE_HAS_SDL3)
    if (m_window == nullptr) return;
    auto* win = static_cast<SDL_Window*>(m_window);
    if (enabled) {
        (void)SDL_StartTextInput(win);
    } else {
        (void)SDL_StopTextInput(win);
    }
#endif
}

Str SDLWindowPlatform::TakeTextInput() {
    Str out;
    out.swap(m_text_input_buffer);
    return out;
}

std::vector<u32> SDLWindowPlatform::DrainPressedScancodes() {
    std::vector<u32> out;
    out.swap(m_pressed_scancodes);
    return out;
}

void SDLWindowPlatform::Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept {
    detail::RumbleGamepads(m_gamepads, low_frequency, high_frequency, duration_ms);
}

bool SDLWindowPlatform::ConsumeEditorTogglePressed() noexcept {
    const bool pressed = m_editor_toggle_pressed;
    m_editor_toggle_pressed = false;
    return pressed;
}

void SDLWindowPlatform::Shutdown() {
    detail::CloseAllGamepads(m_gamepads);
#if defined(ENGINE_HAS_SDL3)
    if (m_window != nullptr) {
        if (m_text_input_enabled) (void)SDL_StopTextInput(static_cast<SDL_Window*>(m_window));
        SDL_DestroyWindow(static_cast<SDL_Window*>(m_window));
        m_window = nullptr;
    }
    if (m_gamepad_inited) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        m_gamepad_inited = false;
    }
    if (m_video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        m_video_inited = false;
    }
#endif
    m_should_close = true;
    m_text_input_enabled = false;
    m_mouse_mask = m_pressed_mask = m_input_mask = m_last_pressed_scancode = InputKeyNone;
    m_analog_move = Vec2{0.0f, 0.0f};
    m_mouse_state = MouseState{};
    m_editor_toggle_pressed = false;
    m_key_down.fill(0u);
    m_text_input_buffer.clear();
    m_pressed_scancodes.clear();
}

bool SDLWindowPlatform::IsKeyDown(u32 scancode) const noexcept {
    if (scancode >= m_key_down.size()) return false;
    return m_key_down[scancode] != 0u;
}

} // namespace client
