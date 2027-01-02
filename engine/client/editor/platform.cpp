#include <engine/client/editor/platform.hpp>

#include <bit>
#include <cmath>

namespace client {

namespace {

constexpr u32 kMaxGamepadButtonBits = 64u;
constexpr f32 kTriggerPressThreshold = 0.25f;
constexpr f32 kLeftStickDeadzone = 0.25f;
constexpr f32 kLeftStickDirectionRatio = 0.35f;
constexpr f32 kRightStickDeadzone = 0.25f;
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

[[nodiscard]] u32 ButtonMask(u64 raw, const InputActionMap& map) noexcept {
    u32 mask = 0u;
    while (raw != 0u) {
        mask |= map.ActionMaskForGamepadButton(static_cast<u32>(std::countr_zero(raw)));
        raw &= raw - 1u;
    }
    return mask;
}

void ReadAxes(const platform::RawGamepadState& gp, GamepadInput& out) noexcept {
    out.trigger_l = std::clamp(gp.left_trigger, 0.0f, 1.0f);
    out.trigger_r = std::clamp(gp.right_trigger, 0.0f, 1.0f);
    if (out.trigger_l > kTriggerPressThreshold) out.held |= InputKeyLeftTrigger;
    if (out.trigger_r > kTriggerPressThreshold) out.held |= InputKeyRightTrigger;
    const f32 len = std::hypot(gp.left_stick.x, gp.left_stick.y);
    if (len >= kLeftStickDeadzone) {
        out.move = gp.left_stick;
        if (std::abs(gp.left_stick.x) >= kLeftStickDirectionRatio * len)
            out.held |= gp.left_stick.x < 0.0f ? InputKeyLeft : InputKeyRight;
        if (std::abs(gp.left_stick.y) >= kLeftStickDirectionRatio * len)
            out.held |= gp.left_stick.y < 0.0f ? InputKeyUp : InputKeyDown;
    }
    if (std::hypot(gp.right_stick.x, gp.right_stick.y) >= kRightStickDeadzone) out.look = gp.right_stick;
}

[[nodiscard]] constexpr u64 PadButton(platform::GamepadButton button) noexcept {
    return u64{1} << static_cast<u32>(button);
}

} // namespace

GamepadInput GamepadSampler::Sample(const platform::RawGamepadState& pad, Span<const u32> pressed,
                                    const InputActionMap& map, f64 dt_sec) noexcept {
    using Button = platform::GamepadButton;
    constexpr u64 kStart = PadButton(Button::Start);
    constexpr u64 kBack = PadButton(Button::Back);
    constexpr std::pair<u64, Shortcut> kChords[] = {
        {PadButton(Button::LeftStick) | PadButton(Button::RightStick), Shortcut::HostMenu},
        {kStart | kBack, Shortcut::Controls},
        {kBack | PadButton(Button::North), Shortcut::Guide},
    };
    GamepadInput out{};
    u64 edges = 0u;
    for (const u32 button : pressed) {
        if (button < kMaxGamepadButtonBits) edges |= u64{1} << button;
    }
    const u64 down = pad.buttons_down_mask;
    m_suppressed &= down;
    for (const auto& [buttons, shortcut] : kChords) {
        if (((down | edges) & buttons) != buttons) continue;
        if ((m_suppressed & buttons) == 0u) out.shortcut = shortcut;
        m_suppressed |= buttons;
        break;
    }
    if (m_recovery.Step((down & kStart) != 0u, (down & kBack) != 0u, dt_sec)) out.shortcut = Shortcut::HostMenu;
    out.held = ButtonMask(down & ~m_suppressed, map);
    out.pressed = ButtonMask(edges & ~m_suppressed, map);
    ReadAxes(pad, out);
    return out;
}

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

bool ClientWindow::Initialize(const WindowDesc& desc) {
    ClearInput();
    const bool ready = m_host.Initialize(desc);
    if (ready) SyncDisplayMetrics();
    return ready;
}

void ClientWindow::ClearInput() noexcept {
    m_input_mask = InputKeyNone;
    m_pressed_mask = InputKeyNone;
    m_repeated_mask = InputKeyNone;
    m_pad = {};
    m_hold_time_sec.fill(0.0);
    m_repeat_accum_sec.fill(0.0);
    m_gamepad = {};
    m_shortcuts.clear();
}

bool ClientWindow::HasFocus() const noexcept {
    return m_host.HasFocus();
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

void ClientWindow::SyncDisplayMetrics() noexcept {
    m_display_input = DisplayInputFromMetrics(m_host.CurrentDisplayMetrics());
    m_display_layout = DetectWidescreenLayout(m_display_input);
}

void ClientWindow::SyncStateFromHost(f64 dt_sec) noexcept {
    SyncDisplayMetrics();
    if (!m_host.HasFocus()) {
        ClearInput();
        return;
    }
    m_shortcuts.clear();

    m_pad = m_gamepad.Sample(m_host.CurrentGamepadState(), m_host.FramePressedGamepadButtons(), m_action_map, dt_sec);
    if (m_pad.shortcut != Shortcut::None) m_shortcuts.push_back(m_pad.shortcut);
    u32 pressed = m_pad.pressed;
    for (const u32 key : m_host.FramePressedKeys()) {
        const auto shortcut = ShortcutForKey(key);
        if (shortcut != Shortcut::None)
            m_shortcuts.push_back(shortcut);
        else
            pressed |= m_action_map.ActionMaskForKey(key);
    }
    const MouseState ms = m_host.CurrentMouseState();
    if ((ms.pressed_buttons & kMouseButtonLeft) != 0u) pressed |= InputKeyConfirm;
    if ((ms.pressed_buttons & kMouseButtonRight) != 0u) pressed |= InputKeyCancel;
    if (ms.wheel_y > 0) pressed |= InputKeyUp;
    if (ms.wheel_y < 0) pressed |= InputKeyDown;

    u32 held = m_pad.held;
    if ((ms.held_buttons & kMouseButtonLeft) != 0u) held |= InputKeyConfirm;
    if ((ms.held_buttons & kMouseButtonRight) != 0u) held |= InputKeyCancel;
    for (const auto& [key, bit] : m_action_map.KeyBindings()) {
        if (m_host.IsChordDown(key)) held |= bit;
    }
    m_repeated_mask = UpdateBitRepeats(held, m_input_mask, dt_sec, m_hold_time_sec, m_repeat_accum_sec);
    m_pressed_mask = pressed | (held & ~m_input_mask);
    m_input_mask = held;
}

} // namespace client
