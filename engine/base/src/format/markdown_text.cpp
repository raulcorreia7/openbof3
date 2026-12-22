#include "markdown_internal.hpp"

extern "C" {
#include <entity.h>
}
#include <algorithm>

namespace core::detail {

namespace {

constexpr bool is_ascii_ws(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

constexpr bool is_ascii_alpha(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

constexpr bool is_ascii_digit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

constexpr bool is_ascii_alnum(char ch) noexcept {
    return is_ascii_alpha(ch) || is_ascii_digit(ch);
}

bool decode_utf8_lead(u8 lead, usize& extra, u32& codepoint) noexcept {
    if (lead >= 0xC2u && lead <= 0xDFu) {
        extra = 1;
        codepoint = static_cast<u32>(lead & 0x1Fu);
        return true;
    }
    if (lead >= 0xE0u && lead <= 0xEFu) {
        extra = 2;
        codepoint = static_cast<u32>(lead & 0x0Fu);
        return true;
    }
    if (lead >= 0xF0u && lead <= 0xF4u) {
        extra = 3;
        codepoint = static_cast<u32>(lead & 0x07u);
        return true;
    }
    return false;
}

bool valid_utf8_codepoint(usize extra, u32 codepoint) noexcept {
    if (extra == 2u) return codepoint >= 0x800u && (codepoint < 0xD800u || codepoint > 0xDFFFu);
    if (extra == 3u) return codepoint >= 0x10000u && codepoint <= 0x10FFFFu;
    return true;
}

void append_utf8(Str& out, u32 codepoint) {
    if (codepoint == 0u || codepoint > 0x10FFFFu || (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) {
        codepoint = 0xFFFDu;
    }
    if (codepoint <= 0x7Fu) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((codepoint >> 6u) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    } else if (codepoint <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((codepoint >> 12u) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | ((codepoint >> 18u) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    }
}

int entity_digit_value(char ch, bool hex) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (!hex) return -1;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool decode_numeric_entity(StrView entity, Str& out) {
    const bool hex = entity[2] == 'x' || entity[2] == 'X';
    const usize first = hex ? 3u : 2u;
    const u32 base = hex ? 16u : 10u;
    u32 codepoint = 0u;
    bool any = false;
    bool overflow = false;
    usize i = first;
    for (; i < entity.size() && entity[i] != ';'; ++i) {
        const int digit = entity_digit_value(entity[i], hex);
        if (digit < 0) {
            overflow = true;
            break;
        }
        any = true;
        if (codepoint > 0x10FFFFu / base) {
            overflow = true;
        } else {
            codepoint = codepoint * base + static_cast<u32>(digit);
            if (codepoint > 0x10FFFFu) overflow = true;
        }
    }
    if (i + 1u != entity.size() || entity[i] != ';' || !any) return false;
    append_utf8(out, overflow ? 0xFFFDu : codepoint);
    return true;
}

StrView trim_ascii_view(StrView value) noexcept {
    while (!value.empty() && is_ascii_ws(value.front())) value.remove_prefix(1u);
    while (!value.empty() && is_ascii_ws(value.back())) value.remove_suffix(1u);
    return value;
}

bool has_ascii_control(StrView value) noexcept {
    return std::ranges::any_of(value, [](char ch) noexcept {
        const auto b = static_cast<unsigned char>(ch);
        return b < 0x20u || b == 0x7Fu;
    });
}

bool equals_ascii_ci(StrView value, StrView lower_literal) noexcept {
    if (value.size() != lower_literal.size()) return false;
    for (usize i = 0; i < value.size(); ++i) {
        char ch = value[i];
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (ch != lower_literal[i]) return false;
    }
    return true;
}

bool is_allowed_url_scheme(StrView scheme) noexcept {
    if (scheme.empty() || !is_ascii_alpha(scheme.front())) return false;
    for (const char ch : scheme) {
        if (!is_ascii_alnum(ch) && ch != '+' && ch != '-' && ch != '.') return false;
    }
    return equals_ascii_ci(scheme, "http") || equals_ascii_ci(scheme, "https") || equals_ascii_ci(scheme, "mailto") ||
           equals_ascii_ci(scheme, "tel");
}

} // namespace

bool valid_markdown_utf8(ByteSpan raw) noexcept {
    if (raw.empty()) return true;
    const auto* data = reinterpret_cast<const u8*>(raw.data());
    const usize size = raw.size();
    usize i = 0;
    while (i < size) {
        const u8 lead = data[i];
        if (lead < 0x80u) {
            ++i;
            continue;
        }
        usize extra = 0;
        u32 codepoint = 0;
        if (!decode_utf8_lead(lead, extra, codepoint) || extra > size - i - 1u) return false;
        for (usize j = 1; j <= extra; ++j) {
            const u8 next = data[i + j];
            if ((next & 0xC0u) != 0x80u) return false;
            codepoint = (codepoint << 6u) | static_cast<u32>(next & 0x3Fu);
        }
        if (!valid_utf8_codepoint(extra, codepoint)) return false;
        i += extra + 1u;
    }
    return true;
}

Str decode_markdown_entity(StrView entity) {
    Str out;
    if (entity.size() >= 4u && entity[0] == '&' && entity[1] == '#') {
        if (decode_numeric_entity(entity, out)) return out;
        out.assign(entity);
        return out;
    }
    if (!entity.empty() && entity[0] == '&' && entity.back() == ';') {
        const ENTITY* found = entity_lookup(entity.data(), entity.size());
        if (found != nullptr) {
            append_utf8(out, found->codepoints[0]);
            if (found->codepoints[1] != 0u) append_utf8(out, found->codepoints[1]);
            return out;
        }
    }
    out.assign(entity);
    return out;
}

Str decode_markdown_attribute(const MD_ATTRIBUTE& attr) {
    Str out;
    if (attr.text == nullptr || attr.size == 0u) return out;
    if (attr.substr_offsets == nullptr || attr.substr_types == nullptr) {
        out.assign(attr.text, static_cast<usize>(attr.size));
        return out;
    }
    for (usize i = 0;; ++i) {
        const MD_OFFSET begin = attr.substr_offsets[i];
        if (begin >= attr.size) break;
        const MD_OFFSET end = attr.substr_offsets[i + 1u];
        if (end < begin || end > attr.size) break;
        const StrView part{attr.text + begin, static_cast<usize>(end - begin)};
        switch (attr.substr_types[i]) {
        case MD_TEXT_ENTITY:
            out.append(decode_markdown_entity(part));
            break;
        case MD_TEXT_NULLCHAR:
            out.append(kMarkdownReplacementView);
            break;
        default:
            out.append(part);
            break;
        }
    }
    return out;
}

bool is_safe_markdown_url(StrView url) noexcept {
    url = trim_ascii_view(url);
    if (url.empty()) return true;
    if (has_ascii_control(url)) return false;
    const usize colon = url.find(':');
    if (colon == StrView::npos) return true;
    const usize delimiter = url.find_first_of("/?#");
    if (delimiter != StrView::npos && delimiter < colon) return true;
    return is_allowed_url_scheme(url.substr(0u, colon));
}

void trim_ascii_in_place(Str& value) {
    usize begin = 0;
    while (begin < value.size() && is_ascii_ws(value[begin])) ++begin;
    usize end = value.size();
    while (end > begin && is_ascii_ws(value[end - 1u])) --end;
    if (begin == 0u && end == value.size()) return;
    if (begin > 0u) value.erase(0u, begin);
    value.resize(end - begin);
}

} // namespace core::detail
