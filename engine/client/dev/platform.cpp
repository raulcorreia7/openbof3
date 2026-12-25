#include <engine/client/platform.hpp>

#include <cmath>

namespace client {

namespace {

constexpr u32 kScancodeF12 = 69u;
constexpr u32 kMaxGamepadButtonBits = 64u;
constexpr f32 kTriggerPressThreshold = 0.25f;
constexpr f32 kLeftStickDeadzone = 0.25f;
constexpr f32 kLeftStickDirectionRatio = 0.35f;
constexpr f32 kRightStickThreshold = 0.35f;

[[nodiscard]] DisplayInput DisplayInputFromMetrics(const platform::DisplayMetrics& metrics) noexcept {
    DisplayInput out{};
    out.drawable_width = metrics.drawable_width;
    out.drawable_height = metrics.drawable_height;
    out.logical_width = metrics.logical_width;
    out.logical_height = metrics.logical_height;
    out.safe_area_logical = DisplayRectPx{metrics.safe_x, metrics.safe_y, metrics.safe_w, metrics.safe_h};
    out.display_scale = metrics.display_scale;
    return out;
}

[[nodiscard]] u32 MapGamepadHeld(const platform::RawGamepadState& gp, const InputActionMap& map,
                                 Vec2& analog_out) noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [button, bit] : map.GamepadBindings()) {
        if (button < kMaxGamepadButtonBits && (gp.buttons_down_mask & (u64{1u} << button)) != 0u) mask |= bit;
    }
    if (gp.left_trigger >= kTriggerPressThreshold) mask |= InputKeyLeftTrigger;
    if (gp.right_trigger >= kTriggerPressThreshold) mask |= InputKeyRightTrigger;

    const f32 len = std::hypot(gp.left_stick.x, gp.left_stick.y);
    if (len >= kLeftStickDeadzone) {
        analog_out = gp.left_stick;
        if (std::abs(gp.left_stick.x) >= kLeftStickDirectionRatio * len) {
            mask |= gp.left_stick.x < 0.0f ? InputKeyLeft : InputKeyRight;
        }
        if (std::abs(gp.left_stick.y) >= kLeftStickDirectionRatio * len) {
            mask |= gp.left_stick.y < 0.0f ? InputKeyUp : InputKeyDown;
        }
    }
    if (std::hypot(gp.right_stick.x, gp.right_stick.y) >= kRightStickThreshold &&
        std::abs(gp.right_stick.x) >= std::abs(gp.right_stick.y)) {
        mask |= gp.right_stick.x < 0.0f ? InputKeyPrevious : InputKeyNext;
    }
    return mask;
}

} // namespace

bool SavePngRgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
    return platform::SavePngRgba8(path, width, height, pixels);
}

u64 QuerySystemRamMb() noexcept {
    return platform::QuerySystemRamMb();
}

Str ResolveDefaultModulePath(StrView compiled, StrView argv0) {
    return platform::ResolveDefaultModulePath(compiled, argv0);
}

bool HeadlessPlatform::Initialize(const WindowDesc& desc) {
    if (!m_host.Initialize(desc)) return false;
    m_display_input = DisplayInputFromMetrics(m_host.CurrentDisplayMetrics());
    m_display_layout = DetectWidescreenLayout(m_display_input);
    return true;
}

void HeadlessPlatform::PollEvents() {
    m_host.PollEvents();
}

void HeadlessPlatform::Shutdown() {
    m_host.Shutdown();
}

SDLWindowPlatform::~SDLWindowPlatform() {
    Shutdown();
}

bool SDLWindowPlatform::Initialize(const WindowDesc& desc) {
    if (!m_host.Initialize(desc)) return false;
    SyncDisplayMetrics();
    m_input_mask = InputKeyNone;
    m_pressed_mask = InputKeyNone;
    m_analog_move = Vec2{0.0f, 0.0f};
    m_editor_toggle_pressed = false;
    return true;
}

void SDLWindowPlatform::WaitEventTimeoutMs(i32 timeout_ms) {
    m_host.WaitEventTimeoutMs(timeout_ms);
    SyncStateFromHost();
}

void SDLWindowPlatform::PollEvents() {
    m_host.PollEvents();
    SyncStateFromHost();
}

bool SDLWindowPlatform::ConsumeEditorTogglePressed() noexcept {
    const bool pressed = m_editor_toggle_pressed;
    m_editor_toggle_pressed = false;
    return pressed;
}

void SDLWindowPlatform::Shutdown() {
    m_host.Shutdown();
    m_input_mask = InputKeyNone;
    m_pressed_mask = InputKeyNone;
    m_analog_move = Vec2{0.0f, 0.0f};
    m_editor_toggle_pressed = false;
}

void SDLWindowPlatform::SyncDisplayMetrics() noexcept {
    m_display_input = DisplayInputFromMetrics(m_host.CurrentDisplayMetrics());
    m_display_layout = DetectWidescreenLayout(m_display_input);
}

void SDLWindowPlatform::SyncStateFromHost() noexcept {
    SyncDisplayMetrics();
    if (!m_host.HasFocus()) {
        m_input_mask = InputKeyNone;
        m_pressed_mask = InputKeyNone;
        m_analog_move = Vec2{0.0f, 0.0f};
        m_editor_toggle_pressed = false;
        return;
    }

    u32 pressed = InputKeyNone;
    for (const u32 sc : m_host.FramePressedKeys()) {
        if (sc == kScancodeF12) m_editor_toggle_pressed = true;
        pressed |= m_action_map.ActionMaskForKey(sc);
    }
    for (const u32 button : m_host.FramePressedGamepadButtons()) {
        pressed |= m_action_map.ActionMaskForGamepadButton(button);
    }

    const MouseState ms = m_host.CurrentMouseState();
    if ((ms.pressed_buttons & kMouseButtonLeft) != 0u) pressed |= InputKeyConfirm;
    if ((ms.pressed_buttons & kMouseButtonRight) != 0u) pressed |= InputKeyCancel;
    if (ms.wheel_y > 0) pressed |= InputKeyUp;
    if (ms.wheel_y < 0) pressed |= InputKeyDown;

    u32 held = InputKeyNone;
    if ((ms.held_buttons & kMouseButtonLeft) != 0u) held |= InputKeyConfirm;
    if ((ms.held_buttons & kMouseButtonRight) != 0u) held |= InputKeyCancel;
    for (const auto& [key, bit] : m_action_map.KeyBindings()) {
        if (m_host.IsKeyDown(key)) held |= bit;
    }
    m_analog_move = Vec2{0.0f, 0.0f};
    held |= MapGamepadHeld(m_host.CurrentGamepadState(), m_action_map, m_analog_move);

    m_pressed_mask = pressed | (held & ~m_input_mask);
    m_input_mask = held;
}

} // namespace client
