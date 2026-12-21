#include "internal.hpp"

namespace engine::client::detail {

namespace {

// The host places a label's baseline 0.85 em below its top, so the visual center sits near 0.57 em.
constexpr f32 kTextCenterOffset = 0.57f;
constexpr f32 kWidthScale = 1.04f;

struct CodepointStep {
    u32 codepoint = 0xFFFDu;
    usize length = 1u;
};

u32 byte_at(StrView text, usize offset) noexcept {
    return static_cast<u32>(static_cast<u8>(text[offset]));
}

CodepointStep decode_codepoint(StrView text, usize offset) noexcept {
    const u32 lead = byte_at(text, offset);
    if (lead < 0x80u) return {lead, 1u};

    usize length;
    u32 codepoint;
    if ((lead & 0xE0u) == 0xC0u) {
        length = 2u;
        codepoint = lead & 0x1Fu;
    } else if ((lead & 0xF0u) == 0xE0u) {
        length = 3u;
        codepoint = lead & 0x0Fu;
    } else if ((lead & 0xF8u) == 0xF0u) {
        length = 4u;
        codepoint = lead & 0x07u;
    } else {
        return {0xFFFDu, 1u};
    }

    if (offset + length > text.size()) return {0xFFFDu, 1u};
    for (usize i = 1u; i < length; ++i) {
        const u32 continuation = byte_at(text, offset + i);
        if ((continuation & 0xC0u) != 0x80u) return {0xFFFDu, 1u};
        codepoint = (codepoint << 6u) | (continuation & 0x3Fu);
    }
    return {codepoint, length};
}

f32 advance_em(u32 codepoint) noexcept {
    if (codepoint >= 0x1F000u) return 1.10f;
    if (codepoint >= 0x2E80u) return 1.00f;
    if (codepoint < 0x80u) {
        if (codepoint < 0x20u || codepoint == 0x7Fu) return 0.32f;
        const char ch = static_cast<char>(codepoint);
        if (ch == ' ' || ch == 'i' || ch == 'l' || ch == 'I' || ch == '.' || ch == ',' || ch == ':' || ch == ';' ||
            ch == '\'' || ch == '!' || ch == '|' || ch == '`')
            return 0.32f;
        if (ch == 'M' || ch == 'W' || ch == 'm' || ch == 'w' || ch == '@' || ch == '#' || ch == '%' || ch == '&')
            return 0.95f;
        if (ch >= 'A' && ch <= 'Z') return 0.72f;
        if (ch >= '0' && ch <= '9') return 0.62f;
        if (ch == '(' || ch == ')' || ch == '[' || ch == ']' || ch == '{' || ch == '}' || ch == '<' || ch == '>' ||
            ch == '/' || ch == '\\' || ch == '+' || ch == '-' || ch == '=' || ch == '_' || ch == '?')
            return 0.45f;
        return 0.58f;
    }
    if ((codepoint >= 0x0300u && codepoint <= 0x036Fu) || (codepoint >= 0x200Bu && codepoint <= 0x200Fu)) {
        return 0.0f;
    }
    return 0.62f;
}

void append_sanitized(Str& out, StrView text, usize offset, const CodepointStep& step) {
    if (step.codepoint < 0x20u || step.codepoint == 0x7Fu || (step.codepoint == 0xFFFDu && step.length == 1u)) {
        out.push_back(' ');
        return;
    }
    out.append(text.data() + offset, step.length);
}

} // namespace

f32 measure_text(StrView text, f32 font_px) noexcept {
    if (text.empty() || font_px <= 0.0f) return 0.0f;
    f32 em = 0.0f;
    for (usize i = 0; i < text.size();) {
        const CodepointStep step = decode_codepoint(text, i);
        em += advance_em(step.codepoint);
        i += step.length;
    }
    return em * font_px * kWidthScale;
}

Str fit_text(StrView text, f32 max_px, f32 font_px) {
    if (text.empty() || max_px <= 0.0f || font_px <= 0.0f) return {};

    const bool fits = measure_text(text, font_px) <= max_px;
    constexpr StrView ellipsis = "...";
    const f32 ellipsis_px = fits ? 0.0f : measure_text(ellipsis, font_px);
    if (!fits && max_px < ellipsis_px) return {};

    Str out;
    out.reserve(text.size() + (fits ? 0u : ellipsis.size()));
    f32 used = 0.0f;
    for (usize i = 0; i < text.size();) {
        const CodepointStep step = decode_codepoint(text, i);
        const f32 advance = advance_em(step.codepoint) * font_px * kWidthScale;
        if (!fits && used + advance + ellipsis_px > max_px) break;
        append_sanitized(out, text, i, step);
        used += advance;
        i += step.length;
    }
    if (!fits) out += ellipsis;
    return out;
}

f32 centered_text_y(f32 center_y, f32 font_px) noexcept {
    return center_y - font_px * kTextCenterOffset;
}

} // namespace engine::client::detail
