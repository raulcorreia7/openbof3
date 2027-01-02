#pragma once

// Reusable controller and keyboard button glyph vocabulary shared by engine UI,
// game presenters, and editor hosts. Pure header-only data with zero OS or SDL3 deps.

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace sim {

enum class InputGlyphFamily : core::u8 {
    Keyboard = 0,
    DualSymbols,
    Xbox,
    Nintendo,
    ClassicKeyboard,
    Gamepad,
    DualSymbolsEast,
    XboxEast,
    NintendoEast,
    GamepadEast,
};

enum class InputActionGlyph : core::u8 {
    Confirm = 0,
    Cancel,
    Menu,
    Auxiliary,
    ShoulderL,
    ShoulderR,
    TriggerL,
    TriggerR,
    ShoulderPair,
    DPad,
    Start,
    Select,
    Count,
};

enum class GlyphBadgeShape : core::u8 {
    Circle = 0,
    Pill,
    Keycap,
};

struct ButtonGlyphSpec {
    core::StrView text{};
    core::StrView accessible_name{};
    GlyphBadgeShape shape = GlyphBadgeShape::Pill;
    core::Vec4 bg_rgba{0.16f, 0.20f, 0.28f, 0.96f};
    core::Vec4 border_rgba{0.78f, 0.84f, 0.94f, 0.96f};
    core::Vec4 fg_rgba{0.98f, 0.99f, 1.0f, 1.0f};
};

namespace internal {

inline constexpr core::Vec4 kGlyphWhite{0.98f, 0.99f, 1.0f, 1.0f};
inline constexpr core::Vec4 kGlyphDark{0.08f, 0.10f, 0.14f, 1.0f};
inline constexpr core::Vec4 kGlyphNeutralBg{0.16f, 0.19f, 0.26f, 0.96f};
inline constexpr core::Vec4 kGlyphNeutralBorder{0.72f, 0.78f, 0.88f, 0.96f};
inline constexpr core::Vec4 kGlyphKeycapBg{0.19f, 0.22f, 0.29f, 0.98f};
inline constexpr core::Vec4 kGlyphKeycapBorder{0.82f, 0.86f, 0.92f, 0.96f};

inline constexpr core::Vec4 kGlyphBlueBg{0.16f, 0.36f, 0.78f, 0.98f};
inline constexpr core::Vec4 kGlyphBlueBorder{0.58f, 0.80f, 1.0f, 1.0f};
inline constexpr core::Vec4 kGlyphRedBg{0.76f, 0.20f, 0.24f, 0.98f};
inline constexpr core::Vec4 kGlyphRedBorder{1.0f, 0.62f, 0.62f, 1.0f};
inline constexpr core::Vec4 kGlyphGreenBg{0.16f, 0.56f, 0.32f, 0.98f};
inline constexpr core::Vec4 kGlyphGreenBorder{0.58f, 0.94f, 0.70f, 1.0f};
inline constexpr core::Vec4 kGlyphPinkBg{0.70f, 0.24f, 0.52f, 0.98f};
inline constexpr core::Vec4 kGlyphPinkBorder{1.0f, 0.66f, 0.86f, 1.0f};
inline constexpr core::Vec4 kGlyphYellowBg{0.76f, 0.58f, 0.12f, 0.98f};
inline constexpr core::Vec4 kGlyphYellowBorder{1.0f, 0.90f, 0.52f, 1.0f};

[[nodiscard]] constexpr char AsciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] constexpr bool EqualsIgnoreCase(core::StrView a, core::StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (core::usize i = 0u; i < a.size(); ++i) {
        if (AsciiLower(a[i]) != AsciiLower(b[i])) return false;
    }
    return true;
}

inline constexpr core::usize kGlyphActionCount = static_cast<core::usize>(InputActionGlyph::Count);

inline constexpr std::array<ButtonGlyphSpec, kGlyphActionCount> kKeyboardGlyphs{{
    {"Enter", "Confirm", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"Backspace", "Cancel", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"I", "Menu", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"F", "Auxiliary", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"Q", "Left Shoulder", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"E", "Right Shoulder", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"1", "Left Trigger", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"2", "Right Trigger", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"Q/E", "Page", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"WASD", "Move", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"T", "Start", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
    {"M", "Select", GlyphBadgeShape::Keycap, kGlyphKeycapBg, kGlyphKeycapBorder, kGlyphWhite},
}};

inline constexpr std::array<ButtonGlyphSpec, kGlyphActionCount> kDualSymbolGlyphs{{
    {"X", "Cross", GlyphBadgeShape::Circle, kGlyphBlueBg, kGlyphBlueBorder, kGlyphWhite},
    {"O", "Circle", GlyphBadgeShape::Circle, kGlyphRedBg, kGlyphRedBorder, kGlyphWhite},
    {"T", "Triangle", GlyphBadgeShape::Circle, kGlyphGreenBg, kGlyphGreenBorder, kGlyphWhite},
    {"S", "Square", GlyphBadgeShape::Circle, kGlyphPinkBg, kGlyphPinkBorder, kGlyphWhite},
    {"L1", "L1", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"R1", "R1", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"L2", "L2", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"R2", "R2", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"L1/R1", "L1/R1", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"D-PAD", "D-Pad", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"START", "Start", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"SELECT", "Select", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
}};

inline constexpr std::array<ButtonGlyphSpec, kGlyphActionCount> kXboxGlyphs{{
    {"A", "A", GlyphBadgeShape::Circle, kGlyphGreenBg, kGlyphGreenBorder, kGlyphWhite},
    {"B", "B", GlyphBadgeShape::Circle, kGlyphRedBg, kGlyphRedBorder, kGlyphWhite},
    {"Y", "Y", GlyphBadgeShape::Circle, kGlyphYellowBg, kGlyphYellowBorder, kGlyphDark},
    {"X", "X", GlyphBadgeShape::Circle, kGlyphBlueBg, kGlyphBlueBorder, kGlyphWhite},
    {"LB", "LB", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"RB", "RB", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"LT", "LT", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"RT", "RT", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"LB/RB", "LB/RB", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"D-PAD", "D-Pad", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"MENU", "Menu", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"VIEW", "View", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
}};

inline constexpr std::array<ButtonGlyphSpec, kGlyphActionCount> kNintendoGlyphs{{
    {"B", "B", GlyphBadgeShape::Circle, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"A", "A", GlyphBadgeShape::Circle, kGlyphRedBg, kGlyphRedBorder, kGlyphWhite},
    {"X", "X", GlyphBadgeShape::Circle, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"Y", "Y", GlyphBadgeShape::Circle, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"L", "L", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"R", "R", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"ZL", "ZL", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"ZR", "ZR", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"L/R", "L/R", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"D-PAD", "D-Pad", GlyphBadgeShape::Pill, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"+", "Plus", GlyphBadgeShape::Circle, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
    {"-", "Minus", GlyphBadgeShape::Circle, kGlyphNeutralBg, kGlyphNeutralBorder, kGlyphWhite},
}};

constexpr auto kClassicKeys = [] {
    auto keys = kKeyboardGlyphs;
    const auto set = [&keys](InputActionGlyph action, core::StrView text) {
        keys[static_cast<core::usize>(action)].text = text;
    };
    set(InputActionGlyph::Confirm, "Z");
    set(InputActionGlyph::Cancel, "X");
    set(InputActionGlyph::Menu, "A");
    set(InputActionGlyph::Auxiliary, "S");
    set(InputActionGlyph::ShoulderR, "W");
    set(InputActionGlyph::ShoulderPair, "Q/W");
    set(InputActionGlyph::DPad, "Arrows");
    set(InputActionGlyph::Start, "P");
    return keys;
}();

} // namespace internal

[[nodiscard]] constexpr ButtonGlyphSpec ResolveButtonGlyph(InputGlyphFamily family, InputActionGlyph action) noexcept {
    using Family = InputGlyphFamily;
    if (family >= Family::DualSymbolsEast) {
        if (action == InputActionGlyph::Confirm)
            action = InputActionGlyph::Cancel;
        else if (action == InputActionGlyph::Cancel)
            action = InputActionGlyph::Confirm;
    }
    const auto idx = static_cast<core::usize>(action);
    const core::usize safe = idx < internal::kGlyphActionCount ? idx : 0u;
    switch (family) {
    case Family::ClassicKeyboard:
        return internal::kClassicKeys[safe];
    case Family::DualSymbols:
    case Family::DualSymbolsEast:
        return internal::kDualSymbolGlyphs[safe];
    case Family::Xbox:
    case Family::XboxEast:
        return internal::kXboxGlyphs[safe];
    case Family::Nintendo:
    case Family::NintendoEast:
        return internal::kNintendoGlyphs[safe];
    case Family::Gamepad:
    case Family::GamepadEast: {
        constexpr std::array<core::StrView, internal::kGlyphActionCount> kPositions{
            "South", "East", "North", "West", "L1", "R1", "L2", "R2", "L/R", "D-Pad", "Start", "Back"};
        return {kPositions[safe], kPositions[safe]};
    }
    case Family::Keyboard:
        return internal::kKeyboardGlyphs[safe];
    }
    return {};
}

[[nodiscard]] constexpr InputGlyphFamily ParseGlyphFamily(core::StrView name) noexcept {
    if (internal::EqualsIgnoreCase(name, "symbols") || internal::EqualsIgnoreCase(name, "dualsymbols") ||
        internal::EqualsIgnoreCase(name, "dualsense") || internal::EqualsIgnoreCase(name, "dualshock") ||
        internal::EqualsIgnoreCase(name, "ps")) {
        return InputGlyphFamily::DualSymbols;
    }
    if (internal::EqualsIgnoreCase(name, "xbox") || internal::EqualsIgnoreCase(name, "xinput") ||
        internal::EqualsIgnoreCase(name, "deck")) {
        return InputGlyphFamily::Xbox;
    }
    if (internal::EqualsIgnoreCase(name, "nintendo") || internal::EqualsIgnoreCase(name, "switch")) {
        return InputGlyphFamily::Nintendo;
    }
    return InputGlyphFamily::Keyboard;
}

[[nodiscard]] constexpr core::Opt<InputActionGlyph> ParsePromptGlyphToken(core::StrView token) noexcept {
    if (internal::EqualsIgnoreCase(token, "[X]") || internal::EqualsIgnoreCase(token, "[Confirm]") ||
        internal::EqualsIgnoreCase(token, "{confirm}")) {
        return InputActionGlyph::Confirm;
    }
    if (internal::EqualsIgnoreCase(token, "[O]") || internal::EqualsIgnoreCase(token, "[Cancel]") ||
        internal::EqualsIgnoreCase(token, "{cancel}")) {
        return InputActionGlyph::Cancel;
    }
    if (internal::EqualsIgnoreCase(token, "[Menu]") || internal::EqualsIgnoreCase(token, "{menu}")) {
        return InputActionGlyph::Menu;
    }
    if (internal::EqualsIgnoreCase(token, "[Aux]") || internal::EqualsIgnoreCase(token, "{aux}")) {
        return InputActionGlyph::Auxiliary;
    }
    if (internal::EqualsIgnoreCase(token, "[L1/R1]") || internal::EqualsIgnoreCase(token, "{shoulder_pair}")) {
        return InputActionGlyph::ShoulderPair;
    }
    if (internal::EqualsIgnoreCase(token, "[L1]") || internal::EqualsIgnoreCase(token, "{l1}")) {
        return InputActionGlyph::ShoulderL;
    }
    if (internal::EqualsIgnoreCase(token, "[R1]") || internal::EqualsIgnoreCase(token, "{r1}")) {
        return InputActionGlyph::ShoulderR;
    }
    if (internal::EqualsIgnoreCase(token, "[L2]") || internal::EqualsIgnoreCase(token, "{l2}")) {
        return InputActionGlyph::TriggerL;
    }
    if (internal::EqualsIgnoreCase(token, "[R2]") || internal::EqualsIgnoreCase(token, "{r2}")) {
        return InputActionGlyph::TriggerR;
    }
    if (internal::EqualsIgnoreCase(token, "[DPad]") || internal::EqualsIgnoreCase(token, "{dpad}")) {
        return InputActionGlyph::DPad;
    }
    if (internal::EqualsIgnoreCase(token, "[Start]") || internal::EqualsIgnoreCase(token, "{start}")) {
        return InputActionGlyph::Start;
    }
    if (internal::EqualsIgnoreCase(token, "[Select]") || internal::EqualsIgnoreCase(token, "{select}")) {
        return InputActionGlyph::Select;
    }
    return std::nullopt;
}

} // namespace sim
