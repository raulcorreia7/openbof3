#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <platform/input_controller.hpp>
#include <sstream>
#include <toml++/toml.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace platform {

namespace {

constexpr u32 kMaxBitIndex = 31u;
constexpr u32 kDecimalRadix = 10u;
constexpr usize kKeyPrefixLen = 4u;
constexpr f32 kStickDirectionRatio = 0.35f;

// USB HID scancode constants (identical with or without SDL3).
constexpr u32 kScancodeA = 4u;
constexpr u32 kScancodeC = 6u;
constexpr u32 kScancodeD = 7u;
constexpr u32 kScancodeE = 8u;
constexpr u32 kScancodeF = 9u;
constexpr u32 kScancodeI = 12u;
constexpr u32 kScancodeJ = 13u;
constexpr u32 kScancodeK = 14u;
constexpr u32 kScancodeL = 15u;
constexpr u32 kScancodeM = 16u;
constexpr u32 kScancodeN = 17u;
constexpr u32 kScancodeQ = 20u;
constexpr u32 kScancodeR = 21u;
constexpr u32 kScancodeS = 22u;
constexpr u32 kScancodeU = 24u;
constexpr u32 kScancodeV = 25u;
constexpr u32 kScancodeW = 26u;
constexpr u32 kScancodeX = 27u;
constexpr u32 kScancodeZ = 29u;
constexpr u32 kScancodeReturn = 40u;
constexpr u32 kScancodeEscape = 41u;
constexpr u32 kScancodeBackspace = 42u;
constexpr u32 kScancodeTab = 43u;
constexpr u32 kScancodeSpace = 44u;
constexpr u32 kScancodeBackslash = 49u;
constexpr u32 kScancodePageUp = 75u;
constexpr u32 kScancodePageDown = 78u;
constexpr u32 kScancodeRight = 79u;
constexpr u32 kScancodeLeft = 80u;
constexpr u32 kScancodeDown = 81u;
constexpr u32 kScancodeUp = 82u;
constexpr u32 kScancodeLShift = 225u;
constexpr u32 kScancodeRShift = 229u;

// Canonical SDL3 gamepad button indices (identical with or without SDL3).
constexpr u32 kGamepadSouth = 0u;
constexpr u32 kGamepadEast = 1u;
constexpr u32 kGamepadWest = 2u;
constexpr u32 kGamepadNorth = 3u;
constexpr u32 kGamepadBack = 4u;
constexpr u32 kGamepadStart = 6u;
constexpr u32 kGamepadLeftStick = 7u;
constexpr u32 kGamepadRightStick = 8u;
constexpr u32 kGamepadLeftShoulder = 9u;
constexpr u32 kGamepadRightShoulder = 10u;
constexpr u32 kGamepadDpadUp = 11u;
constexpr u32 kGamepadDpadDown = 12u;
constexpr u32 kGamepadDpadLeft = 13u;
constexpr u32 kGamepadDpadRight = 14u;

struct BuiltinAction {
    StrView name;
    u32 bit_index;
};

constexpr BuiltinAction kBuiltinActions[] = {
    {"up", 0u},           {"down", 1u},          {"left", 2u},          {"right", 3u},
    {"confirm", 4u},      {"cancel", 5u},        {"menu", 6u},          {"escape", 7u},
    {"action", 8u},       {"leader", 9u},        {"rotate_left", 10u},  {"rotate_right", 11u},
    {"aux_north", 12u},   {"aux_west", 13u},     {"left_trigger", 14u}, {"right_trigger", 15u},
    {"select", 16u},      {"left_stick", 17u},   {"right_stick", 18u},  {"quick_save", 19u},
    {"quick_load", 20u},  {"rewind", 21u},       {"reload_mods", 22u},  {"pause", 23u},
    {"frame_step", 24u},  {"fast_forward", 25u}, {"screenshot", 26u},   {"mods", 27u},
    {"dev_overlay", 28u}, {"dev_console", 29u},
};

constexpr std::pair<u32, StrView> kDefaultKeyMap[] = {
    // Movement: WASD + Arrows
    {kScancodeUp, "up"},
    {kScancodeW, "up"},
    {kScancodeDown, "down"},
    {kScancodeS, "down"},
    {kScancodeLeft, "left"},
    {kScancodeA, "left"},
    {kScancodeRight, "right"},
    {kScancodeD, "right"},
    // Confirm: Return / Space / Z / J
    {kScancodeReturn, "confirm"},
    {kScancodeSpace, "confirm"},
    {kScancodeZ, "confirm"},
    {kScancodeJ, "confirm"},
    // Cancel / Dash: LShift / RShift / X / Backspace / K
    {kScancodeLShift, "cancel"},
    {kScancodeRShift, "cancel"},
    {kScancodeX, "cancel"},
    {kScancodeBackspace, "cancel"},
    {kScancodeK, "cancel"},
    // Escape
    {kScancodeEscape, "escape"},
    // Action: F / C / U
    {kScancodeF, "action"},
    {kScancodeC, "action"},
    {kScancodeU, "action"},
    // Leader: R / L
    {kScancodeR, "leader"},
    {kScancodeL, "leader"},
    // Camera rotate: Q / E / PageUp / PageDown
    {kScancodeQ, "rotate_left"},
    {kScancodePageUp, "rotate_left"},
    {kScancodeE, "rotate_right"},
    {kScancodePageDown, "rotate_right"},
    // Aux north: V / I
    {kScancodeV, "aux_north"},
    {kScancodeI, "aux_north"},
    // Menu: Tab / M
    {kScancodeTab, "menu"},
    {kScancodeM, "menu"},
    // Select: N / Backslash
    {kScancodeN, "select"},
    {kScancodeBackslash, "select"},
};

constexpr std::pair<u32, StrView> kDefaultGamepadMap[] = {
    {kGamepadDpadUp, "up"},
    {kGamepadDpadDown, "down"},
    {kGamepadDpadLeft, "left"},
    {kGamepadDpadRight, "right"},
    {kGamepadSouth, "confirm"},
    {kGamepadEast, "cancel"},
    {kGamepadWest, "action"},
    {kGamepadWest, "aux_west"},
    {kGamepadNorth, "aux_north"},
    {kGamepadLeftShoulder, "rotate_left"},
    {kGamepadRightShoulder, "rotate_right"},
    {kGamepadBack, "select"},
    {kGamepadBack, "leader"},
    {kGamepadStart, "menu"},
    {kGamepadLeftStick, "left_stick"},
    {kGamepadRightStick, "right_stick"},
};

} // namespace

InputController::InputController()
    : m_key_down(kMaxScancodes, 0u), m_key_repeat_frame(kMaxScancodes, 0u), m_gamepad_down(kMaxGamepadButtons, 0u) {
    ResetDefaults();
}

void InputController::ResetDefaults() {
    m_actions.clear();
    m_action_index.clear();
    m_key_bindings.clear();
    m_gamepad_bindings.clear();
    ClearAllInputs();

    for (const auto& entry : kBuiltinActions) {
        (void)RegisterAction(StrID{entry.name}, entry.name, entry.bit_index);
    }
    for (const auto& [scancode, name] : kDefaultKeyMap) {
        BindKey(StrID{name}, scancode);
    }
    for (const auto& [button, name] : kDefaultGamepadMap) {
        BindGamepadButton(StrID{name}, button);
    }
}

bool InputController::RegisterAction(StrID id, StrView name, u32 bit_index) {
    if (!id) return false;
    const auto it = std::ranges::lower_bound(m_action_index, id.hash, {}, &std::pair<u64, usize>::first);
    if (it != m_action_index.end() && it->first == id.hash) return true;
    const usize idx = m_actions.size();
    InputActionRecord rec{};
    rec.id = id;
    rec.name = Str{name};
    rec.bit_index = bit_index;
    m_actions.push_back(std::move(rec));
    m_action_index.emplace(it, id.hash, idx);
    return true;
}

bool InputController::HasAction(StrID id) const noexcept {
    if (!id) return false;
    const auto it = std::ranges::lower_bound(m_action_index, id.hash, {}, &std::pair<u64, usize>::first);
    return it != m_action_index.end() && it->first == id.hash;
}

StrID InputController::ActionIdByName(StrView name) const noexcept {
    if (name.empty()) return {};
    const StrID id{name};
    return HasAction(id) ? id : StrID{};
}

void InputController::BindKey(StrID action, u32 scancode) {
    if (!action || scancode == 0u || !HasAction(action)) return;
    for (const auto& [sc, act] : m_key_bindings) {
        if (sc == scancode && act == action) return;
    }
    m_key_bindings.emplace_back(scancode, action);
}

void InputController::RebindPrimaryKey(StrID action, u32 scancode) {
    if (!action || scancode == 0u || !HasAction(action)) return;
    std::erase_if(m_key_bindings, [&](const auto& pair) { return pair.first == scancode || pair.second == action; });
    m_key_bindings.emplace_back(scancode, action);
}

void InputController::ClearKeyBindings(StrID action) {
    std::erase_if(m_key_bindings, [&](const auto& pair) { return pair.second == action; });
}

void InputController::BindGamepadButton(StrID action, u32 button) {
    if (!action || !HasAction(action)) return;
    for (const auto& [btn, act] : m_gamepad_bindings) {
        if (btn == button && act == action) return;
    }
    m_gamepad_bindings.emplace_back(button, action);
}

void InputController::ClearGamepadBindings(StrID action) {
    std::erase_if(m_gamepad_bindings, [&](const auto& pair) { return pair.second == action; });
}

void InputController::SetRepeatTiming(f64 initial_delay_sec, f64 repeat_interval_sec) noexcept {
    m_repeat_delay_sec = std::max(0.0, initial_delay_sec);
    m_repeat_interval_sec = std::max(0.0, repeat_interval_sec);
}

void InputController::SetDeadzone(f32 stick_deadzone, f32 trigger_threshold) noexcept {
    m_stick_deadzone = std::clamp(stick_deadzone, 0.0f, 1.0f);
    m_trigger_threshold = std::clamp(trigger_threshold, 0.0f, 1.0f);
}

void InputController::BeginFrame() noexcept {
    std::ranges::fill(m_key_repeat_frame, static_cast<u8>(0u));
    for (auto& rec : m_actions) {
        rec.os_repeat_edge = false;
    }
}

void InputController::SetKeyState(u32 scancode, bool down, bool is_repeat) noexcept {
    if (scancode >= m_key_down.size()) return;
    m_key_down[scancode] = down ? 1u : 0u;
    if (down && is_repeat) m_key_repeat_frame[scancode] = 1u;
}

void InputController::SetGamepadButtonState(u32 button, bool down) noexcept {
    if (button >= m_gamepad_down.size()) return;
    m_gamepad_down[button] = down ? 1u : 0u;
}

Vec2 InputController::ApplyRadialDeadzone(Vec2 raw, f32 deadzone) noexcept {
    const f32 len = std::hypot(raw.x, raw.y);
    if (len < deadzone || len <= 0.0f) return Vec2{0.0f, 0.0f};
    const f32 clamped_len = std::min(len, 1.0f);
    const f32 scale = (deadzone < 1.0f) ? ((clamped_len - deadzone) / (1.0f - deadzone)) / len : 0.0f;
    return Vec2{raw.x * scale, raw.y * scale};
}

void InputController::SetAnalogAxes(Vec2 left_stick, Vec2 right_stick, f32 left_trigger, f32 right_trigger) noexcept {
    m_analog.move = ApplyRadialDeadzone(left_stick, m_stick_deadzone);
    m_analog.look = ApplyRadialDeadzone(right_stick, m_stick_deadzone);
    m_analog.left_trigger = std::clamp(left_trigger, 0.0f, 1.0f);
    m_analog.right_trigger = std::clamp(right_trigger, 0.0f, 1.0f);
}

void InputController::ClearAllInputs() noexcept {
    std::ranges::fill(m_key_down, static_cast<u8>(0u));
    std::ranges::fill(m_key_repeat_frame, static_cast<u8>(0u));
    std::ranges::fill(m_gamepad_down, static_cast<u8>(0u));
    m_analog = AnalogInputState{};
    for (auto& rec : m_actions) {
        rec.held = false;
        rec.prev_held = false;
        rec.pressed = false;
        rec.released = false;
        rec.repeated = false;
        rec.os_repeat_edge = false;
        rec.hold_time_sec = 0.0;
        rec.repeat_accum_sec = 0.0;
    }
    m_held_mask = 0u;
    m_pressed_mask = 0u;
    m_released_mask = 0u;
    m_repeated_mask = 0u;
}

void InputController::CollectDigitalBindings() noexcept {
    for (const auto& [scancode, action] : m_key_bindings) {
        if (scancode >= m_key_down.size()) continue;
        if (auto* rec = FindAction(action)) {
            if (m_key_down[scancode] != 0u) rec->held = true;
            if (m_key_repeat_frame[scancode] != 0u) rec->os_repeat_edge = true;
        }
    }
    for (const auto& [button, action] : m_gamepad_bindings) {
        if (button < m_gamepad_down.size() && m_gamepad_down[button] != 0u) {
            if (auto* rec = FindAction(action)) rec->held = true;
        }
    }
}

void InputController::MirrorAnalogDirections() noexcept {
    if (m_analog.left_trigger >= m_trigger_threshold) {
        if (auto* rec = FindAction(StrID{"left_trigger"})) rec->held = true;
        if (auto* rec = FindAction(StrID{"leader"})) rec->held = true;
    }
    if (m_analog.right_trigger >= m_trigger_threshold) {
        if (auto* rec = FindAction(StrID{"right_trigger"})) rec->held = true;
        if (auto* rec = FindAction(StrID{"leader"})) rec->held = true;
    }
    const f32 move_len = std::hypot(m_analog.move.x, m_analog.move.y);
    if (move_len <= 0.0f) return;
    if (std::abs(m_analog.move.x) >= kStickDirectionRatio * move_len) {
        if (auto* rec = FindAction(StrID{m_analog.move.x < 0.0f ? "left" : "right"})) rec->held = true;
    }
    if (std::abs(m_analog.move.y) >= kStickDirectionRatio * move_len) {
        if (auto* rec = FindAction(StrID{m_analog.move.y < 0.0f ? "up" : "down"})) rec->held = true;
    }
}

void InputController::UpdateEdgesAndMasks(f64 clamped_dt) noexcept {
    m_held_mask = 0u;
    m_pressed_mask = 0u;
    m_released_mask = 0u;
    m_repeated_mask = 0u;

    for (auto& rec : m_actions) {
        rec.pressed = rec.held && !rec.prev_held;
        rec.released = !rec.held && rec.prev_held;
        rec.repeated = rec.os_repeat_edge;
        if (!rec.held || rec.pressed) {
            rec.hold_time_sec = 0.0;
            rec.repeat_accum_sec = 0.0;
        } else if (clamped_dt > 0.0 && m_repeat_interval_sec > 0.0) {
            rec.hold_time_sec += clamped_dt;
            if (rec.hold_time_sec >= m_repeat_delay_sec) {
                rec.repeat_accum_sec += clamped_dt;
                if (rec.repeat_accum_sec >= m_repeat_interval_sec) {
                    rec.repeat_accum_sec = std::fmod(rec.repeat_accum_sec, m_repeat_interval_sec);
                    rec.repeated = true;
                }
            }
        }
        if (rec.bit_index <= kMaxBitIndex) {
            const u32 bit = 1u << rec.bit_index;
            if (rec.held) m_held_mask |= bit;
            if (rec.pressed) m_pressed_mask |= bit;
            if (rec.released) m_released_mask |= bit;
            if (rec.repeated) m_repeated_mask |= bit;
        }
    }
}

void InputController::EndFrame(f64 dt_sec) noexcept {
    for (auto& rec : m_actions) {
        rec.prev_held = rec.held;
        rec.held = false;
    }
    CollectDigitalBindings();
    MirrorAnalogDirections();
    UpdateEdgesAndMasks(std::max(0.0, dt_sec));
}

InputActionRecord* InputController::FindAction(StrID id) noexcept {
    if (!id) return nullptr;
    const auto it = std::ranges::lower_bound(m_action_index, id.hash, {}, &std::pair<u64, usize>::first);
    return (it != m_action_index.end() && it->first == id.hash) ? &m_actions[it->second] : nullptr;
}

const InputActionRecord* InputController::FindAction(StrID id) const noexcept {
    if (!id) return nullptr;
    const auto it = std::ranges::lower_bound(m_action_index, id.hash, {}, &std::pair<u64, usize>::first);
    return (it != m_action_index.end() && it->first == id.hash) ? &m_actions[it->second] : nullptr;
}

bool InputController::IsDown(StrID action) const noexcept {
    const auto* rec = FindAction(action);
    return rec != nullptr && rec->held;
}

bool InputController::IsPressed(StrID action) const noexcept {
    const auto* rec = FindAction(action);
    return rec != nullptr && rec->pressed;
}

bool InputController::IsReleased(StrID action) const noexcept {
    const auto* rec = FindAction(action);
    return rec != nullptr && rec->released;
}

bool InputController::IsRepeated(StrID action) const noexcept {
    const auto* rec = FindAction(action);
    return rec != nullptr && rec->repeated;
}

Str InputController::ScancodeName(u32 scancode) {
#if defined(ENGINE_HAS_SDL3)
    if (const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode)); name != nullptr && *name != '\0') {
        return Str{name};
    }
#endif
    return "Key#" + std::to_string(scancode);
}

u32 InputController::ScancodeFromName(StrView name) {
    if (name.empty()) return 0u;
    if (name.starts_with("Key#")) {
        u32 value = 0u;
        for (char c : name.substr(kKeyPrefixLen)) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return 0u;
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

Str InputController::SerializeToml() const {
    std::ostringstream out;
    out << "[keyboard]\n";
    for (const auto& rec : m_actions) {
        if (rec.name.empty()) continue;
        const bool bare = std::ranges::all_of(
            rec.name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; });
        if (bare) {
            out << rec.name;
        } else {
            out << std::quoted(rec.name);
        }
        out << " = [";
        bool first = true;
        for (const auto& [sc, act] : m_key_bindings) {
            if (act != rec.id) continue;
            if (!first) out << ", ";
            first = false;
            out << std::quoted(ScancodeName(sc));
        }
        out << "]\n";
    }
    return out.str();
}

bool InputController::LoadToml(StrView content) {
    try {
        const auto document = toml::parse(content);
        const auto* keyboard = document["keyboard"].as_table();
        if (keyboard == nullptr) return false;
        auto updated = *this;
        bool changed = false;
        for (const auto& [key, value] : *keyboard) {
            const StrView name = key.str();
            const StrID id{name};
            if (!updated.HasAction(id)) (void)updated.RegisterAction(id, name);
            const auto* codes = value.as_array();
            if (codes == nullptr) return false;
            updated.ClearKeyBindings(id);
            for (const auto& entry : *codes) {
                const auto code_name = entry.value<StrView>();
                if (!code_name) return false;
                const u32 code = ScancodeFromName(*code_name);
                if (code == 0u) return false;
                updated.BindKey(id, code);
            }
            changed = true;
        }
        if (changed) *this = std::move(updated);
        return changed;
    } catch (const toml::parse_error&) {
        return false;
    }
}

} // namespace platform
