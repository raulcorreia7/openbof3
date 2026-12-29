#include <engine/client/editor/platform.hpp>

#include <cmath>

namespace client {

namespace {

constexpr u32 kScancodeF12 = 69u;
constexpr u32 kMaxGamepadButtonBits = 64u;
constexpr f32 kTriggerPressThreshold = 0.25f;
constexpr f32 kLeftStickDeadzone = 0.25f;
constexpr f32 kLeftStickDirectionRatio = 0.35f;
constexpr f32 kRightStickDeadzone = 0.25f;
constexpr f32 kRightStickThreshold = 0.35f;
constexpr f64 kRepeatDelaySec = 15.0 / 60.0;
constexpr f64 kRepeatIntervalSec = 4.0 / 60.0;
constexpr u32 kInputMaskBits = 32u;

[[nodiscard]] u32 UpdateBitRepeats(u32 held, u32 prev_held, f64 dt_sec, std::array<f64, kInputMaskBits>& hold_time,
                                   std::array<f64, kInputMaskBits>& repeat_accum) noexcept {
    const f64 dt = (std::isfinite(dt_sec) && dt_sec > 0.0) ? dt_sec : 0.0;
    u32 repeated = InputKeyNone;
    for (u32 bit = 0u; bit < kInputMaskBits; ++bit) {
        const u32 mask = u32{1u} << bit;
        if ((held & mask) == 0u) {
            hold_time[bit] = 0.0;
            repeat_accum[bit] = 0.0;
            continue;
        }
        if ((prev_held & mask) == 0u) {
            hold_time[bit] = 0.0;
            repeat_accum[bit] = 0.0;
            continue;
        }
        hold_time[bit] += dt;
        if (hold_time[bit] >= kRepeatDelaySec) {
            repeat_accum[bit] += dt;
            if (repeat_accum[bit] >= kRepeatIntervalSec) {
                repeat_accum[bit] = std::fmod(repeat_accum[bit], kRepeatIntervalSec);
                repeated |= mask;
            }
        }
    }
    return repeated;
}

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

[[nodiscard]] u32 MapGamepadHeld(const platform::RawGamepadState& gp, const InputActionMap& map, Vec2& analog_out,
                                 Vec2& look_out, f32& trigger_l_out, f32& trigger_r_out) noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [button, bit] : map.GamepadBindings()) {
        if (button < kMaxGamepadButtonBits && (gp.buttons_down_mask & (u64{1u} << button)) != 0u) mask |= bit;
    }
    trigger_l_out = std::clamp(gp.left_trigger, 0.0f, 1.0f);
    trigger_r_out = std::clamp(gp.right_trigger, 0.0f, 1.0f);
    if (trigger_l_out >= kTriggerPressThreshold) mask |= InputKeyLeftTrigger | InputKeyLeader;
    if (trigger_r_out >= kTriggerPressThreshold) mask |= InputKeyRightTrigger | InputKeyLeader;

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
    const f32 right_len = std::hypot(gp.right_stick.x, gp.right_stick.y);
    if (right_len >= kRightStickDeadzone) {
        look_out = gp.right_stick;
    }
    if (right_len >= kRightStickThreshold && std::abs(gp.right_stick.x) >= std::abs(gp.right_stick.y)) {
        mask |= gp.right_stick.x < 0.0f ? InputKeyPrevious : InputKeyNext;
    }
    return mask;
}

} // namespace

InputActionMap::InputActionMap() {
    ResetDefaults();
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

ClientWindow::~ClientWindow() {
    Shutdown();
}

bool ClientWindow::Initialize(const WindowDesc& desc) {
    if (!m_host.Initialize(desc)) return false;
    SyncDisplayMetrics();
    m_input_mask = InputKeyNone;
    m_pressed_mask = InputKeyNone;
    m_repeated_mask = InputKeyNone;
    m_analog_move = Vec2{0.0f, 0.0f};
    m_analog_look = Vec2{0.0f, 0.0f};
    m_left_trigger = 0.0f;
    m_right_trigger = 0.0f;
    m_hold_time_sec.fill(0.0);
    m_repeat_accum_sec.fill(0.0);
    m_last_gamepad_name.clear();
    m_had_gamepad_active = false;
    m_editor_toggle_pressed = false;
    return true;
}

void ClientWindow::WaitEventTimeoutMs(i32 timeout_ms) {
    m_host.WaitEventTimeoutMs(timeout_ms);
    SyncStateFromHost(0.0);
}

void ClientWindow::PollEvents() {
    PollEvents(0.0);
}

void ClientWindow::PollEvents(f64 dt_sec) {
    m_host.PollEvents();
    SyncStateFromHost(dt_sec);
}

Str ClientWindow::TakeTextInput() {
    return m_host.TakeTextInput();
}

std::vector<u32> ClientWindow::DrainPressedScancodes() {
    return m_host.DrainPressedScancodes();
}

void ClientWindow::Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept {
    m_host.Rumble(low_frequency, high_frequency, duration_ms);
}

bool ClientWindow::ConsumeEditorTogglePressed() noexcept {
    const bool pressed = m_editor_toggle_pressed;
    m_editor_toggle_pressed = false;
    return pressed;
}

void ClientWindow::Shutdown() {
    m_host.Shutdown();
    m_input_mask = InputKeyNone;
    m_pressed_mask = InputKeyNone;
    m_repeated_mask = InputKeyNone;
    m_analog_move = Vec2{0.0f, 0.0f};
    m_analog_look = Vec2{0.0f, 0.0f};
    m_left_trigger = 0.0f;
    m_right_trigger = 0.0f;
    m_hold_time_sec.fill(0.0);
    m_repeat_accum_sec.fill(0.0);
    m_last_gamepad_name.clear();
    m_had_gamepad_active = false;
    m_editor_toggle_pressed = false;
}

void ClientWindow::SyncDisplayMetrics() noexcept {
    m_display_input = DisplayInputFromMetrics(m_host.CurrentDisplayMetrics());
    m_display_layout = DetectWidescreenLayout(m_display_input);
}

void ClientWindow::SyncGamepadConnectionState() noexcept {
    const StrView active_gamepad = m_host.ActiveGamepadName();
    const bool gamepad_active = !active_gamepad.empty();
    if (gamepad_active != m_had_gamepad_active || (gamepad_active && active_gamepad != m_last_gamepad_name)) {
        ++m_gamepad_reconnect_gen;
        m_had_gamepad_active = gamepad_active;
        m_last_gamepad_name.assign(active_gamepad.begin(), active_gamepad.end());
    }
}

void ClientWindow::SyncStateFromHost(f64 dt_sec) noexcept {
    SyncDisplayMetrics();
    SyncGamepadConnectionState();
    if (!m_host.HasFocus()) {
        m_input_mask = InputKeyNone;
        m_pressed_mask = InputKeyNone;
        m_repeated_mask = InputKeyNone;
        m_analog_move = Vec2{0.0f, 0.0f};
        m_analog_look = Vec2{0.0f, 0.0f};
        m_left_trigger = 0.0f;
        m_right_trigger = 0.0f;
        m_hold_time_sec.fill(0.0);
        m_repeat_accum_sec.fill(0.0);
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
    m_analog_look = Vec2{0.0f, 0.0f};
    m_left_trigger = 0.0f;
    m_right_trigger = 0.0f;
    held |= MapGamepadHeld(m_host.CurrentGamepadState(), m_action_map, m_analog_move, m_analog_look, m_left_trigger,
                           m_right_trigger);

    m_repeated_mask = UpdateBitRepeats(held, m_input_mask, dt_sec, m_hold_time_sec, m_repeat_accum_sec);
    m_pressed_mask = pressed | (held & ~m_input_mask);
    m_input_mask = held;
}

} // namespace client
