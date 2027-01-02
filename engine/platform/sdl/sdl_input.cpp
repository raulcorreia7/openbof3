#include "sdl_window_internal.hpp"

#include <algorithm>
#include <cmath>

namespace platform {

#ifdef ENGINE_HAS_SDL3
namespace {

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

constexpr u32 kMaxGamepadButtonBits = 64u;
constexpr f32 kMaxRumbleScale = 65535.0f;
constexpr f32 kAxisNegativeFullScale = 32768.0f;
constexpr f32 kAxisPositiveFullScale = 32767.0f;

Str ResolveGamepadName(SDL_Gamepad* pad) {
    if (pad != nullptr) {
        if (const char* name = SDL_GetGamepadName(pad); name != nullptr && name[0] != '\0') return Str{name};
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
    return Vec2{w > 0.0f ? std::clamp(x / w, 0.0f, 1.0f) : 0.5f, h > 0.0f ? std::clamp(y / h, 0.0f, 1.0f) : 0.5f};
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

} // namespace

void SdlWindowHost::OpenGamepads() {
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) OpenGamepadById(m_gamepads, ids[i], m_active_gamepad_name);
    SDL_free(ids);
}

void SdlWindowHost::UpdateGamepads() {
    m_gamepad_state = m_has_focus ? SampleGamepads(m_gamepads) : RawGamepadState{};
    if (m_gamepads.empty() || !m_has_focus) return;

    constexpr f32 kGamepadWakeAxis = 0.35f;
    const auto& pad = m_gamepad_state;
    const bool stick_active = std::max(std::abs(pad.left_stick.x), std::abs(pad.left_stick.y)) > kGamepadWakeAxis ||
                              std::max(std::abs(pad.right_stick.x), std::abs(pad.right_stick.y)) > kGamepadWakeAxis ||
                              std::max(pad.left_trigger, pad.right_trigger) > kGamepadWakeAxis;
    if (pad.buttons_down_mask == 0u && !stick_active) return;
    m_using_gamepad = true;
    if (m_active_gamepad_name.empty()) {
        m_active_gamepad_name = ResolveGamepadName(static_cast<SDL_Gamepad*>(m_gamepads.front()));
    }
}

void SdlWindowHost::EventPump::HandleKey(const SDL_KeyboardEvent& key) const {
    if (key.type == SDL_EVENT_KEY_DOWN && !key.repeat) host.m_using_gamepad = false;
    const auto scancode = static_cast<u32>(key.scancode);
    if (scancode >= host.m_key_down.size()) return;
    if (key.down && (!key.repeat || host.m_text_input_enabled)) host.m_pressed_scancodes.push_back(scancode);
    if (key.repeat) return;
    host.m_key_down[scancode] = key.down ? 1u : 0u;
    if (key.down) {
        host.m_last_pressed_scancode = scancode;
        host.m_frame_pressed_keys.push_back(scancode);
    }
}

void SdlWindowHost::EventPump::HandleInput(const SDL_Event& event) const {
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        OpenGamepadById(host.m_gamepads, event.gdevice.which, host.m_active_gamepad_name);
        return;
    }
    if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        RemoveGamepadById(host.m_gamepads, event.gdevice.which, host.m_active_gamepad_name, host.m_using_gamepad);
        return;
    }
    if (!host.m_has_focus) return;
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        host.m_frame_pressed_gamepad_buttons.push_back(event.gbutton.button);
        host.m_using_gamepad = true;
        host.m_active_gamepad_name = ResolveGamepadName(SDL_GetGamepadFromID(event.gbutton.which));
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        HandleKey(event.key);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (host.m_text_input_enabled && event.text.text != nullptr) host.m_text_input_buffer += event.text.text;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        host.m_using_gamepad = false;
        [[fallthrough]];
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
        HandleMouseEventSdl(event, host.m_metrics, host.m_size, host.m_mouse_state);
        break;
    default:
        break;
    }
}
#endif

void SdlWindowHost::ClearInput() noexcept {
    m_key_down.fill(0u);
    m_mouse_state.held_buttons = 0u;
    m_mouse_state.pressed_buttons = 0u;
    m_mouse_state.wheel_y = 0;
    m_gamepad_state = RawGamepadState{};
    m_text_input_buffer.clear();
    m_pressed_scancodes.clear();
    m_frame_pressed_keys.clear();
    m_frame_pressed_gamepad_buttons.clear();
}

void SdlWindowHost::SetTextInputEnabled(bool enabled) noexcept {
    m_text_input_enabled = enabled;
    if (!enabled) m_text_input_buffer.clear();
#ifdef ENGINE_HAS_SDL3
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
#ifdef ENGINE_HAS_SDL3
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
#endif
}

bool SdlWindowHost::IsKeyDown(u32 scancode) const noexcept {
    return scancode < m_key_down.size() && m_key_down[scancode] != 0u;
}

Str ScancodeName(u32 scancode) {
#ifdef ENGINE_HAS_SDL3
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
#ifdef ENGINE_HAS_SDL3
    const Str owned{name};
    const SDL_Scancode sc = SDL_GetScancodeFromName(owned.c_str());
    if (sc != SDL_SCANCODE_UNKNOWN) return static_cast<u32>(sc);
#endif
    return 0u;
}

} // namespace platform
