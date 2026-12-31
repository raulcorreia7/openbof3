#include <engine/core/i18n/text_metrics.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <utility>

namespace core::i18n {

namespace {

[[nodiscard]] TextBoxBounds ClampToViewport(TextBoxBounds bounds, i32 viewport_width) noexcept {
    const i32 safe_viewport = std::max(0, viewport_width);
    bounds.right = std::clamp(bounds.right, 0, safe_viewport);
    bounds.left = std::clamp(bounds.left, 0, bounds.right);
    bounds.max_rows = std::max(1, bounds.max_rows);
    return bounds;
}

[[nodiscard]] TextBoxBounds MakeDialogueBounds(i32 viewport_width) noexcept {
    const i32 left =
        viewport_width >= (TextBoxMetrics::kDialogueLeftMargin * 2) ? TextBoxMetrics::kDialogueLeftMargin : 0;
    const i32 right = std::min(viewport_width, left + TextBoxMetrics::kDialogueRowWidth);
    return ClampToViewport(
        TextBoxBounds{
            .left = left,
            .right = right,
            .max_rows = TextBoxMetrics::kDialogueMaxRows,
            .cell_width = TextBoxMetrics::kNormalCellWidth,
            .line_height = TextBoxMetrics::kDialogueLineHeight,
        },
        viewport_width);
}

[[nodiscard]] TextBoxBounds MakePanelBounds(i32 viewport_width, i32 margin, i32 max_rows, i32 cell_width,
                                            i32 line_height) noexcept {
    const i32 effective_margin = viewport_width > (margin * 2) ? margin : 0;
    return ClampToViewport(
        TextBoxBounds{
            .left = effective_margin,
            .right = viewport_width - effective_margin,
            .max_rows = max_rows,
            .cell_width = cell_width,
            .line_height = line_height,
        },
        viewport_width);
}

[[nodiscard]] bool IsPrintfFlagChar(c8 ch) noexcept {
    // Space is excluded intentionally so natural prose like "50% damage" is never misparsed as "% d".
    return ch == '-' || ch == '+' || ch == '#' || ch == '0';
}

[[nodiscard]] bool IsPrintfConversionChar(c8 ch) noexcept {
    switch (ch) {
    case 'd':
    case 'i':
    case 'u':
    case 'o':
    case 'x':
    case 'X':
    case 'f':
    case 'F':
    case 'e':
    case 'E':
    case 'g':
    case 'G':
    case 'a':
    case 'A':
    case 'c':
    case 's':
    case 'p':
    case 'n':
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool TryParsePrintfSpecifier(StrView text, usize start, PrintfSpecifier& out, usize& end) {
    usize pos = start + 1u;
    if (pos >= text.size()) return false;

    const usize flags_start = pos;
    while (pos < text.size() && IsPrintfFlagChar(text[pos])) ++pos;
    const usize flags_end = pos;

    const usize width_start = pos;
    if (pos < text.size() && text[pos] == '*') {
        ++pos;
    } else {
        while (pos < text.size() && core::IsAsciiDigit(text[pos])) ++pos;
    }
    const usize width_end = pos;

    usize prec_start = pos;
    usize prec_end = pos;
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        prec_start = pos;
        if (pos < text.size() && text[pos] == '*') {
            ++pos;
        } else {
            while (pos < text.size() && core::IsAsciiDigit(text[pos])) ++pos;
        }
        prec_end = pos;
    }

    const usize len_start = pos;
    if (pos < text.size()) {
        const c8 ch = text[pos];
        if ((ch == 'h' || ch == 'l') && pos + 1u < text.size() && text[pos + 1u] == ch) {
            pos += 2u;
        } else if (ch == 'h' || ch == 'l' || ch == 'j' || ch == 'z' || ch == 't' || ch == 'L') {
            ++pos;
        }
    }
    const usize len_end = pos;

    if (pos >= text.size() || !IsPrintfConversionChar(text[pos])) return false;

    const c8 conv = text[pos];
    end = pos + 1u;
    out = PrintfSpecifier{
        .token = Str{text.substr(start, end - start)},
        .flags = Str{text.substr(flags_start, flags_end - flags_start)},
        .width = Str{text.substr(width_start, width_end - width_start)},
        .precision = Str{text.substr(prec_start, prec_end - prec_start)},
        .length = Str{text.substr(len_start, len_end - len_start)},
        .conversion = conv,
    };
    return true;
}

[[nodiscard]] bool SkipControlMarker(StrView text, usize& pos) noexcept {
    if (pos >= text.size() || text[pos] != '{') return false;
    if (pos > 0u && text[pos - 1u] == '$') return false;
    const usize close = text.find('}', pos + 1u);
    if (close == StrView::npos) return false;
    pos = close + 1u;
    return true;
}

} // namespace

TextBoxMetrics::TextBoxMetrics(i32 viewport_width) noexcept : m_viewport_width(std::max(0, viewport_width)) {}

void TextBoxMetrics::SetViewportWidth(i32 viewport_width) noexcept {
    m_viewport_width = std::max(0, viewport_width);
}

void TextBoxMetrics::SetActiveBox(i32 left, i32 width, i32 max_rows) noexcept {
    const i32 safe_left = std::max(0, left);
    const i32 safe_width = std::max(0, width);
    m_active_box = ClampToViewport(
        TextBoxBounds{
            .left = safe_left,
            .right = safe_left + safe_width,
            .max_rows = max_rows,
            .cell_width = kNormalCellWidth,
            .line_height = kDialogueLineHeight,
        },
        m_viewport_width);
    m_has_active_box = true;
}

void TextBoxMetrics::ClearActiveBox() noexcept {
    m_has_active_box = false;
    m_active_box = {};
}

TextBoxBounds TextBoxMetrics::BoundsFor(i32 y, TextStyle style, TextFamily family) const noexcept {
    if (m_has_active_box) return ClampToViewport(m_active_box, m_viewport_width);

    switch (style) {
    case TextStyle::Animated:
        return MakeDialogueBounds(m_viewport_width);
    case TextStyle::Number:
        return MakePanelBounds(m_viewport_width, 0, 1, kNumberCellWidth, kNumberLineHeight);
    case TextStyle::Small:
    case TextStyle::SmallAlt:
    case TextStyle::Glyph:
        return MakePanelBounds(m_viewport_width, kSmallMargin, 6, kNormalCellWidth, kSmallLineHeight);
    case TextStyle::Ascii:
        return MakePanelBounds(m_viewport_width, kSmallMargin, 6, kNormalCellWidth, kAsciiLineHeight);
    case TextStyle::Normal:
        break;
    }

    if (family == TextFamily::Dialogue) return MakeDialogueBounds(m_viewport_width);
    if (family == TextFamily::Unknown && y >= kDialogueBandTopY) return MakeDialogueBounds(m_viewport_width);
    return MakePanelBounds(m_viewport_width, kPanelMargin, 4, kNormalCellWidth, kNormalLineHeight);
}

i32 TextBoxMetrics::RightEdge(i32 y, TextStyle style, TextFamily family) const noexcept {
    return BoundsFor(y, style, family).right;
}

bool TextBoxMetrics::FitsSingleRow(i32 pixel_width, i32 y, TextStyle style, TextFamily family) const noexcept {
    if (pixel_width <= 0) return true;
    return pixel_width <= BoundsFor(y, style, family).RowWidth();
}

bool TextBoxMetrics::FitsBox(i32 pixel_width, i32 y, TextStyle style, TextFamily family) const noexcept {
    if (pixel_width <= 0) return true;
    const TextBoxBounds bounds = BoundsFor(y, style, family);
    const i64 capacity = static_cast<i64>(bounds.RowWidth()) * static_cast<i64>(bounds.max_rows);
    return static_cast<i64>(pixel_width) <= capacity;
}

std::vector<PrintfSpecifier> ExtractPrintfSpecifiers(StrView text) {
    std::vector<PrintfSpecifier> result;
    usize pos = 0u;
    while (pos < text.size()) {
        if (text[pos] == '{') {
            const usize close = text.find('}', pos + 1u);
            if (close == StrView::npos) break;
            pos = close + 1u;
            continue;
        }
        if (text[pos] != '%') {
            ++pos;
            continue;
        }
        if (pos + 1u < text.size() && text[pos + 1u] == '%') {
            pos += 2u;
            continue;
        }
        PrintfSpecifier spec{};
        usize next = pos + 1u;
        if (TryParsePrintfSpecifier(text, pos, spec, next)) {
            result.push_back(std::move(spec));
            pos = next;
        } else {
            ++pos;
        }
    }
    return result;
}

bool SamePrintfSpecifiers(StrView original, StrView translated) {
    return ExtractPrintfSpecifiers(original) == ExtractPrintfSpecifiers(translated);
}

Str FormatPrintfSpecifiers(StrView text) {
    const auto specs = ExtractPrintfSpecifiers(text);
    Str out;
    for (const auto& spec : specs) {
        if (!out.empty()) out.push_back(' ');
        out.append(spec.token);
    }
    return out;
}

std::vector<StrView> ExtractControlTokens(StrView text) {
    std::vector<StrView> tokens;
    usize pos = 0u;
    while (pos < text.size()) {
        if (text[pos] == '$' && pos + 1u < text.size() && text[pos + 1u] == '{') {
            // Skip ${...} engine formatter placeholder including nested plural braces.
            i32 depth = 0;
            usize scan = pos + 1u;
            while (scan < text.size()) {
                if (text[scan] == '{') {
                    ++depth;
                } else if (text[scan] == '}') {
                    --depth;
                    if (depth == 0) {
                        ++scan;
                        break;
                    }
                }
                ++scan;
            }
            pos = scan;
            continue;
        }
        if (text[pos] == '{') {
            const usize close = text.find('}', pos + 1u);
            if (close == StrView::npos) break;
            tokens.push_back(text.substr(pos, close - pos + 1u));
            pos = close + 1u;
            continue;
        }
        ++pos;
    }
    return tokens;
}

bool SameControlTokens(StrView original, StrView translated) {
    return ExtractControlTokens(original) == ExtractControlTokens(translated);
}

bool IsCombiningMark(u32 cp) noexcept {
    return (cp >= 0x0300u && cp <= 0x036Fu) || (cp >= 0x1AB0u && cp <= 0x1AFFu) || (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
           (cp >= 0x20D0u && cp <= 0x20FFu) || (cp >= 0xFE20u && cp <= 0xFE2Fu);
}

bool IsWideGlyphCodepoint(u32 cp) noexcept {
    return (cp >= 0x1100u && cp <= 0x115Fu) || (cp >= 0x2E80u && cp <= 0xA4CFu) || (cp >= 0xAC00u && cp <= 0xD7A3u) ||
           (cp >= 0xF900u && cp <= 0xFAFFu) || (cp >= 0xFE30u && cp <= 0xFE6Fu) || (cp >= 0xFF01u && cp <= 0xFF60u) ||
           (cp >= 0x20000u && cp <= 0x2FFFDu);
}

usize CountTextClusters(StrView utf8_text) noexcept {
    usize count = 0u;
    usize pos = 0u;
    while (pos < utf8_text.size()) {
        if (SkipControlMarker(utf8_text, pos)) continue;
        const u32 cp = core::DecodeUtf8Next(utf8_text, pos);
        if (cp == 0u || IsCombiningMark(cp)) continue;
        ++count;
    }
    return count;
}

i32 EstimatePixelWidth(StrView utf8_text, i32 narrow_px, i32 wide_px) noexcept {
    const i32 safe_narrow = std::max(0, narrow_px);
    const i32 safe_wide = std::max(safe_narrow, wide_px);
    i32 total = 0;
    usize pos = 0u;
    while (pos < utf8_text.size()) {
        if (SkipControlMarker(utf8_text, pos)) continue;
        const u32 cp = core::DecodeUtf8Next(utf8_text, pos);
        if (cp == 0u || IsCombiningMark(cp)) continue;
        total += IsWideGlyphCodepoint(cp) ? safe_wide : safe_narrow;
    }
    return total;
}

bool FontFaceDescriptor::Covers(u32 cp) const noexcept {
    if (coverage.empty()) return true;
    for (const UnicodeRange& r : coverage) {
        if (r.Contains(cp)) return true;
    }
    return false;
}

void FontFaceStack::PushFace(FontFaceDescriptor face) {
    const auto pos = std::ranges::upper_bound(m_faces, face.priority, {}, &FontFaceDescriptor::priority);
    m_faces.insert(pos, std::move(face));
}

const FontFaceDescriptor* FontFaceStack::ResolveFace(u32 cp, bool prefer_bold) const noexcept {
    if (prefer_bold) {
        for (const FontFaceDescriptor& face : m_faces) {
            if (face.bold && face.Covers(cp)) return &face;
        }
    }
    for (const FontFaceDescriptor& face : m_faces) {
        if (!face.bold && face.Covers(cp)) return &face;
    }
    for (const FontFaceDescriptor& face : m_faces) {
        if (face.Covers(cp)) return &face;
    }
    return nullptr;
}

bool FontFaceStack::CoversAll(StrView utf8_text) const noexcept {
    usize pos = 0u;
    while (pos < utf8_text.size()) {
        if (SkipControlMarker(utf8_text, pos)) continue;
        const u32 cp = core::DecodeUtf8Next(utf8_text, pos);
        if (cp == 0u || cp == 0x20u || IsCombiningMark(cp)) continue;
        if (ResolveFace(cp, false) == nullptr) return false;
    }
    return true;
}

std::vector<u32> FontFaceStack::MissingCodepoints(StrView utf8_text) const {
    std::vector<u32> missing;
    usize pos = 0u;
    while (pos < utf8_text.size()) {
        if (SkipControlMarker(utf8_text, pos)) continue;
        const u32 cp = core::DecodeUtf8Next(utf8_text, pos);
        if (cp == 0u || cp == 0x20u || IsCombiningMark(cp)) continue;
        if (ResolveFace(cp, false) == nullptr && std::ranges::find(missing, cp) == missing.end()) {
            missing.push_back(cp);
        }
    }
    return missing;
}

} // namespace core::i18n
