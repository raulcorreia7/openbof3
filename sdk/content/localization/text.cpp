#include <content/localization/text.hpp>
#include <engine/core/scalars.hpp>

#include <stdexcept>
#include <utility>

namespace openbof::l10n {
namespace {

struct Mark {
    u8 code;
    char32_t glyph;
};

constexpr Mark kPunctuation[]{{0x3a, U'('},      {0x3b, U')'},  {0x3c, U','},      {0x3d, U'-'},
                              {0x3e, U'.'},      {0x5c, U'?'},  {0x5d, U'!'},      {0x8b, U'+'},
                              {0x8d, U'\uff0c'}, {0x8e, U'\''}, {0x8f, U'\uff1a'}, {0xff, U' '}};

bool Alphanumeric(char32_t c) {
    return (c >= U'0' && c <= U'9') || (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z');
}

std::optional<char32_t> Glyph(std::byte value) {
    auto c = std::to_integer<u8>(value);
    if (Alphanumeric(c)) return c;
    for (auto mark : kPunctuation)
        if (c == mark.code) return mark.glyph;
    return {};
}

std::byte EncodeGlyph(char32_t c) {
    if (Alphanumeric(c)) return static_cast<std::byte>(c);
    for (auto mark : kPunctuation)
        if (mark.glyph == c) return std::byte{mark.code};
    throw std::runtime_error("unrepresentable text glyph");
}

bool TakesOperand(TextCode code) {
    using enum TextCode;
    return code == Insert || code == Color || code == Variable || code == Link || code == Sound || code == Box ||
           (code >= Skip12 && code <= BoxEnd);
}

bool Control(TextEncoding encoding, TextCode code) {
    if (encoding == TextEncoding::Name) return code == TextCode::End || TakesOperand(code);
    return code <= TextCode::BoxEnd || code == TextCode::Backspace;
}

} // namespace

GameText DecodeText(TextEncoding encoding, std::span<const std::byte> bytes) {
    std::vector<TextToken> tokens;
    for (usize i = 0; i < bytes.size(); ++i) {
        auto code = static_cast<TextCode>(bytes[i]);
        if (!Control(encoding, code)) {
            if (auto c = Glyph(bytes[i]))
                tokens.emplace_back(*c);
            else
                tokens.emplace_back(bytes[i]);
            continue;
        }
        TextControl token{code, {}};
        if (TakesOperand(code)) {
            if (++i == bytes.size()) throw std::runtime_error("missing text control operand");
            token.operand = bytes[i];
        }
        tokens.emplace_back(token);
    }
    return {encoding, std::move(tokens)};
}

std::vector<std::byte> EncodeText(const GameText& text) {
    std::vector<std::byte> bytes;
    for (const auto& token : text.tokens) {
        if (const auto* c = std::get_if<char32_t>(&token)) {
            bytes.push_back(EncodeGlyph(*c));
        } else if (const auto* raw = std::get_if<std::byte>(&token)) {
            if (Control(text.encoding, static_cast<TextCode>(*raw)) || Glyph(*raw))
                throw std::runtime_error("raw byte would change text token type");
            bytes.push_back(*raw);
        } else {
            const auto& op = std::get<TextControl>(token);
            if (!Control(text.encoding, op.code) || TakesOperand(op.code) != op.operand.has_value())
                throw std::runtime_error("invalid text control or operand");
            bytes.push_back(static_cast<std::byte>(op.code));
            if (op.operand) bytes.push_back(*op.operand);
        }
    }
    return bytes;
}

} // namespace openbof::l10n
