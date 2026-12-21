#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace content::localization {

using namespace foundation::scalars;

enum class TextEncoding : u8 { message, name };

enum class TextCode : u8 {
    end = 0,
    newline = 1,
    page = 2,
    jump = 3,
    insert = 4,
    color = 5,
    no_color = 6,
    variable = 7,
    link = 8,
    nop09 = 9,
    sound = 10,
    gap = 11,
    box = 12,
    nop0d = 13,
    nop0e = 14,
    style0f = 15,
    style10 = 16,
    wait = 17,
    skip12 = 18,
    skip13 = 19,
    choice = 20,
    number = 21,
    box_end = 22,
    backspace = 0x90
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
GameText decode_text(TextEncoding encoding, std::span<const std::byte> bytes);
std::vector<std::byte> encode_text(const GameText& text);

} // namespace content::localization
