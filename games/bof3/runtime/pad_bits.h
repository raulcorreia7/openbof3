#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace psx {

enum class PadKind : u8 {
    Other,
    PlayStation,
    Xbox,
    Switch,
};

enum class PadToken : u8 {
    None = 0,
    South,
    East,
    West,
    North,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    LeftShoulder,
    RightShoulder,
    LeftTrigger,
    RightTrigger,
    LeftStick,
    RightStick,
    Start,
    Back,
    Guide,
    LeftStickUp,
    LeftStickDown,
    LeftStickLeft,
    LeftStickRight,
    RightStickUp,
    RightStickDown,
    RightStickLeft,
    RightStickRight,
    Count,
};

inline constexpr usize kPadTokenCount = static_cast<usize>(PadToken::Count);

struct PadDeviceState {
    std::array<bool, kPadTokenCount> buttons{};
    f32 left_x = 0.0f;
    f32 left_y = 0.0f;
    f32 right_x = 0.0f;
    f32 right_y = 0.0f;
    f32 left_trigger = 0.0f;
    f32 right_trigger = 0.0f;
};

} // namespace psx

namespace psx::detail {

inline constexpr u16 kSelect = 1u << 0u;
inline constexpr u16 kL3 = 1u << 1u;
inline constexpr u16 kR3 = 1u << 2u;
inline constexpr u16 kStart = 1u << 3u;
inline constexpr u16 kUp = 1u << 4u;
inline constexpr u16 kRight = 1u << 5u;
inline constexpr u16 kDown = 1u << 6u;
inline constexpr u16 kLeft = 1u << 7u;
inline constexpr u16 kL2 = 1u << 8u;
inline constexpr u16 kR2 = 1u << 9u;
inline constexpr u16 kL1 = 1u << 10u;
inline constexpr u16 kR1 = 1u << 11u;
inline constexpr u16 kTriangle = 1u << 12u;
inline constexpr u16 kCircle = 1u << 13u;
inline constexpr u16 kCross = 1u << 14u;
inline constexpr u16 kSquare = 1u << 15u;

inline constexpr unsigned kByteSwapShift = 8u;

constexpr u16 FromPsyqMask(u16 psyq_mask) noexcept {
    return static_cast<u16>((psyq_mask >> kByteSwapShift) | (psyq_mask << kByteSwapShift));
}

constexpr u16 ToPsyqMask(u16 wire_mask) noexcept {
    return FromPsyqMask(wire_mask);
}

} // namespace psx::detail

namespace psx {

struct DefaultPadBinding {
    u16 bit;
    StrView key;
};

inline constexpr std::array<DefaultPadBinding, 16> kDefaultPadBindings = {{
    {psx::detail::kUp, "Up"},
    {psx::detail::kDown, "Down"},
    {psx::detail::kLeft, "Left"},
    {psx::detail::kRight, "Right"},
    {psx::detail::kCross, "Z"},
    {psx::detail::kCircle, "X"},
    {psx::detail::kSquare, "A"},
    {psx::detail::kTriangle, "S"},
    {psx::detail::kL1, "Q"},
    {psx::detail::kR1, "W"},
    {psx::detail::kL2, "1"},
    {psx::detail::kR2, "2"},
    {psx::detail::kL3, "3"},
    {psx::detail::kR3, "4"},
    {psx::detail::kStart, "Return"},
    {psx::detail::kSelect, "Backspace"},
}};

} // namespace psx
