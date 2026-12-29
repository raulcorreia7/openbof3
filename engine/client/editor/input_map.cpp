#include <engine/client/editor/platform.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/platform/sdl/window.hpp>

#include <algorithm>
#include <iterator>

namespace client {

namespace {

constexpr std::pair<u32, StrView> kActionNames[] = {
    {InputKeyUp, "up"},
    {InputKeyDown, "down"},
    {InputKeyLeft, "left"},
    {InputKeyRight, "right"},
    {InputKeyConfirm, "confirm"},
    {InputKeyCancel, "cancel"},
    {InputKeyMenu, "menu"},
    {InputKeySelect, "select"},
    {InputKeyLeftStick, "left_stick"},
    {InputKeyRightStick, "right_stick"},
    {InputKeyAction, "action"},
    {InputKeyLeader, "leader"},
    {InputKeyPrevious, "rotate_left"},
    {InputKeyNext, "rotate_right"},
    {InputKeyAuxNorth, "aux_north"},
    {InputKeyAuxWest, "aux_west"},
    {InputKeySave, "quick_save"},
    {InputKeyLoad, "quick_load"},
    {InputKeyRewind, "rewind"},
    {InputKeyReload, "reload_mods"},
    {InputKeyReloadGame, "reload_module"},
    {InputKeyShare, "diagnostic"},
    {InputKeyEscape, "escape"},
    {InputKeyPause, "pause"},
    {InputKeyFrameStep, "frame_step"},
    {InputKeyFastForward, "fast_forward"},
    {InputKeyScreenshot, "screenshot"},
    {InputKeyMods, "mods"},
    {InputKeyDevOverlay, "dev_overlay"},
    {InputKeyDevConsole, "dev_console"},
};

constexpr u32 kScancodeA = 4u;
constexpr u32 kScancodeB = 5u;
constexpr u32 kScancodeD = 7u;
constexpr u32 kScancodeE = 8u;
constexpr u32 kScancodeF = 9u;
constexpr u32 kScancodeG = 10u;
constexpr u32 kScancodeH = 11u;
constexpr u32 kScancodeL = 15u;
constexpr u32 kScancodeM = 16u;
constexpr u32 kScancodeP = 19u;
constexpr u32 kScancodeQ = 20u;
constexpr u32 kScancodeR = 21u;
constexpr u32 kScancodeS = 22u;
constexpr u32 kScancodeW = 26u;
constexpr u32 kScancodeX = 27u;
constexpr u32 kScancodeZ = 29u;
constexpr u32 kScancodeReturn = 40u;
constexpr u32 kScancodeEscape = 41u;
constexpr u32 kScancodeBackspace = 42u;
constexpr u32 kScancodeTab = 43u;
constexpr u32 kScancodeSpace = 44u;
constexpr u32 kScancodeGrave = 53u;
constexpr u32 kScancodePeriod = 55u;
constexpr u32 kScancodeF1 = 58u;
constexpr u32 kScancodeF4 = 61u;
constexpr u32 kScancodeF5 = 62u;
constexpr u32 kScancodeF6 = 63u;
constexpr u32 kScancodeF7 = 64u;
constexpr u32 kScancodeF8 = 65u;
constexpr u32 kScancodeF9 = 66u;
constexpr u32 kScancodeF10 = 67u;
constexpr u32 kScancodeF11 = 68u;
constexpr u32 kScancodeF12 = 69u;
constexpr u32 kScancodeRight = 79u;
constexpr u32 kScancodeLeft = 80u;
constexpr u32 kScancodeDown = 81u;
constexpr u32 kScancodeUp = 82u;
constexpr u32 kScancodeLShift = 225u;

constexpr std::pair<u32, u32> kDefaultKeyBindings[] = {
    // USB HID / SDL3 scancode constants (identical even when ENGINE_HAS_SDL3 is off).
    {kScancodeUp, InputKeyUp},
    {kScancodeW, InputKeyUp},
    {kScancodeDown, InputKeyDown},
    {kScancodeS, InputKeyDown},
    {kScancodeLeft, InputKeyLeft},
    {kScancodeA, InputKeyLeft},
    {kScancodeRight, InputKeyRight},
    {kScancodeD, InputKeyRight},
    {kScancodeReturn, InputKeyConfirm},
    {kScancodeSpace, InputKeyConfirm},
    {kScancodeZ, InputKeyConfirm},
    {kScancodeBackspace, InputKeyCancel},
    {kScancodeX, InputKeyCancel},
    {kScancodeTab, InputKeyMenu},
    {kScancodeM, InputKeyMenu},
    {kScancodeEscape, InputKeyEscape},
    {kScancodeH, InputKeyAuxWest},
    {kScancodeB, InputKeyAuxNorth},
    {kScancodeF5, InputKeySave},
    {kScancodeF9, InputKeyLoad},
    {kScancodeR, InputKeyRewind},
    {kScancodeF6, InputKeyReload},
    {kScancodeE, InputKeyNext},
    {kScancodeQ, InputKeyPrevious},
    {kScancodeF, InputKeyAction},
    {kScancodeL, InputKeyLeader},
    {kScancodeF7, InputKeyReloadGame},
    {kScancodeF8, InputKeyShare},
    {kScancodeP, InputKeyPause},
    {kScancodePeriod, InputKeyFrameStep},
    {kScancodeLShift, InputKeyFastForward},
    {kScancodeF12, InputKeyScreenshot},
    {kScancodeF10, InputKeyMods},
    {kScancodeF11, InputKeyDevOverlay},
    {kScancodeGrave, InputKeyDevConsole},
};

constexpr std::pair<u32, u32> kEnhancedKeyBindings[] = {
    {kScancodeUp, InputKeyUp},          {kScancodeW, InputKeyUp},
    {kScancodeDown, InputKeyDown},      {kScancodeS, InputKeyDown},
    {kScancodeLeft, InputKeyLeft},      {kScancodeA, InputKeyLeft},
    {kScancodeRight, InputKeyRight},    {kScancodeD, InputKeyRight},
    {kScancodeReturn, InputKeyConfirm}, {kScancodeSpace, InputKeyConfirm},
    {kScancodeZ, InputKeyConfirm},      {kScancodeBackspace, InputKeyCancel},
    {kScancodeX, InputKeyCancel},       {kScancodeEscape, InputKeyMenu},
    {kScancodeEscape, InputKeyEscape},  {kScancodeF1, InputKeyShare},
    {kScancodeG, InputKeySelect},       {kScancodeTab, InputKeyFastForward},
    {kScancodeF4, InputKeyRewind},      {kScancodeF5, InputKeySave},
    {kScancodeF6, InputKeyMods},        {kScancodeF7, InputKeyLoad},
    {kScancodeF8, InputKeyDevOverlay},  {kScancodeF9, InputKeyDevConsole},
    {kScancodeF11, InputKeyReload},     {kScancodeF12, InputKeyScreenshot},
    {kScancodeP, InputKeyPause},        {kScancodePeriod, InputKeyFrameStep},
    {kScancodeE, InputKeyNext},         {kScancodeQ, InputKeyPrevious},
    {kScancodeF, InputKeyAction},       {kScancodeL, InputKeyLeader},
    {kScancodeH, InputKeyAuxWest},      {kScancodeB, InputKeyAuxNorth},
};

constexpr std::pair<platform::GamepadButton, StrView> kGamepadButtonNames[] = {
    {platform::GamepadButton::South, "south"},
    {platform::GamepadButton::East, "east"},
    {platform::GamepadButton::West, "west"},
    {platform::GamepadButton::North, "north"},
    {platform::GamepadButton::Back, "back"},
    {platform::GamepadButton::Guide, "guide"},
    {platform::GamepadButton::Start, "start"},
    {platform::GamepadButton::LeftStick, "left_stick"},
    {platform::GamepadButton::RightStick, "right_stick"},
    {platform::GamepadButton::LeftShoulder, "left_shoulder"},
    {platform::GamepadButton::RightShoulder, "right_shoulder"},
    {platform::GamepadButton::DpadUp, "dpad_up"},
    {platform::GamepadButton::DpadDown, "dpad_down"},
    {platform::GamepadButton::DpadLeft, "dpad_left"},
    {platform::GamepadButton::DpadRight, "dpad_right"},
};

constexpr u32 kMaxGamepadButtonId = static_cast<u32>(platform::GamepadButton::DpadRight);

[[nodiscard]] InputChord NormalizeChordSnapshot(Span<const u32> held_keys, Span<const u32> held_gamepad_buttons) {
    InputChord out{};
    out.keys.reserve(held_keys.size());
    for (const u32 key : held_keys) {
        if (key != 0u) out.keys.push_back(key);
    }
    std::ranges::sort(out.keys);
    const auto dup_keys = std::ranges::unique(out.keys);
    out.keys.erase(dup_keys.begin(), dup_keys.end());

    out.gamepad_buttons.reserve(held_gamepad_buttons.size());
    for (const u32 btn : held_gamepad_buttons) {
        out.gamepad_buttons.push_back(btn);
    }
    std::ranges::sort(out.gamepad_buttons);
    const auto dup_btns = std::ranges::unique(out.gamepad_buttons);
    out.gamepad_buttons.erase(dup_btns.begin(), dup_btns.end());
    return out;
}

[[nodiscard]] bool HasReleasedInput(const InputChord& previous, const InputChord& current) noexcept {
    const auto key_released = [&current](u32 key) noexcept {
        return std::ranges::find(current.keys, key) == current.keys.end();
    };
    if (std::ranges::any_of(previous.keys, key_released)) return true;
    const auto btn_released = [&current](u32 btn) noexcept {
        return std::ranges::find(current.gamepad_buttons, btn) == current.gamepad_buttons.end();
    };
    return std::ranges::any_of(previous.gamepad_buttons, btn_released);
}

constexpr std::pair<platform::GamepadButton, InputKeyBits> kDefaultGamepadButtons[] = {
    {platform::GamepadButton::DpadUp, InputKeyUp},
    {platform::GamepadButton::DpadDown, InputKeyDown},
    {platform::GamepadButton::DpadLeft, InputKeyLeft},
    {platform::GamepadButton::DpadRight, InputKeyRight},
    {platform::GamepadButton::South, InputKeyConfirm},
    {platform::GamepadButton::East, InputKeyCancel},
    {platform::GamepadButton::West, InputKeyAuxWest},
    {platform::GamepadButton::North, InputKeyAuxNorth},
    {platform::GamepadButton::LeftStick, InputKeyLeftStick},
    {platform::GamepadButton::RightStick, InputKeyRightStick},
    {platform::GamepadButton::Start, InputKeyMenu},
    {platform::GamepadButton::Back, InputKeySelect},
    {platform::GamepadButton::LeftShoulder, InputKeyPrevious},
    {platform::GamepadButton::RightShoulder, InputKeyNext},
};

} // namespace

void ChordCaptureState::Begin() noexcept {
    m_phase = ChordCapturePhase::WaitingForNeutral;
    m_peak_chord = {};
    m_last_chord = {};
}

void ChordCaptureState::Reset() noexcept {
    m_phase = ChordCapturePhase::Idle;
    m_peak_chord = {};
    m_last_chord = {};
}

ChordCapturePhase ChordCaptureState::Update(Span<const u32> held_keys, Span<const u32> held_gamepad_buttons) {
    if (m_phase == ChordCapturePhase::Idle || m_phase == ChordCapturePhase::Committed ||
        m_phase == ChordCapturePhase::Cancelled) {
        return m_phase;
    }
    InputChord current = NormalizeChordSnapshot(held_keys, held_gamepad_buttons);
    if (m_phase == ChordCapturePhase::WaitingForNeutral) {
        if (current.Empty()) {
            m_phase = ChordCapturePhase::Capturing;
            m_peak_chord = {};
            m_last_chord = {};
        }
        return m_phase;
    }
    if (std::ranges::find(current.keys, kEscapeScancode) != current.keys.end()) {
        m_peak_chord = {};
        m_last_chord = {};
        m_phase = ChordCapturePhase::Cancelled;
        return m_phase;
    }
    if (!m_last_chord.Empty() && HasReleasedInput(m_last_chord, current)) {
        m_phase = ChordCapturePhase::Committed;
        return m_phase;
    }
    if (current.Size() > m_peak_chord.Size()) {
        m_peak_chord = current;
    }
    m_last_chord = std::move(current);
    return m_phase;
}

u32 CancelOpposingDirections(u32 mask) noexcept {
    constexpr u32 kHorizontalMask = InputKeyLeft | InputKeyRight;
    constexpr u32 kVerticalMask = InputKeyUp | InputKeyDown;
    if ((mask & kHorizontalMask) == kHorizontalMask) mask &= ~kHorizontalMask;
    if ((mask & kVerticalMask) == kVerticalMask) mask &= ~kVerticalMask;
    return mask;
}

bool RecoveryHoldTracker::Step(bool start_held, bool back_held, f64 dt_sec) noexcept {
    if (!start_held || !back_held) {
        m_accum_sec = 0.0;
        m_triggered = false;
        return false;
    }
    if (dt_sec > 0.0) m_accum_sec += dt_sec;
    if (!m_triggered && m_accum_sec >= kTriggerDurationSec) {
        m_triggered = true;
        return true;
    }
    return false;
}

void InputActionMap::ResetDefaults(InputProfile profile) {
    if (profile == InputProfile::Enhanced) {
        m_key_bindings.assign(std::begin(kEnhancedKeyBindings), std::end(kEnhancedKeyBindings));
    } else {
        m_key_bindings.assign(std::begin(kDefaultKeyBindings), std::end(kDefaultKeyBindings));
    }
    m_gamepad_bindings.clear();
    m_gamepad_bindings.reserve(std::size(kDefaultGamepadButtons));
    for (const auto& [button, bit] : kDefaultGamepadButtons) {
        m_gamepad_bindings.emplace_back(static_cast<u32>(button), static_cast<u32>(bit));
    }
}

namespace {

void RebindPrimaryInList(std::vector<std::pair<u32, u32>>& bindings, u32 code, u32 action_bit) {
    std::erase_if(bindings, [&](const auto& pair) noexcept { return pair.first == code || pair.second == action_bit; });
    bindings.emplace_back(code, action_bit);
}

void ClearBindingsInList(std::vector<std::pair<u32, u32>>& bindings, u32 action_bit) {
    std::erase_if(bindings, [&](const auto& pair) noexcept { return pair.second == action_bit; });
}

void AddBindingToList(std::vector<std::pair<u32, u32>>& bindings, u32 code, u32 action_bit) {
    const bool exists = std::ranges::any_of(
        bindings, [&](const auto& pair) noexcept { return pair.first == code && pair.second == action_bit; });
    if (!exists) bindings.emplace_back(code, action_bit);
}

} // namespace

void InputActionMap::RebindPrimaryKey(u32 action_bit, u32 scancode) {
    if (action_bit == 0u || scancode == 0u) return;
    RebindPrimaryInList(m_key_bindings, scancode, action_bit);
}

void InputActionMap::ClearKeyBindings(u32 action_bit) {
    ClearBindingsInList(m_key_bindings, action_bit);
}

void InputActionMap::AddKeyBinding(u32 scancode, u32 action_bit) {
    if (scancode == 0u || action_bit == 0u) return;
    AddBindingToList(m_key_bindings, scancode, action_bit);
}

void InputActionMap::RebindGamepadButton(u32 action_bit, u32 button) {
    if (action_bit == 0u || button > kMaxGamepadButtonId) return;
    RebindPrimaryInList(m_gamepad_bindings, button, action_bit);
}

void InputActionMap::ClearGamepadBindings(u32 action_bit) {
    ClearBindingsInList(m_gamepad_bindings, action_bit);
}

void InputActionMap::AddGamepadBinding(u32 button, u32 action_bit) {
    if (button > kMaxGamepadButtonId || action_bit == 0u) return;
    AddBindingToList(m_gamepad_bindings, button, action_bit);
}

u32 InputActionMap::ActionMaskForKey(u32 scancode) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [sc, bit] : m_key_bindings) {
        if (sc == scancode) mask |= bit;
    }
    return mask;
}

u32 InputActionMap::ActionMaskForGamepadButton(u32 button) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [btn, bit] : m_gamepad_bindings) {
        if (btn == button) mask |= bit;
    }
    return mask;
}

StrView InputActionMap::ActionName(u32 action_bit) noexcept {
    for (const auto& [bit, name] : kActionNames) {
        if (bit == action_bit) return name;
    }
    return {};
}

u32 InputActionMap::ActionBitFromName(StrView name) noexcept {
    for (const auto& [bit, label] : kActionNames) {
        if (label == name) return bit;
    }
    return 0u;
}

Str InputActionMap::ScancodeName(u32 scancode) {
    return platform::ScancodeName(scancode);
}

u32 InputActionMap::ScancodeFromName(StrView name) {
    return platform::ScancodeFromName(name);
}

StrView InputActionMap::GamepadButtonName(u32 button) noexcept {
    for (const auto& [btn, label] : kGamepadButtonNames) {
        if (static_cast<u32>(btn) == button) return label;
    }
    return {};
}

Opt<u32> InputActionMap::GamepadButtonFromName(StrView name) noexcept {
    for (const auto& [btn, label] : kGamepadButtonNames) {
        if (label == name) return static_cast<u32>(btn);
    }
    return std::nullopt;
}

Str InputActionMap::FormatActionKeys(u32 action_bit) const {
    Str out;
    for (const auto& [sc, bit] : m_key_bindings) {
        if (bit != action_bit) continue;
        if (!out.empty()) out += ", ";
        out += ScancodeName(sc);
    }
    return out.empty() ? Str{"Unbound"} : out;
}

std::vector<std::pair<u32, Str>> InputActionMap::SummaryLabels() const {
    std::vector<std::pair<u32, Str>> out;
    out.reserve(std::size(kActionNames));
    for (const auto& [bit, name] : kActionNames) {
        (void)name;
        if (bit == InputKeyEscape || bit == InputKeyReloadGame || bit == InputKeyShare || bit == InputKeyPause ||
            bit == InputKeyFrameStep || bit == InputKeyFastForward || bit == InputKeyScreenshot ||
            bit == InputKeyMods || bit == InputKeyDevOverlay || bit == InputKeyDevConsole) {
            continue;
        }
        out.emplace_back(bit, FormatActionKeys(bit));
    }
    return out;
}

Str InputActionMap::SerializeToml() const {
    core::toml::Table keyboard;
    core::toml::Table gamepad;
    for (const auto& [bit, name] : kActionNames) {
        core::toml::Array keys;
        for (const auto& [sc, b] : m_key_bindings) {
            if (b == bit) keys.emplace_back(core::toml::Value{ScancodeName(sc)});
        }
        keyboard.Set(name, core::toml::Value{std::move(keys)});

        core::toml::Array buttons;
        for (const auto& [btn, b] : m_gamepad_bindings) {
            if (b != bit) continue;
            if (const StrView btn_name = GamepadButtonName(btn); !btn_name.empty()) {
                buttons.emplace_back(core::toml::Value{Str{btn_name}});
            }
        }
        gamepad.Set(name, core::toml::Value{std::move(buttons)});
    }
    core::toml::Table root;
    root.Set("keyboard", core::toml::Value{std::move(keyboard)});
    root.Set("gamepad", core::toml::Value{std::move(gamepad)});
    return core::toml::Serialize(root);
}

bool InputActionMap::LoadToml(StrView content) {
    const auto document = core::toml::ParseText(content);
    if (!document) return false;
    const auto* keyboard = document->GetTable("keyboard");
    const auto* gamepad = document->GetTable("gamepad");
    if (keyboard == nullptr && gamepad == nullptr) return false;
    auto updated = *this;
    bool changed = false;
    if (keyboard != nullptr) {
        for (const auto& [key, value] : keyboard->entries) {
            const u32 bit = ActionBitFromName(key);
            if (!bit) continue;
            const auto* codes = value.AsArray();
            if (codes == nullptr) return false;
            updated.ClearKeyBindings(bit);
            for (const auto& entry : *codes) {
                const auto name = entry.AsString();
                if (!name) return false;
                const auto code = ScancodeFromName(*name);
                if (!code) return false;
                updated.AddKeyBinding(code, bit);
            }
            changed = true;
        }
    }
    if (gamepad != nullptr) {
        for (const auto& [key, value] : gamepad->entries) {
            const u32 bit = ActionBitFromName(key);
            if (!bit) continue;
            const auto* buttons = value.AsArray();
            if (buttons == nullptr) return false;
            updated.ClearGamepadBindings(bit);
            for (const auto& entry : *buttons) {
                const auto name = entry.AsString();
                if (!name) return false;
                const auto button = GamepadButtonFromName(*name);
                if (!button) return false;
                updated.AddGamepadBinding(*button, bit);
            }
            changed = true;
        }
    }
    if (changed) *this = std::move(updated);
    return changed;
}

} // namespace client
