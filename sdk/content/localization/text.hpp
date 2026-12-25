#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace openbof::l10n {

using core::byte;
using core::u8;

enum class TextEncoding : u8 { Message, Name };

enum class TextCode : u8 {
    End = 0,
    Newline = 1,
    Page = 2,
    Jump = 3,
    Insert = 4,
    Color = 5,
    NoColor = 6,
    Variable = 7,
    Link = 8,
    Nop09 = 9,
    Sound = 10,
    Gap = 11,
    Box = 12,
    Nop0d = 13,
    Nop0e = 14,
    Style0f = 15,
    Style10 = 16,
    Wait = 17,
    Skip12 = 18,
    Skip13 = 19,
    Choice = 20,
    Number = 21,
    BoxEnd = 22,
    Backspace = 0x90
};

struct TextControl {
    TextCode code;
    std::optional<std::byte> operand;
};

using TextToken = std::variant<char32_t, TextControl, std::byte>;

struct GameText {
    const TextEncoding encoding;
    const std::vector<TextToken> tokens;
};

// The caller supplies the complete field, including any terminators and padding.
GameText DecodeText(TextEncoding encoding, std::span<const std::byte> bytes);
std::vector<std::byte> EncodeText(const GameText& text);

} // namespace openbof::l10n
