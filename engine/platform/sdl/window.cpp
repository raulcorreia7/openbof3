#include <engine/platform/sdl/window.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
static_assert(static_cast<int>(platform::GamepadButton::South) == SDL_GAMEPAD_BUTTON_SOUTH);
static_assert(static_cast<int>(platform::GamepadButton::East) == SDL_GAMEPAD_BUTTON_EAST);
static_assert(static_cast<int>(platform::GamepadButton::West) == SDL_GAMEPAD_BUTTON_WEST);
static_assert(static_cast<int>(platform::GamepadButton::North) == SDL_GAMEPAD_BUTTON_NORTH);
static_assert(static_cast<int>(platform::GamepadButton::Back) == SDL_GAMEPAD_BUTTON_BACK);
static_assert(static_cast<int>(platform::GamepadButton::Start) == SDL_GAMEPAD_BUTTON_START);
static_assert(static_cast<int>(platform::GamepadButton::LeftStick) == SDL_GAMEPAD_BUTTON_LEFT_STICK);
static_assert(static_cast<int>(platform::GamepadButton::RightStick) == SDL_GAMEPAD_BUTTON_RIGHT_STICK);
static_assert(static_cast<int>(platform::GamepadButton::LeftShoulder) == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
static_assert(static_cast<int>(platform::GamepadButton::RightShoulder) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
static_assert(static_cast<int>(platform::GamepadButton::DpadUp) == SDL_GAMEPAD_BUTTON_DPAD_UP);
static_assert(static_cast<int>(platform::GamepadButton::DpadDown) == SDL_GAMEPAD_BUTTON_DPAD_DOWN);
static_assert(static_cast<int>(platform::GamepadButton::DpadLeft) == SDL_GAMEPAD_BUTTON_DPAD_LEFT);
static_assert(static_cast<int>(platform::GamepadButton::DpadRight) == SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
#endif

namespace platform {

namespace {

constexpr u32 kMaxGamepadButtonBits = 64u;
constexpr f32 kMaxRumbleScale = 65535.0f;
constexpr f32 kAxisNegativeFullScale = 32768.0f;
constexpr f32 kAxisPositiveFullScale = 32767.0f;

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

[[nodiscard]] Str ResolveGamepadName(SDL_Gamepad* pad) {
    if (pad != nullptr) {
        if (const char* name = SDL_GetGamepadName(pad); name != nullptr && name[0] != '\0') {
            return Str{name};
        }
    }
    return Str{"Gamepad"};
}

void OpenGamepadById(std::vector<void*>& pads, SDL_JoystickID id, Str& active_gamepad_name) {
    const auto matches = [id](void* value) { return SDL_GetGamepadID(static_cast<SDL_Gamepad*>(value)) == id; };
    if (std::ranges::any_of(pads, matches)) return;
    if (auto* pad = SDL_OpenGamepad(id)) {
        pads.push_back(pad);
        if (active_gamepad_name.empty()) active_gamepad_name = ResolveGamepadName(pad);
    }
}

void RemoveGamepadById(std::vector<void*>& pads, SDL_JoystickID id, Str& active_gamepad_name, bool& using_gamepad) {
    std::erase_if(pads, [id](void* value) {
        auto* pad = static_cast<SDL_Gamepad*>(value);
        if (SDL_GetGamepadID(pad) != id) return false;
        SDL_CloseGamepad(pad);
        return true;
    });
    if (pads.empty()) {
        active_gamepad_name.clear();
        using_gamepad = false;
    }
}

void OpenAllGamepads(std::vector<void*>& pads, Str& active_gamepad_name) {
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) OpenGamepadById(pads, ids[i], active_gamepad_name);
    SDL_free(ids);
}

f32 ReadGamepadAxis(SDL_Gamepad* pad, SDL_GamepadAxis axis) noexcept {
    const auto raw = SDL_GetGamepadAxis(pad, axis);
    return static_cast<f32>(raw) / (raw < 0 ? kAxisNegativeFullScale : kAxisPositiveFullScale);
}

u8 TranslateMouseButton(u8 button) noexcept {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return kMouseButtonLeft;
    case SDL_BUTTON_RIGHT:
        return kMouseButtonRight;
    case SDL_BUTTON_MIDDLE:
        return kMouseButtonMiddle;
    default:
        return 0u;
    }
}

Vec2 NormalizeMouseCoords(const DisplayMetrics& metrics, f32 x, f32 y, UVec2 size) noexcept {
    const f32 w = metrics.logical_width > 0 ? static_cast<f32>(metrics.logical_width) : static_cast<f32>(size.x);
    const f32 h = metrics.logical_height > 0 ? static_cast<f32>(metrics.logical_height) : static_cast<f32>(size.y);
    const f32 nx = w > 0.0f ? std::clamp(x / w, 0.0f, 1.0f) : 0.5f;
    const f32 ny = h > 0.0f ? std::clamp(y / h, 0.0f, 1.0f) : 0.5f;
    return Vec2{nx, ny};
}

RawGamepadState SampleGamepads(const std::vector<void*>& pads) noexcept {
    RawGamepadState out{};
    constexpr int kMaxButtons = std::min<int>(SDL_GAMEPAD_BUTTON_COUNT, static_cast<int>(kMaxGamepadButtonBits));
    for (void* raw : pads) {
        auto* pad = static_cast<SDL_Gamepad*>(raw);
        for (int b = 0; b < kMaxButtons; ++b) {
            if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(b))) {
                out.buttons_down_mask |= (u64{1u} << static_cast<u32>(b));
            }
        }
        const Vec2 left{ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY)};
        const Vec2 right{ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY)};
        if (std::hypot(left.x, left.y) > std::hypot(out.left_stick.x, out.left_stick.y)) out.left_stick = left;
        if (std::hypot(right.x, right.y) > std::hypot(out.right_stick.x, out.right_stick.y)) out.right_stick = right;
        out.left_trigger = std::max(out.left_trigger, ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        out.right_trigger = std::max(out.right_trigger, ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    }
    return out;
}

void HandleFocusLost(bool& has_focus, std::span<u8> key_down, MouseState& mouse_state, RawGamepadState& gamepad_state,
                     Str& text_buf, std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys,
                     std::vector<u32>& frame_pressed_gamepad_buttons) noexcept {
    has_focus = false;
    std::ranges::fill(key_down, static_cast<u8>(0u));
    mouse_state.held_buttons = 0u;
    mouse_state.pressed_buttons = 0u;
    mouse_state.wheel_y = 0;
    gamepad_state = RawGamepadState{};
    text_buf.clear();
    pressed_scancodes.clear();
    frame_pressed_keys.clear();
    frame_pressed_gamepad_buttons.clear();
}

void HandleKeyEventSdl(const SDL_Event& ev, bool has_focus, bool text_enabled, std::span<u8> key_down,
                       u32& last_scancode, std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys) {
    const auto sc = static_cast<usize>(ev.key.scancode);
    if (!has_focus || sc >= key_down.size()) return;
    if (ev.key.down && (!ev.key.repeat || text_enabled)) pressed_scancodes.push_back(static_cast<u32>(sc));
    if (ev.key.repeat) return;
    key_down[sc] = ev.key.down ? 1u : 0u;
    if (ev.key.down) {
        last_scancode = static_cast<u32>(sc);
        frame_pressed_keys.push_back(static_cast<u32>(sc));
    }
}

void HandleMouseEventSdl(const SDL_Event& ev, const DisplayMetrics& metrics, UVec2 size,
                         MouseState& mouse_state) noexcept {
    if (ev.type == SDL_EVENT_MOUSE_MOTION) {
        mouse_state.normalized_pos = NormalizeMouseCoords(metrics, ev.motion.x, ev.motion.y, size);
        return;
    }
    if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
        const f32 y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
        mouse_state.wheel_y += static_cast<i32>(std::lround(y));
        return;
    }
    mouse_state.normalized_pos = NormalizeMouseCoords(metrics, ev.button.x, ev.button.y, size);
    const u8 bit = TranslateMouseButton(ev.button.button);
    if (bit == 0u) return;
    if (ev.button.down) {
        mouse_state.held_buttons |= bit;
        mouse_state.pressed_buttons |= bit;
    } else {
        mouse_state.held_buttons &= static_cast<u8>(~bit);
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
        HandleFocusLost(has_focus, key_down, mouse_state, gamepad_state, text_buf, pressed_scancodes,
                        frame_pressed_keys, frame_pressed_gamepad_buttons);
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        has_focus = true;
        return true;
    }
    return false;
}

bool IsMouseEventType(u32 type) noexcept {
    return type == SDL_EVENT_MOUSE_MOTION || type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP ||
           type == SDL_EVENT_MOUSE_WHEEL;
}

void HandleInputSdlEvent(const SDL_Event& ev, const DisplayMetrics& metrics, UVec2 size, bool has_focus,
                         bool text_enabled, std::vector<void*>& gamepads, Str& active_gamepad_name, bool& using_gamepad,
                         std::span<u8> key_down, u32& last_scancode, MouseState& mouse_state, Str& text_buf,
                         std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys,
                         std::vector<u32>& frame_pressed_gamepad_buttons) {
    if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
        OpenGamepadById(gamepads, ev.gdevice.which, active_gamepad_name);
    } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
        RemoveGamepadById(gamepads, ev.gdevice.which, active_gamepad_name, using_gamepad);
    } else if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        if (has_focus) {
            frame_pressed_gamepad_buttons.push_back(static_cast<u32>(ev.gbutton.button));
            using_gamepad = true;
            active_gamepad_name = ResolveGamepadName(SDL_GetGamepadFromID(ev.gbutton.which));
        }
    } else if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) {
        if (has_focus && ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) using_gamepad = false;
        HandleKeyEventSdl(ev, has_focus, text_enabled, key_down, last_scancode, pressed_scancodes, frame_pressed_keys);
    } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
        if (has_focus && text_enabled && ev.text.text != nullptr) text_buf += ev.text.text;
    } else if (has_focus && IsMouseEventType(ev.type)) {
        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) using_gamepad = false;
        HandleMouseEventSdl(ev, metrics, size, mouse_state);
    }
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
    if (m_gamepad_inited) OpenAllGamepads(m_gamepads, m_active_gamepad_name);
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
        HandleInputSdlEvent(ev, m_metrics, m_size, m_has_focus, m_text_input_enabled, m_gamepads, m_active_gamepad_name,
                            m_using_gamepad, m_key_down, m_last_pressed_scancode, m_mouse_state, m_text_input_buffer,
                            m_pressed_scancodes, m_frame_pressed_keys, m_frame_pressed_gamepad_buttons);
    }

    if (m_has_focus) {
        m_gamepad_state = SampleGamepads(m_gamepads);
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
                m_active_gamepad_name = ResolveGamepadName(static_cast<SDL_Gamepad*>(m_gamepads.front()));
            }
        }
    } else {
        m_gamepad_state = RawGamepadState{};
    }
#else
    (void)kAxisNegativeFullScale;
    (void)kAxisPositiveFullScale;
#endif
}

void SdlWindowHost::SetTextInputEnabled(bool enabled) noexcept {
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

Str SdlWindowHost::TakeTextInput() {
    Str out;
    out.swap(m_text_input_buffer);
    return out;
}

std::vector<u32> SdlWindowHost::DrainPressedScancodes() {
    std::vector<u32> out;
    out.swap(m_pressed_scancodes);
    return out;
}

void SdlWindowHost::Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (duration_ms == 0u || m_gamepads.empty()) return;
    const auto low = static_cast<u16>(std::clamp(low_frequency, 0.0f, 1.0f) * kMaxRumbleScale);
    const auto high = static_cast<u16>(std::clamp(high_frequency, 0.0f, 1.0f) * kMaxRumbleScale);
    for (void* pad : m_gamepads) {
        (void)SDL_RumbleGamepad(static_cast<SDL_Gamepad*>(pad), low, high, duration_ms);
    }
#else
    (void)low_frequency;
    (void)high_frequency;
    (void)duration_ms;
    (void)kMaxRumbleScale;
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

bool SdlWindowHost::IsKeyDown(u32 scancode) const noexcept {
    if (scancode >= m_key_down.size()) return false;
    return m_key_down[scancode] != 0u;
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

Str ScancodeName(u32 scancode) {
#if defined(ENGINE_HAS_SDL3)
    if (const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode)); name != nullptr && *name != '\0') {
        return Str{name};
    }
#endif
    Str out = "Key#";
    core::AppendInt(out, scancode);
    return out;
}

u32 ScancodeFromName(StrView name) {
    if (name.empty()) return 0u;
    if (name.starts_with("Key#")) {
        constexpr u32 kDecimalRadix = 10u;
        u32 value = 0u;
        for (char c : name.substr(4u)) {
            if (c < '0' || c > '9') return 0u;
            value = value * kDecimalRadix + static_cast<u32>(c - '0');
        }
        return value;
    }
#if defined(ENGINE_HAS_SDL3)
    const Str owned{name};
    const SDL_Scancode sc = SDL_GetScancodeFromName(owned.c_str());
    if (sc != SDL_SCANCODE_UNKNOWN) return static_cast<u32>(sc);
#endif
    return 0u;
}

} // namespace platform
