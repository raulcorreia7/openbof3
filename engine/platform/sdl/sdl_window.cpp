#include <engine/platform/sdl/window.hpp>

#include "sdl_window_internal.hpp"

#include <algorithm>
#include <cmath>

namespace platform {

namespace {

#if defined(ENGINE_HAS_SDL3)
void RefreshWindowMetrics(void* window, UVec2& size, DisplayMetrics& metrics, f32& refresh_hz) noexcept {
    constexpr f32 kDefaultRefreshHz = 60.0f;
    if (window == nullptr) return;
    auto* win = static_cast<SDL_Window*>(window);
    int log_w = 0;
    int log_h = 0;
    const bool has_log = SDL_GetWindowSize(win, &log_w, &log_h) && log_w > 0 && log_h > 0;
    int px_w = 0;
    int px_h = 0;
    const bool has_px = SDL_GetWindowSizeInPixels(win, &px_w, &px_h) && px_w > 0 && px_h > 0;
    if (has_px) {
        size = UVec2{static_cast<u32>(px_w), static_cast<u32>(px_h)};
        metrics.drawable_width = px_w;
        metrics.drawable_height = px_h;
    } else if (has_log) {
        size = UVec2{static_cast<u32>(log_w), static_cast<u32>(log_h)};
        metrics.drawable_width = log_w;
        metrics.drawable_height = log_h;
    }
    if (has_log) {
        metrics.logical_width = log_w;
        metrics.logical_height = log_h;
    } else if (has_px) {
        metrics.logical_width = px_w;
        metrics.logical_height = px_h;
    }
    SDL_Rect safe{};
    if (SDL_GetWindowSafeArea(win, &safe) && safe.w > 0 && safe.h > 0) {
        metrics.safe_x = safe.x;
        metrics.safe_y = safe.y;
        metrics.safe_w = safe.w;
        metrics.safe_h = safe.h;
    } else {
        metrics.safe_x = 0;
        metrics.safe_y = 0;
        metrics.safe_w = metrics.logical_width;
        metrics.safe_h = metrics.logical_height;
    }
    const f32 scale = SDL_GetWindowDisplayScale(win);
    metrics.display_scale = (scale > 0.0f) ? scale : 1.0f;
    const SDL_DisplayID display_id = SDL_GetDisplayForWindow(win);
    if (display_id != 0u) {
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display_id);
        refresh_hz = (mode != nullptr && mode->refresh_rate > 0.0f) ? mode->refresh_rate : kDefaultRefreshHz;
    } else {
        refresh_hz = kDefaultRefreshHz;
    }
}

bool HandleWindowSdlEvent(const SDL_Event& ev, void* window, UVec2& size, DisplayMetrics& metrics, f32& refresh_hz,
                          bool& should_close, bool& has_focus, std::span<u8> key_down, MouseState& mouse_state,
                          RawGamepadState& gamepad_state, Str& text_buf, std::vector<u32>& pressed_scancodes,
                          std::vector<u32>& frame_pressed_keys,
                          std::vector<u32>& frame_pressed_gamepad_buttons) noexcept {
    if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        should_close = true;
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_RESIZED || ev.type == SDL_EVENT_WINDOW_SAFE_AREA_CHANGED ||
        ev.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || ev.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED ||
        ev.type == SDL_EVENT_DISPLAY_ORIENTATION) {
        RefreshWindowMetrics(window, size, metrics, refresh_hz);
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        RefreshWindowMetrics(window, size, metrics, refresh_hz);
        if (ev.window.data1 > 0 && ev.window.data2 > 0) {
            size = UVec2{static_cast<u32>(ev.window.data1), static_cast<u32>(ev.window.data2)};
            metrics.drawable_width = ev.window.data1;
            metrics.drawable_height = ev.window.data2;
        }
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        detail::HandleFocusLost(has_focus, key_down, mouse_state, gamepad_state, text_buf, pressed_scancodes,
                                frame_pressed_keys, frame_pressed_gamepad_buttons);
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        has_focus = true;
        return true;
    }
    return false;
}
#endif

} // namespace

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
#if defined(ENGINE_HAS_SDL3)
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
    if (m_gamepad_inited) detail::OpenAllGamepads(m_gamepads, m_active_gamepad_name);
    m_size = UVec2{static_cast<u32>(w), static_cast<u32>(h)};
    m_metrics = DisplayMetrics{w, h, w, h, 0, 0, w, h, 1.0f};
    RefreshWindowMetrics(win, m_size, m_metrics, m_refresh_hz);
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
#if defined(ENGINE_HAS_SDL3)
    (void)SDL_WaitEventTimeout(nullptr, std::max<i32>(0, timeout_ms));
    PollEvents();
#else
    (void)timeout_ms;
#endif
}

void SdlWindowHost::PollEvents() {
#if defined(ENGINE_HAS_SDL3)
    m_last_pressed_scancode = 0u;
    m_mouse_state.pressed_buttons = 0u;
    m_mouse_state.wheel_y = 0;
    m_frame_pressed_keys.clear();
    m_frame_pressed_gamepad_buttons.clear();

    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        if (HandleWindowSdlEvent(ev, m_window, m_size, m_metrics, m_refresh_hz, m_should_close, m_has_focus, m_key_down,
                                 m_mouse_state, m_gamepad_state, m_text_input_buffer, m_pressed_scancodes,
                                 m_frame_pressed_keys, m_frame_pressed_gamepad_buttons)) {
            continue;
        }
        detail::HandleInputSdlEvent(ev, m_metrics, m_size, m_has_focus, m_text_input_enabled, m_gamepads,
                                    m_active_gamepad_name, m_using_gamepad, m_key_down, m_last_pressed_scancode,
                                    m_mouse_state, m_text_input_buffer, m_pressed_scancodes, m_frame_pressed_keys,
                                    m_frame_pressed_gamepad_buttons);
    }

    if (m_has_focus) {
        m_gamepad_state = detail::SampleGamepads(m_gamepads);
        constexpr f32 kGamepadWakeAxis = 0.35f;
        const bool stick_active =
            std::max(std::abs(m_gamepad_state.left_stick.x), std::abs(m_gamepad_state.left_stick.y)) >
                kGamepadWakeAxis ||
            std::max(std::abs(m_gamepad_state.right_stick.x), std::abs(m_gamepad_state.right_stick.y)) >
                kGamepadWakeAxis ||
            std::max(m_gamepad_state.left_trigger, m_gamepad_state.right_trigger) > kGamepadWakeAxis;
        if (!m_gamepads.empty() && (m_gamepad_state.buttons_down_mask != 0u || stick_active)) {
            m_using_gamepad = true;
            if (m_active_gamepad_name.empty()) {
                m_active_gamepad_name = detail::ResolveGamepadName(static_cast<SDL_Gamepad*>(m_gamepads.front()));
            }
        }
    } else {
        m_gamepad_state = RawGamepadState{};
    }
#endif
}

void SdlWindowHost::Shutdown() {
#if defined(ENGINE_HAS_SDL3)
    for (void* pad : m_gamepads) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
    m_gamepads.clear();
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
    m_active_gamepad_name.clear();
    m_using_gamepad = false;
    m_last_pressed_scancode = 0u;
    m_mouse_state = MouseState{};
    m_gamepad_state = RawGamepadState{};
    m_key_down.fill(0u);
    m_text_input_buffer.clear();
    m_pressed_scancodes.clear();
    m_frame_pressed_keys.clear();
    m_frame_pressed_gamepad_buttons.clear();
}

bool SdlWindowHost::HasFocus() const noexcept {
#if defined(ENGINE_HAS_SDL3)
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
