#include "mod_menu_view_internal.hpp"

namespace client::detail {

namespace {

// The host places a label's baseline 0.85 em below its top, so the visual center sits near 0.57 em.
constexpr f32 kTextCenterOffset = 0.57f;
constexpr f32 kWidthScale = 1.04f;
constexpr u32 kReplacementCodepoint = 0xFFFDu;
constexpr u32 kAsciiLimit = 0x80u;
constexpr u32 kControlLimit = 0x20u;
constexpr u32 kAsciiDel = 0x7Fu;
constexpr u32 kUtf8TwoByteMask = 0xE0u;
constexpr u32 kUtf8TwoByteTag = 0xC0u;
constexpr u32 kUtf8TwoBytePayload = 0x1Fu;
constexpr u32 kUtf8ThreeByteMask = 0xF0u;
constexpr u32 kUtf8ThreeByteTag = 0xE0u;
constexpr u32 kUtf8ThreeBytePayload = 0x0Fu;
constexpr u32 kUtf8FourByteMask = 0xF8u;
constexpr u32 kUtf8FourByteTag = 0xF0u;
constexpr u32 kUtf8FourBytePayload = 0x07u;
constexpr u32 kUtf8ContMask = 0xC0u;
constexpr u32 kUtf8ContTag = 0x80u;
constexpr u32 kUtf8ContPayload = 0x3Fu;
constexpr u32 kUtf8ContShiftBits = 6u;
constexpr usize kUtf8ThreeByteLen = 3u;
constexpr usize kUtf8FourByteLen = 4u;
constexpr f32 kNarrowEm = 0.32f;
constexpr f32 kWideEm = 0.95f;
constexpr f32 kUpperEm = 0.72f;
constexpr f32 kDigitEm = 0.62f;
constexpr f32 kPunctEm = 0.45f;
constexpr f32 kDefaultAsciiEm = 0.58f;
constexpr f32 kEmojiEm = 1.10f;
constexpr f32 kCjkEm = 1.00f;
constexpr f32 kDefaultUnicodeEm = 0.62f;
constexpr u32 kEmojiRangeStart = 0x1F000u;
constexpr u32 kCjkRangeStart = 0x2E80u;
constexpr u32 kCombiningStart = 0x0300u;
constexpr u32 kCombiningEnd = 0x036Fu;
constexpr u32 kZeroWidthStart = 0x200Bu;
constexpr u32 kZeroWidthEnd = 0x200Fu;

struct CodepointStep {
    u32 codepoint = kReplacementCodepoint;
    usize length = 1u;
};

u32 ByteAt(StrView text, usize offset) noexcept {
    return static_cast<u32>(static_cast<u8>(text[offset]));
}

CodepointStep DecodeCodepoint(StrView text, usize offset) noexcept {
    const u32 lead = ByteAt(text, offset);
    if (lead < kAsciiLimit) return {lead, 1u};

    usize length;
    u32 codepoint;
    if ((lead & kUtf8TwoByteMask) == kUtf8TwoByteTag) {
        length = 2u;
        codepoint = lead & kUtf8TwoBytePayload;
    } else if ((lead & kUtf8ThreeByteMask) == kUtf8ThreeByteTag) {
        length = kUtf8ThreeByteLen;
        codepoint = lead & kUtf8ThreeBytePayload;
    } else if ((lead & kUtf8FourByteMask) == kUtf8FourByteTag) {
        length = kUtf8FourByteLen;
        codepoint = lead & kUtf8FourBytePayload;
    } else {
        return {kReplacementCodepoint, 1u};
    }

    if (offset + length > text.size()) return {kReplacementCodepoint, 1u};
    for (usize i = 1u; i < length; ++i) {
        const u32 continuation = ByteAt(text, offset + i);
        if ((continuation & kUtf8ContMask) != kUtf8ContTag) return {kReplacementCodepoint, 1u};
        codepoint = (codepoint << kUtf8ContShiftBits) | (continuation & kUtf8ContPayload);
    }
    return {codepoint, length};
}

f32 AsciiAdvanceEm(u32 codepoint) noexcept {
    if (codepoint < kControlLimit || codepoint == kAsciiDel) return kNarrowEm;
    const char ch = static_cast<char>(codepoint);
    constexpr StrView kNarrowChars = " ilI.,:;'!|`";
    constexpr StrView kWideChars = "MWmw@#%&";
    constexpr StrView kPunctChars = "()[]{}<>/\\+-=_?";
    if (kNarrowChars.contains(ch)) return kNarrowEm;
    if (kWideChars.contains(ch)) return kWideEm;
    if (ch >= 'A' && ch <= 'Z') return kUpperEm;
    if (ch >= '0' && ch <= '9') return kDigitEm;
    if (kPunctChars.contains(ch)) return kPunctEm;
    return kDefaultAsciiEm;
}

f32 AdvanceEm(u32 codepoint) noexcept {
    if (codepoint >= kEmojiRangeStart) return kEmojiEm;
    if (codepoint >= kCjkRangeStart) return kCjkEm;
    if (codepoint < kAsciiLimit) return AsciiAdvanceEm(codepoint);
    if ((codepoint >= kCombiningStart && codepoint <= kCombiningEnd) ||
        (codepoint >= kZeroWidthStart && codepoint <= kZeroWidthEnd)) {
        return 0.0f;
    }
    return kDefaultUnicodeEm;
}

void AppendSanitized(Str& out, StrView text, usize offset, const CodepointStep& step) {
    if (step.codepoint < kControlLimit || step.codepoint == kAsciiDel ||
        (step.codepoint == kReplacementCodepoint && step.length == 1u)) {
        out.push_back(' ');
        return;
    }
    out.append(text.data() + offset, step.length);
}

} // namespace

f32 MeasureText(StrView text, f32 font_px) noexcept {
    if (text.empty() || font_px <= 0.0f) return 0.0f;
    f32 em = 0.0f;
    for (usize i = 0; i < text.size();) {
        const CodepointStep step = DecodeCodepoint(text, i);
        em += AdvanceEm(step.codepoint);
        i += step.length;
    }
    return em * font_px * kWidthScale;
}

Str FitText(StrView text, f32 max_px, f32 font_px) {
    if (text.empty() || max_px <= 0.0f || font_px <= 0.0f) return {};

    const bool fits = MeasureText(text, font_px) <= max_px;
    constexpr StrView kEllipsis = "...";
    const f32 ellipsis_px = fits ? 0.0f : MeasureText(kEllipsis, font_px);
    if (!fits && max_px < ellipsis_px) return {};

    Str out;
    out.reserve(text.size() + (fits ? 0u : kEllipsis.size()));
    f32 used = 0.0f;
    for (usize i = 0; i < text.size();) {
        const CodepointStep step = DecodeCodepoint(text, i);
        const f32 advance = AdvanceEm(step.codepoint) * font_px * kWidthScale;
        if (!fits && used + advance + ellipsis_px > max_px) break;
        AppendSanitized(out, text, i, step);
        used += advance;
        i += step.length;
    }
    if (!fits) out += kEllipsis;
    return out;
}

f32 CenteredTextY(f32 center_y, f32 font_px) noexcept {
    return center_y - font_px * kTextCenterOffset;
}

} // namespace client::detail
