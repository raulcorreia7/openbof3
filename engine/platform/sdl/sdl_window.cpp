#include "sdl_window_internal.hpp"

#include <algorithm>

namespace platform {

#ifdef ENGINE_HAS_SDL3
namespace {

f32 WindowRefreshHz(SDL_Window* win) noexcept {
    constexpr f32 kDefaultRefreshHz = 60.0f;
    const SDL_DisplayID display = SDL_GetDisplayForWindow(win);
    const auto* mode = display != 0u ? SDL_GetCurrentDisplayMode(display) : nullptr;
    return mode != nullptr && mode->refresh_rate > 0.0f ? mode->refresh_rate : kDefaultRefreshHz;
}

} // namespace

void SdlWindowHost::SetDrawableSize(i32 width, i32 height) noexcept {
    if (width <= 0 || height <= 0) return;
    m_size = UVec2{static_cast<u32>(width), static_cast<u32>(height)};
    m_metrics.drawable_width = width;
    m_metrics.drawable_height = height;
}

void SdlWindowHost::RefreshWindowMetrics() noexcept {
    if (m_window == nullptr) return;
    auto* win = static_cast<SDL_Window*>(m_window);
    SDL_Point logical{};
    SDL_Point pixels{};
    const bool has_logical = SDL_GetWindowSize(win, &logical.x, &logical.y) && logical.x > 0 && logical.y > 0;
    const bool has_pixels = SDL_GetWindowSizeInPixels(win, &pixels.x, &pixels.y) && pixels.x > 0 && pixels.y > 0;
    if (has_logical || has_pixels) {
        if (!has_pixels) pixels = logical;
        if (!has_logical) logical = pixels;
        SetDrawableSize(pixels.x, pixels.y);
        m_metrics.logical_width = logical.x;
        m_metrics.logical_height = logical.y;
    }

    SDL_Rect safe{};
    if (!SDL_GetWindowSafeArea(win, &safe) || safe.w <= 0 || safe.h <= 0) {
        safe = {0, 0, m_metrics.logical_width, m_metrics.logical_height};
    }
    m_metrics.safe_x = safe.x;
    m_metrics.safe_y = safe.y;
    m_metrics.safe_w = safe.w;
    m_metrics.safe_h = safe.h;
    const f32 scale = SDL_GetWindowDisplayScale(win);
    m_metrics.display_scale = scale > 0.0f ? scale : 1.0f;
    m_refresh_hz = WindowRefreshHz(win);
}

void SdlWindowHost::EventPump::Dispatch(const SDL_Event& event) const {
    switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        host.m_should_close = true;
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_DISPLAY_ORIENTATION:
        host.RefreshWindowMetrics();
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        host.RefreshWindowMetrics();
        host.SetDrawableSize(event.window.data1, event.window.data2);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        host.m_has_focus = false;
        host.ClearInput();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        host.m_has_focus = true;
        break;
    default:
        HandleInput(event);
    }
}
#endif

bool HeadlessWindowHost::Initialize(const WindowDesc& desc) {
    m_size = UVec2{desc.width, desc.height};
    const auto w = static_cast<i32>(desc.width);
    const auto h = static_cast<i32>(desc.height);
    m_metrics = DisplayMetrics{w, h, w, h, 0, 0, w, h, 1.0f};
    m_closed = false;
    return true;
}

void HeadlessWindowHost::PollEvents() {}

void HeadlessWindowHost::Shutdown() {
    m_closed = true;
}

SdlWindowHost::~SdlWindowHost() {
    Shutdown();
}

bool SdlWindowHost::Initialize(const WindowDesc& desc) {
#ifdef ENGINE_HAS_SDL3
    Shutdown();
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
    if (m_gamepad_inited) OpenGamepads();
    m_size = UVec2{static_cast<u32>(w), static_cast<u32>(h)};
    m_metrics = DisplayMetrics{w, h, w, h, 0, 0, w, h, 1.0f};
    RefreshWindowMetrics();
    m_should_close = false;
    m_has_focus = true;
    m_key_down.fill(0u);
    return true;
#else
    (void)desc;
    return false;
#endif
}

void SdlWindowHost::WaitEventTimeoutMs(i32 timeout_ms) {
#ifdef ENGINE_HAS_SDL3
    (void)SDL_WaitEventTimeout(nullptr, std::max<i32>(0, timeout_ms));
    PollEvents();
#else
    (void)timeout_ms;
#endif
}

void SdlWindowHost::PollEvents() {
#ifdef ENGINE_HAS_SDL3
    m_last_pressed_scancode = 0u;
    m_mouse_state.pressed_buttons = 0u;
    m_mouse_state.wheel_y = 0;
    m_frame_pressed_keys.clear();
    m_frame_pressed_gamepad_buttons.clear();

    const EventPump pump{*this};
    SDL_Event event{};
    while (SDL_PollEvent(&event)) pump.Dispatch(event);
    UpdateGamepads();
#endif
}

void SdlWindowHost::Shutdown() {
#ifdef ENGINE_HAS_SDL3
    for (void* pad : m_gamepads) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
    m_gamepads.clear();
    m_active_pad = nullptr;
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
    m_gamepad_generation = 0u;
    m_using_gamepad = false;
    m_last_pressed_scancode = 0u;
    m_mouse_state.normalized_pos = MouseState{}.normalized_pos;
    ClearInput();
}

bool SdlWindowHost::ToggleFullscreen() noexcept {
#ifdef ENGINE_HAS_SDL3
    auto* window = static_cast<SDL_Window*>(m_window);
    return window && SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
#else
    return false;
#endif
}

bool SdlWindowHost::HasFocus() const noexcept {
#ifdef ENGINE_HAS_SDL3
    if (m_window != nullptr) {
        return (SDL_GetWindowFlags(static_cast<SDL_Window*>(m_window)) & SDL_WINDOW_INPUT_FOCUS) != 0u;
    }
#endif
    return m_has_focus;
}

void SdlWindowHost::SetVSyncMode(VSyncMode mode) noexcept {
    const u8 next = static_cast<u8>(mode);
    if (m_vsync_mode.load(std::memory_order_acquire) == next) return;
    m_vsync_mode.store(next, std::memory_order_release);
}

} // namespace platform
