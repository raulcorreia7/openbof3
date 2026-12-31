#pragma once

// Game-agnostic text box layout metrics, printf %-specifier and control-token parity validators,
// and prioritized multi-script FontFaceStack descriptors.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace core::i18n {

enum class TextStyle : i32 {
    Normal = 0,
    Number = 1,
    Small = 2,
    SmallAlt = 3,
    Ascii = 4,
    Glyph = 5,
    Animated = 6,
};

enum class TextFamily : i32 {
    Unknown = -1,
    Dialogue = 0,
    Shared = 1,
    Link = 2,
    Fixed = 3,
};

struct TextBoxBounds {
    i32 left = 0;
    i32 right = 320;
    i32 max_rows = 3;
    i32 cell_width = 8;
    i32 line_height = 12;

    [[nodiscard]] constexpr i32 RowWidth() const noexcept { return right - left; }
    [[nodiscard]] constexpr bool operator==(const TextBoxBounds& other) const noexcept = default;
};

class TextBoxMetrics {
public:
    static constexpr i32 kViewportWidth = 320;
    static constexpr i32 kViewportHeight = 240;
    static constexpr i32 kDialogueRowWidth = 192;
    static constexpr i32 kDialogueMaxRows = 3;
    static constexpr i32 kDialogueLeftMargin = 24;
    static constexpr i32 kDialogueBandTopY = 152;
    static constexpr i32 kPanelMargin = 16;
    static constexpr i32 kSmallMargin = 8;
    static constexpr i32 kNormalCellWidth = 8;
    static constexpr i32 kNormalLineHeight = 12;
    static constexpr i32 kDialogueLineHeight = 14;
    static constexpr i32 kSmallLineHeight = 9;
    static constexpr i32 kAsciiLineHeight = 8;
    static constexpr i32 kNumberCellWidth = 12;
    static constexpr i32 kNumberLineHeight = 12;

    explicit TextBoxMetrics(i32 viewport_width = kViewportWidth) noexcept;

    [[nodiscard]] i32 ViewportWidth() const noexcept { return m_viewport_width; }
    void SetViewportWidth(i32 viewport_width) noexcept;

    void SetActiveBox(i32 left, i32 width, i32 max_rows = kDialogueMaxRows) noexcept;
    void ClearActiveBox() noexcept;
    [[nodiscard]] bool HasActiveBox() const noexcept { return m_has_active_box; }

    [[nodiscard]] TextBoxBounds BoundsFor(i32 y, TextStyle style,
                                          TextFamily family = TextFamily::Unknown) const noexcept;
    [[nodiscard]] i32 RightEdge(i32 y, TextStyle style, TextFamily family = TextFamily::Unknown) const noexcept;

    [[nodiscard]] bool FitsSingleRow(i32 pixel_width, i32 y, TextStyle style,
                                     TextFamily family = TextFamily::Unknown) const noexcept;
    [[nodiscard]] bool FitsBox(i32 pixel_width, i32 y, TextStyle style,
                               TextFamily family = TextFamily::Unknown) const noexcept;

private:
    i32 m_viewport_width = kViewportWidth;
    bool m_has_active_box = false;
    TextBoxBounds m_active_box{};
};

struct PrintfSpecifier {
    Str token{};
    Str flags{};
    Str width{};
    Str precision{};
    Str length{};
    c8 conversion = '\0';

    [[nodiscard]] bool operator==(const PrintfSpecifier& other) const noexcept = default;
};

// Extracts C printf conversion specifiers (e.g. %d, %2d, %3d/%3d, %-8s, %04X),
// skipping {CONTROL} markers, escaped %%, and natural-language percents such as "100% HP".
[[nodiscard]] std::vector<PrintfSpecifier> ExtractPrintfSpecifiers(StrView text);
[[nodiscard]] bool SamePrintfSpecifiers(StrView original, StrView translated);
[[nodiscard]] Str FormatPrintfSpecifiers(StrView text);

// Extracts single-brace {TOKEN} control markers (ignoring ${...} placeholders) and checks parity.
[[nodiscard]] std::vector<StrView> ExtractControlTokens(StrView text);
[[nodiscard]] bool SameControlTokens(StrView original, StrView translated);

// UTF-8 visible cluster counting and pixel-width estimation (skipping {CONTROL} markers).
[[nodiscard]] bool IsCombiningMark(u32 cp) noexcept;
[[nodiscard]] bool IsWideGlyphCodepoint(u32 cp) noexcept;
[[nodiscard]] usize CountTextClusters(StrView utf8_text) noexcept;
[[nodiscard]] i32 EstimatePixelWidth(StrView utf8_text, i32 narrow_px = TextBoxMetrics::kNormalCellWidth,
                                     i32 wide_px = TextBoxMetrics::kNumberCellWidth) noexcept;

enum class FontFaceKind : u8 {
    Outline = 0,
    BitmapHex = 1,
    BuiltinPixel = 2,
};

struct UnicodeRange {
    u32 first = 0u;
    u32 last = 0u;

    [[nodiscard]] constexpr bool Contains(u32 cp) const noexcept { return cp >= first && cp <= last; }
    [[nodiscard]] constexpr bool operator==(const UnicodeRange& other) const noexcept = default;
};

struct FontFaceDescriptor {
    Str id{};
    Str asset_path{};
    FontFaceKind kind = FontFaceKind::Outline;
    u32 priority = 0u;
    bool bold = false;
    bool monospace = false;
    f32 scale = 1.0f;
    Str license_id{};
    std::vector<UnicodeRange> coverage{};

    // Empty coverage indicates a universal fallback face.
    [[nodiscard]] bool Covers(u32 cp) const noexcept;
    [[nodiscard]] bool operator==(const FontFaceDescriptor& other) const noexcept = default;
};

class FontFaceStack {
public:
    void Clear() noexcept { m_faces.clear(); }
    void PushFace(FontFaceDescriptor face);

    [[nodiscard]] const FontFaceDescriptor* ResolveFace(u32 cp, bool prefer_bold = false) const noexcept;
    [[nodiscard]] Span<const FontFaceDescriptor> Faces() const noexcept { return m_faces; }
    [[nodiscard]] bool Empty() const noexcept { return m_faces.empty(); }
    [[nodiscard]] usize Size() const noexcept { return m_faces.size(); }

    [[nodiscard]] bool CoversAll(StrView utf8_text) const noexcept;
    [[nodiscard]] std::vector<u32> MissingCodepoints(StrView utf8_text) const;

private:
    std::vector<FontFaceDescriptor> m_faces{};
};

} // namespace core::i18n
