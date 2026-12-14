#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace content::localization {

enum class TextEncoding { message, name };

enum class TextCode : std::uint8_t {
	end, newline, page, jump, insert, color, no_color, variable, link, nop09,
	sound, gap, box, nop0d, nop0e, style0f, style10, wait, skip12, skip13,
	choice, number, box_end, backspace = 0x90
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
