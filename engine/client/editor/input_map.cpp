#include <engine/client/editor/platform.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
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
    {InputKeyLeftTrigger, "left_trigger"},
    {InputKeyRightTrigger, "right_trigger"},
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
    {InputKeyDash, "dash"},
    {InputKeyPartyMenu, "party_menu"},
    {InputKeyPause, "pause"},
    {InputKeyFrameStep, "frame_step"},
    {InputKeyFastForward, "fast_forward"},
    {InputKeyScreenshot, "screenshot"},
    {InputKeyMods, "mods"},
    {InputKeyDevOverlay, "dev_overlay"},
    {InputKeyDevConsole, "dev_console"},
};

// USB keyboard page. Headless builds use the same physical codes as SDL.
enum Key : u8 {
    A = 4,
    C = 6,
    D = 7,
    E = 8,
    F = 9,
    G = 10,
    I = 12,
    L = 15,
    M = 16,
    P = 19,
    Q = 20,
    R = 21,
    S = 22,
    T = 23,
    V = 25,
    W = 26,
    X = 27,
    Z = 29,
    Digit1 = 30,
    Digit2 = 31,
    Digit3 = 32,
    Digit4 = 33,
    Digit9 = 38,
    Return = 40,
    Escape = 41,
    Backspace = 42,
    Tab = 43,
    Space = 44,
    BracketLeft = 47,
    BracketRight = 48,
    Backslash = 49,
    Grave = 53,
    Period = 55,
    F1 = 58,
    F2 = 59,
    F3 = 60,
    F4 = 61,
    F5 = 62,
    F6 = 63,
    F7 = 64,
    F8 = 65,
    F9 = 66,
    F10 = 67,
    F11 = 68,
    F12 = 69,
    Pause = 72,
    PageUp = 75,
    End = 77,
    PageDown = 78,
    Right = 79,
    Left = 80,
    Down = 81,
    Up = 82,
    KeypadEnter = 88,
    LeftShift = 225,
    RightShift = 229,
};

// Names shared by the controls screen, binding files and the offscreen key command.
constexpr std::pair<u32, StrView> kKeyCaps[] = {
    {Return, "Enter"},  {KeypadEnter, "NumpadEnter"}, {LeftShift, "LShift"}, {RightShift, "RShift"},
    {PageUp, "PageUp"}, {PageDown, "PageDown"},       {Grave, "Grave"},
};

using platform::kKeyAlt;
using platform::kKeyCtrl;
using platform::kKeyShift;

constexpr std::pair<u32, u32> kCommonKeys[] = {
    {Up, InputKeyUp},
    {Down, InputKeyDown},
    {Left, InputKeyLeft},
    {Right, InputKeyRight},
    {Return, InputKeyConfirm},
    {Space, InputKeyConfirm},
    {Z, InputKeyConfirm},
    {Backspace, InputKeyCancel},
    {X, InputKeyCancel},
    {LeftShift, InputKeyDash},
    {RightShift, InputKeyDash},
    {I, InputKeyPartyMenu},
    {C, InputKeyPartyMenu},
    {F, InputKeyAction},
    {V, InputKeyAction},
    {Q, InputKeyPrevious},
    {PageUp, InputKeyPrevious},
    {PageDown, InputKeyNext},
    {L, InputKeyLeader},
    {Digit1, InputKeyLeftTrigger},
    {BracketLeft, InputKeyLeftTrigger},
    {Digit2, InputKeyRightTrigger},
    {BracketRight, InputKeyRightTrigger},
    {Digit3, InputKeyLeftStick},
    {Digit4, InputKeyRightStick},
    {End, InputKeyRightStick},
    {T, InputKeyMenu},
    {KeypadEnter, InputKeyMenu},
    {M, InputKeySelect},
    {Backslash, InputKeySelect},
    {F4, InputKeyRewind},
    {F5, InputKeySave},
    {F9, InputKeyLoad},
    {Pause, InputKeyPause},
    {Period, InputKeyFrameStep},
    {F10, InputKeyMods},
    {kKeyCtrl | F9, InputKeyMods},
    {F12, InputKeyScreenshot},
    {kKeyCtrl | F6, InputKeyReload},
    {kKeyCtrl | F7, InputKeyReloadGame},
    {kKeyCtrl | F11, InputKeyDevOverlay},
    {Grave, InputKeyDevConsole},
    {kKeyCtrl | kKeyShift | C, InputKeyDevConsole},
};

constexpr std::pair<u32, u32> kModernKeys[] = {
    {W, InputKeyUp}, {S, InputKeyDown}, {A, InputKeyLeft}, {D, InputKeyRight}, {E, InputKeyNext}, {P, InputKeyPause},
};
constexpr std::pair<u32, u32> kClassicKeys[] = {
    {A, InputKeyPartyMenu},
    {S, InputKeyAction},
    {W, InputKeyNext},
    {P, InputKeyMenu},
};

constexpr std::pair<u32, Shortcut> kShortcuts[] = {
    {Escape, Shortcut::Back},
    {G, Shortcut::Radial},
    {F1, Shortcut::Controls},
    {F2, Shortcut::PreviousSlot},
    {F3, Shortcut::NextSlot},
    {F6, Shortcut::Guide},
    {F8, Shortcut::Metrics},
    {F11, Shortcut::Fullscreen},
    {kKeyAlt | Return, Shortcut::Fullscreen},
    {kKeyCtrl | Q, Shortcut::Quit},
    {kKeyAlt | F4, Shortcut::Quit},
    {kKeyCtrl | F10, Shortcut::Profiler},
    {kKeyCtrl | F12, Shortcut::Editor},
    {Tab, Shortcut::ToggleTurbo},
    {kKeyShift | Tab, Shortcut::CycleTurbo},
    {kKeyCtrl | R, Shortcut::Reset},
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

Shortcut ShortcutForKey(u32 chord) noexcept {
    if (chord >= (kKeyAlt | Digit1) && chord <= (kKeyAlt | Digit9)) {
        return static_cast<Shortcut>(static_cast<u32>(Shortcut::Station1) + chord - (kKeyAlt | Digit1));
    }
    for (const auto& [key, command] : kShortcuts) {
        if (chord == key) return command;
    }
    return Shortcut::None;
}

sim::InputGlyphFamily InputActionMap::GlyphFamily(Opt<platform::GamepadLabel> label) const noexcept {
    using Family = sim::InputGlyphFamily;
    if (!label) return m_profile == InputProfile::Classic ? Family::ClassicKeyboard : Family::Keyboard;
    switch (*label) {
    case platform::GamepadLabel::A:
        return m_swap_confirm_cancel ? Family::XboxEast : Family::Xbox;
    case platform::GamepadLabel::B:
        return m_swap_confirm_cancel ? Family::NintendoEast : Family::Nintendo;
    case platform::GamepadLabel::Cross:
        return m_swap_confirm_cancel ? Family::DualSymbolsEast : Family::DualSymbols;
    default:
        return m_swap_confirm_cancel ? Family::GamepadEast : Family::Gamepad;
    }
}

void InputActionMap::ResetDefaults(InputProfile profile) {
    m_profile = profile;
    using Keys = Span<const std::pair<u32, u32>>;
    const Keys layout = profile == InputProfile::Classic ? Keys{kClassicKeys} : Keys{kModernKeys};
    m_key_bindings.assign(std::begin(kCommonKeys), std::end(kCommonKeys));
    m_key_bindings.insert(m_key_bindings.end(), layout.begin(), layout.end());
    m_gamepad_bindings.clear();
    m_gamepad_bindings.reserve(std::size(kDefaultGamepadButtons));
    for (const auto& [button, bit] : kDefaultGamepadButtons) {
        m_gamepad_bindings.emplace_back(static_cast<u32>(button), static_cast<u32>(bit));
    }
}

u32 InputActionMap::ActionMaskForKey(u32 scancode) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [sc, bit] : m_key_bindings) {
        if (sc == scancode) mask |= bit;
    }
    return mask;
}

u32 InputActionMap::ActionMaskForGamepadButton(u32 button) const noexcept {
    for (const auto& [btn, bit] : m_gamepad_bindings) {
        if (btn != button) continue;
        if (m_swap_confirm_cancel && bit == InputKeyConfirm) return InputKeyCancel;
        if (m_swap_confirm_cancel && bit == InputKeyCancel) return InputKeyConfirm;
        return bit;
    }
    return InputKeyNone;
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
    Str name;
    if (scancode & kKeyCtrl) name += "Ctrl+";
    if (scancode & kKeyAlt) name += "Alt+";
    if (scancode & kKeyShift) name += "Shift+";
    const auto code = scancode & ~platform::kKeyModifiers;
    for (const auto& [key, cap] : kKeyCaps) {
        if (key == code) {
            name.append(cap);
            return name;
        }
    }
    return name + platform::ScancodeName(code);
}

u32 InputActionMap::ScancodeFromName(StrView name) {
    u32 mods = 0u;
    constexpr std::pair<StrView, u32> kModifiers[] = {{"Ctrl+", kKeyCtrl}, {"Alt+", kKeyAlt}, {"Shift+", kKeyShift}};
    for (const auto& [label, bit] : kModifiers) {
        if (name.starts_with(label)) {
            mods |= bit;
            name.remove_prefix(label.size());
        }
    }
    for (const auto& [key, cap] : kKeyCaps) {
        if (core::EqualsIgnoreCaseAscii(cap, name)) return key | mods;
    }
    const auto code = platform::ScancodeFromName(name);
    return code && !(code & platform::kKeyModifiers) ? code | mods : 0u;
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
        if (bit == InputKeyReloadGame || bit == InputKeyPause || bit == InputKeyFrameStep ||
            bit == InputKeyFastForward || bit == InputKeyScreenshot || bit == InputKeyMods ||
            bit == InputKeyDevOverlay || bit == InputKeyDevConsole) {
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

namespace {

enum class Device : u8 { Keyboard, Gamepad };

[[nodiscard]] Opt<u32> ParseControl(Device device, StrView name) {
    if (device == Device::Gamepad) return InputActionMap::GamepadButtonFromName(name);
    const auto code = InputActionMap::ScancodeFromName(name);
    if (!code || ShortcutForKey(code) != Shortcut::None) return std::nullopt;
    return code;
}

using Binding = std::pair<u32, u32>;

struct BindingChanges {
    u32 actions = 0;
    std::vector<Binding> assignments;

    bool Assigned(u32 code) const noexcept {
        return std::ranges::any_of(assignments, [code](const auto& entry) { return entry.first == code; });
    }

    void Apply(std::vector<Binding>& bindings) const {
        std::erase_if(bindings, [this](const Binding& old) { return (old.second & actions) || Assigned(old.first); });
        bindings.insert(bindings.end(), assignments.begin(), assignments.end());
    }
};

core::Expected<BindingChanges, Str> ParseBindings(const core::toml::Value* section, Device device) {
    BindingChanges changes;
    if (!section) return changes;
    const auto* table = section->AsTable();
    if (!table) return std::unexpected("Expected a table of bindings");
    for (const auto& [key, value] : table->entries) {
        const u32 bit = InputActionMap::ActionBitFromName(key);
        if (!bit) continue;
        const auto* controls = value.AsArray();
        if (!controls) return std::unexpected("Expected an array for " + key);
        changes.actions |= bit;
        for (const auto& entry : *controls) {
            const auto name = entry.AsString();
            if (!name) return std::unexpected("Expected a button or key name for " + key);
            const auto code = ParseControl(device, *name);
            if (!code) return std::unexpected("Unknown or reserved control " + Str{*name});
            if (changes.Assigned(*code)) return std::unexpected("Duplicate binding for " + Str{*name});
            changes.assignments.emplace_back(*code, bit);
        }
    }
    return changes;
}

} // namespace

bool InputActionMap::BindKey(u32 action_bit, u32 scancode) {
    if (ActionName(action_bit).empty() || !scancode || ShortcutForKey(scancode) != Shortcut::None) return false;
    BindingChanges{action_bit, {{scancode, action_bit}}}.Apply(m_key_bindings);
    return true;
}

core::Expected<void, Str> InputActionMap::ApplyOverrides(StrView content) {
    const auto document = core::toml::ParseText(content);
    if (!document) return std::unexpected(document.error());
    const auto keyboard = ParseBindings(document->find("keyboard"), Device::Keyboard);
    if (!keyboard) return std::unexpected(keyboard.error());
    const auto gamepad = ParseBindings(document->find("gamepad"), Device::Gamepad);
    if (!gamepad) return std::unexpected(gamepad.error());
    if (!(keyboard->actions | gamepad->actions)) return std::unexpected("No recognized bindings");

    keyboard->Apply(m_key_bindings);
    gamepad->Apply(m_gamepad_bindings);
    return {};
}

} // namespace client
