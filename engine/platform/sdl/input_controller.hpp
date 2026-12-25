#pragma once

#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <utility>
#include <vector>

namespace platform {

using core::f32;
using core::f64;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;
using core::Vec2;

inline constexpr f32 kDefaultStickDeadzone = 0.25f;
inline constexpr f32 kDefaultTriggerThreshold = 0.25f;
// Exact 60 Hz menu repeat cadence: 15 frames initial delay (0.25s), 4 frames repeat interval (0.0666667s).
inline constexpr f64 kDefaultRepeatDelaySec = 15.0 / 60.0;
inline constexpr f64 kDefaultRepeatIntervalSec = 4.0 / 60.0;
inline constexpr u32 kUnindexedActionBit = 0xFFFFFFFFu;

struct AnalogInputState {
    Vec2 move{0.0f, 0.0f};
    Vec2 look{0.0f, 0.0f};
    f32 left_trigger = 0.0f;
    f32 right_trigger = 0.0f;
};

struct InputActionRecord {
    StrID id{};
    Str name;
    u32 bit_index = kUnindexedActionBit;
    bool held = false;
    bool prev_held = false;
    bool pressed = false;
    bool released = false;
    bool repeated = false;
    bool os_repeat_edge = false;
    f64 hold_time_sec = 0.0;
    f64 repeat_accum_sec = 0.0;
};

// StrID-keyed input controller supporting built-in and custom mod actions,
// right-stick look axes, analog triggers, and held/pressed/released/repeated edges.
class InputController {
public:
    InputController();

    void ResetDefaults();

    // Registers a custom mod action (idempotent if already registered).
    // Returns true if newly registered or already present with valid non-empty id.
    bool RegisterAction(StrID id, StrView name, u32 bit_index = kUnindexedActionBit);
    [[nodiscard]] bool HasAction(StrID id) const noexcept;
    [[nodiscard]] StrID ActionIdByName(StrView name) const noexcept;

    void BindKey(StrID action, u32 scancode);
    void RebindPrimaryKey(StrID action, u32 scancode);
    void ClearKeyBindings(StrID action);
    void BindGamepadButton(StrID action, u32 button);
    void ClearGamepadBindings(StrID action);

    void SetRepeatTiming(f64 initial_delay_sec, f64 repeat_interval_sec) noexcept;
    void SetDeadzone(f32 stick_deadzone, f32 trigger_threshold) noexcept;

    // Frame input feeding (works identically in headless tests and SDL3 host).
    void BeginFrame() noexcept;
    void SetKeyState(u32 scancode, bool down, bool is_repeat = false) noexcept;
    void SetGamepadButtonState(u32 button, bool down) noexcept;
    void SetAnalogAxes(Vec2 left_stick, Vec2 right_stick, f32 left_trigger, f32 right_trigger) noexcept;
    void ClearAllInputs() noexcept;
    void EndFrame(f64 dt_sec = 0.0) noexcept;

    // StrID digital queries.
    [[nodiscard]] bool IsDown(StrID action) const noexcept;
    [[nodiscard]] bool IsPressed(StrID action) const noexcept;
    [[nodiscard]] bool IsReleased(StrID action) const noexcept;
    [[nodiscard]] bool IsRepeated(StrID action) const noexcept;

    // Bitmask views for bit-indexed actions (0..31).
    [[nodiscard]] u32 HeldMask() const noexcept { return m_held_mask; }
    [[nodiscard]] u32 PressedMask() const noexcept { return m_pressed_mask; }
    [[nodiscard]] u32 ReleasedMask() const noexcept { return m_released_mask; }
    [[nodiscard]] u32 RepeatedMask() const noexcept { return m_repeated_mask; }

    // Analog stick & trigger queries.
    [[nodiscard]] AnalogInputState Analog() const noexcept { return m_analog; }
    [[nodiscard]] Vec2 MoveAxes() const noexcept { return m_analog.move; }
    [[nodiscard]] Vec2 LookAxes() const noexcept { return m_analog.look; }
    [[nodiscard]] f32 LookX() const noexcept { return m_analog.look.x; }
    [[nodiscard]] f32 LookY() const noexcept { return m_analog.look.y; }
    [[nodiscard]] f32 LeftTrigger() const noexcept { return m_analog.left_trigger; }
    [[nodiscard]] f32 RightTrigger() const noexcept { return m_analog.right_trigger; }

    [[nodiscard]] const std::vector<std::pair<u32, StrID>>& KeyBindings() const noexcept { return m_key_bindings; }
    [[nodiscard]] const std::vector<std::pair<u32, StrID>>& GamepadBindings() const noexcept {
        return m_gamepad_bindings;
    }

    [[nodiscard]] Str SerializeToml() const;
    bool LoadToml(StrView content);

    [[nodiscard]] static Str ScancodeName(u32 scancode);
    [[nodiscard]] static u32 ScancodeFromName(StrView name);

private:
    static constexpr usize kMaxScancodes = 512u;
    static constexpr usize kMaxGamepadButtons = 64u;

    [[nodiscard]] static Vec2 ApplyRadialDeadzone(Vec2 raw, f32 deadzone) noexcept;
    [[nodiscard]] InputActionRecord* FindAction(StrID id) noexcept;
    [[nodiscard]] const InputActionRecord* FindAction(StrID id) const noexcept;
    void CollectDigitalBindings() noexcept;
    void MirrorAnalogDirections() noexcept;
    void UpdateEdgesAndMasks(f64 clamped_dt) noexcept;

    std::vector<InputActionRecord> m_actions;
    ankerl::unordered_dense::map<u64, usize> m_action_index;
    std::vector<std::pair<u32, StrID>> m_key_bindings;
    std::vector<std::pair<u32, StrID>> m_gamepad_bindings;
    std::vector<u8> m_key_down;
    std::vector<u8> m_key_repeat_frame;
    std::vector<u8> m_gamepad_down;
    AnalogInputState m_analog{};
    f32 m_stick_deadzone = kDefaultStickDeadzone;
    f32 m_trigger_threshold = kDefaultTriggerThreshold;
    f64 m_repeat_delay_sec = kDefaultRepeatDelaySec;
    f64 m_repeat_interval_sec = kDefaultRepeatIntervalSec;
    u32 m_held_mask = 0u;
    u32 m_pressed_mask = 0u;
    u32 m_released_mask = 0u;
    u32 m_repeated_mask = 0u;
};

} // namespace platform
