#include "ui_markdown_internal.hpp"

namespace client::detail {

namespace {

[[nodiscard]] char AsciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool StartsWithIcase(StrView s, StrView prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    for (usize i = 0u; i < prefix.size(); ++i) {
        if (AsciiLower(s[i]) != AsciiLower(prefix[i])) return false;
    }
    return true;
}

constexpr u32 kMaxUnicodeCodepoint = 0x10FFFFu;
constexpr u32 kSurrogateStart = 0xD800u;
constexpr u32 kSurrogateEnd = 0xDFFFu;
constexpr u32 kReplacementCodepoint = 0xFFFDu;
constexpr u32 kMaxOneByteCp = 0x7Fu;
constexpr u32 kMaxTwoByteCp = 0x7FFu;
constexpr u32 kMaxThreeByteCp = 0xFFFFu;
constexpr u32 kUtf8TwoByteTag = 0xC0u;
constexpr u32 kUtf8TwoByteMask = 0x1Fu;
constexpr u32 kUtf8ThreeByteTag = 0xE0u;
constexpr u32 kUtf8ThreeByteMask = 0x0Fu;
constexpr u32 kUtf8FourByteTag = 0xF0u;
constexpr u32 kUtf8FourByteMask = 0x07u;
constexpr u32 kUtf8ContTag = 0x80u;
constexpr u32 kUtf8ContMask = 0x3Fu;
constexpr u32 kUtf8Shift1 = 6u;
constexpr u32 kUtf8Shift2 = 12u;
constexpr u32 kUtf8Shift3 = 18u;
constexpr int kHexAlphaBase = 10;
constexpr usize kMinNumericEntityLen = 4u;

void AppendUtf8Cp(Str& out, u32 cp) {
    if (cp == 0u || cp > kMaxUnicodeCodepoint || (cp >= kSurrogateStart && cp <= kSurrogateEnd)) {
        cp = kReplacementCodepoint;
    }
    if (cp <= kMaxOneByteCp) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= kMaxTwoByteCp) {
        out.push_back(static_cast<char>(kUtf8TwoByteTag | ((cp >> kUtf8Shift1) & kUtf8TwoByteMask)));
        out.push_back(static_cast<char>(kUtf8ContTag | (cp & kUtf8ContMask)));
    } else if (cp <= kMaxThreeByteCp) {
        out.push_back(static_cast<char>(kUtf8ThreeByteTag | ((cp >> kUtf8Shift2) & kUtf8ThreeByteMask)));
        out.push_back(static_cast<char>(kUtf8ContTag | ((cp >> kUtf8Shift1) & kUtf8ContMask)));
        out.push_back(static_cast<char>(kUtf8ContTag | (cp & kUtf8ContMask)));
    } else {
        out.push_back(static_cast<char>(kUtf8FourByteTag | ((cp >> kUtf8Shift3) & kUtf8FourByteMask)));
        out.push_back(static_cast<char>(kUtf8ContTag | ((cp >> kUtf8Shift2) & kUtf8ContMask)));
        out.push_back(static_cast<char>(kUtf8ContTag | ((cp >> kUtf8Shift1) & kUtf8ContMask)));
        out.push_back(static_cast<char>(kUtf8ContTag | (cp & kUtf8ContMask)));
    }
}

[[nodiscard]] int HexDigit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + kHexAlphaBase;
    if (c >= 'A' && c <= 'F') return c - 'A' + kHexAlphaBase;
    return -1;
}

[[nodiscard]] bool DecodeNumericEntity(StrView ent, Str& out) {
    const bool hex = ent.size() > 3u && (ent[2] == 'x' || ent[2] == 'X');
    const usize start = hex ? 3u : 2u;
    const u32 base = hex ? 16u : 10u;
    u32 cp = 0u;
    bool any = false;
    usize i = start;
    for (; i < ent.size() && ent[i] != ';'; ++i) {
        int d = -1;
        if (hex) {
            d = HexDigit(ent[i]);
        } else if (ent[i] >= '0' && ent[i] <= '9') {
            d = ent[i] - '0';
        }
        if (d < 0) return false;
        any = true;
        if (cp <= kMaxUnicodeCodepoint / base) cp = (cp * base) + static_cast<u32>(d);
    }
    if (!any || i + 1u != ent.size() || ent[i] != ';') return false;
    AppendUtf8Cp(out, cp);
    return true;
}

} // namespace

Str SanitizeMarkdownUrl(StrView raw) {
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t')) raw.remove_prefix(1u);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t')) raw.remove_suffix(1u);
    if (StartsWithIcase(raw, "javascript:") || StartsWithIcase(raw, "vbscript:") || StartsWithIcase(raw, "data:")) {
        return {};
    }
    return Str{raw};
}

Str DecodeMarkdownEntity(StrView ent) {
    if (ent == "&amp;") return "&";
    if (ent == "&lt;") return "<";
    if (ent == "&gt;") return ">";
    if (ent == "&quot;") return "\"";
    if (ent == "&apos;") return "'";
    if (ent == "&nbsp;") return " ";
    if (ent.size() >= kMinNumericEntityLen && ent[0] == '&' && ent[1] == '#') {
        Str out;
        if (DecodeNumericEntity(ent, out)) return out;
    }
    return Str{ent};
}

Str ExtractMdAttr(const MD_ATTRIBUTE& attr) {
    if (attr.text == nullptr || attr.size == 0u) return {};
    return Str{attr.text, static_cast<usize>(attr.size)};
}

} // namespace client::detail
