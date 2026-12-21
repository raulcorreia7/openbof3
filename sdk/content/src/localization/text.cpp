#include <content/localization/text.hpp>
#include <foundation/base/scalars.hpp>

#include <stdexcept>
#include <utility>

namespace content::localization {
namespace {

struct Mark {
    u8 code;
    char32_t glyph;
};

constexpr Mark punctuation[]{{0x3a, U'('},      {0x3b, U')'},  {0x3c, U','},      {0x3d, U'-'},
                             {0x3e, U'.'},      {0x5c, U'?'},  {0x5d, U'!'},      {0x8b, U'+'},
                             {0x8d, U'\uff0c'}, {0x8e, U'\''}, {0x8f, U'\uff1a'}, {0xff, U' '}};

bool alphanumeric(char32_t c) {
    return (c >= U'0' && c <= U'9') || (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z');
}

std::optional<char32_t> glyph(std::byte value) {
    auto c = std::to_integer<u8>(value);
    if (alphanumeric(c)) return c;
    for (auto mark : punctuation)
        if (c == mark.code) return mark.glyph;
    return {};
}

std::byte encode_glyph(char32_t c) {
    if (alphanumeric(c)) return static_cast<std::byte>(c);
    for (auto mark : punctuation)
        if (mark.glyph == c) return std::byte{mark.code};
    throw std::runtime_error("unrepresentable text glyph");
}

bool takes_operand(TextCode code) {
    using enum TextCode;
    return code == insert || code == color || code == variable || code == link || code == sound || code == box ||
           (code >= skip12 && code <= box_end);
}

bool control(TextEncoding encoding, TextCode code) {
    if (encoding == TextEncoding::name) return code == TextCode::end || takes_operand(code);
    return code <= TextCode::box_end || code == TextCode::backspace;
}

} // namespace

GameText decode_text(TextEncoding encoding, std::span<const std::byte> bytes) {
    std::vector<TextToken> tokens;
    for (usize i = 0; i < bytes.size(); ++i) {
        auto code = static_cast<TextCode>(bytes[i]);
        if (!control(encoding, code)) {
            if (auto c = glyph(bytes[i]))
                tokens.emplace_back(*c);
            else
                tokens.emplace_back(bytes[i]);
            continue;
        }
        TextControl token{code, {}};
        if (takes_operand(code)) {
            if (++i == bytes.size()) throw std::runtime_error("missing text control operand");
            token.operand = bytes[i];
        }
        tokens.emplace_back(token);
    }
    return {encoding, std::move(tokens)};
}

std::vector<std::byte> encode_text(const GameText& text) {
    std::vector<std::byte> bytes;
    for (const auto& token : text.tokens) {
        if (const auto* c = std::get_if<char32_t>(&token)) {
            bytes.push_back(encode_glyph(*c));
        } else if (const auto* raw = std::get_if<std::byte>(&token)) {
            if (control(text.encoding, static_cast<TextCode>(*raw)) || glyph(*raw))
                throw std::runtime_error("raw byte would change text token type");
            bytes.push_back(*raw);
        } else {
            const auto& op = std::get<TextControl>(token);
            if (!control(text.encoding, op.code) || takes_operand(op.code) != op.operand.has_value())
                throw std::runtime_error("invalid text control or operand");
            bytes.push_back(static_cast<std::byte>(op.code));
            if (op.operand) bytes.push_back(*op.operand);
        }
    }
    return bytes;
}

} // namespace content::localization
