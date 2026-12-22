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

void AppendUtf8Cp(Str& out, u32 cp) {
    if (cp == 0u || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) cp = 0xFFFDu;
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((cp >> 6u) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((cp >> 12u) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | ((cp >> 18u) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

[[nodiscard]] int HexDigit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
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
        if (cp <= 0x10FFFFu / base) cp = (cp * base) + static_cast<u32>(d);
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
    if (ent.size() >= 4u && ent[0] == '&' && ent[1] == '#') {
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
