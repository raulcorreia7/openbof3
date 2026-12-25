#pragma once

// MIT md4c-backed CommonMark + GFM Markdown parser, layout cache, and renderer
// targeting both RenderFrameOutput (normalized quads/labels) and ArenaUIDrawList.

#include <engine/client/ui.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

#include <array>
#include <functional>
#include <vector>

namespace client {

using core::Expected;
using core::f32;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec4;

inline constexpr usize kMaxMarkdownBytes = usize{1} * 1024u * 1024u;
inline constexpr usize kMaxMarkdownBlocks = 8192u;
inline constexpr usize kMaxMarkdownNesting = 32u;

enum MarkdownInlineStyle : u8 {
    kMdStyleNone = 0u,
    kMdStyleBold = 1u << 0u,
    kMdStyleItalic = 1u << 1u,
    kMdStyleCode = 1u << 2u,
    kMdStyleStrike = 1u << 3u,
    kMdStyleLink = 1u << 4u,
};

struct MarkdownInlineRun {
    Str text;
    Str link_url;
    u8 style_mask = kMdStyleNone;
};

enum class MarkdownBlockKind : u8 {
    Paragraph = 0,
    Heading,
    CodeBlock,
    BlockQuote,
    ListItem,
    Rule,
    Table,
};

struct MarkdownTableCell {
    std::vector<MarkdownInlineRun> runs;
    bool is_header = false;
};

struct MarkdownTableRow {
    std::vector<MarkdownTableCell> cells;
};

struct MarkdownBlock {
    MarkdownBlockKind kind = MarkdownBlockKind::Paragraph;
    u8 heading_level = 0u;
    u8 indent_depth = 0u;
    bool ordered_item = false;
    u32 list_index = 0u;
    bool is_task_item = false;
    bool task_checked = false;
    std::vector<MarkdownInlineRun> runs;
    std::vector<MarkdownTableRow> table_rows;
};

struct UIMarkdownDocument {
    std::vector<MarkdownBlock> blocks;
    u64 content_hash = 0u;
    usize source_bytes = 0u;
    bool gfm_enabled = true;
};

inline constexpr usize kMarkdownHeadingLevelCount = 6u;
inline constexpr f32 kDefaultMarkdownFontSize = 16.0f;
inline constexpr std::array<f32, kMarkdownHeadingLevelCount> kDefaultMarkdownHeadingScales{1.75f, 1.5f,  1.3f,
                                                                                           1.15f, 1.05f, 0.95f};
inline constexpr f32 kDefaultMarkdownLineHeightFactor = 1.35f;
inline constexpr f32 kDefaultMarkdownParagraphSpacing = 10.0f;
inline constexpr f32 kDefaultMarkdownBlockPadding = 8.0f;
inline constexpr f32 kDefaultMarkdownIndentStep = 20.0f;
inline constexpr f32 kDefaultMarkdownTableCellPadding = 6.0f;
inline constexpr Vec4 kDefaultMdTextColor{0.92f, 0.93f, 0.96f, 1.0f};
inline constexpr Vec4 kDefaultMdHeadingColor{1.0f, 0.96f, 0.85f, 1.0f};
inline constexpr Vec4 kDefaultMdLinkColor{0.45f, 0.72f, 1.0f, 1.0f};
inline constexpr Vec4 kDefaultMdCodeBgColor{0.08f, 0.09f, 0.12f, 0.92f};
inline constexpr Vec4 kDefaultMdCodeTextColor{0.82f, 0.91f, 0.75f, 1.0f};
inline constexpr Vec4 kDefaultMdQuoteBarColor{0.55f, 0.62f, 0.78f, 0.95f};
inline constexpr Vec4 kDefaultMdRuleColor{0.40f, 0.44f, 0.52f, 0.85f};
inline constexpr Vec4 kDefaultMdTableHeaderBg{0.14f, 0.17f, 0.24f, 0.95f};
inline constexpr Vec4 kDefaultMdTableBorderColor{0.32f, 0.36f, 0.44f, 0.90f};
inline constexpr Vec4 kDefaultMdStrikeColor{0.62f, 0.64f, 0.70f, 0.90f};
inline constexpr Vec4 kDefaultMdMarkerColor{0.72f, 0.78f, 0.90f, 1.0f};

struct MarkdownTheme {
    f32 base_font_size = kDefaultMarkdownFontSize;
    std::array<f32, kMarkdownHeadingLevelCount> heading_scales = kDefaultMarkdownHeadingScales;
    f32 line_height_factor = kDefaultMarkdownLineHeightFactor;
    f32 paragraph_spacing = kDefaultMarkdownParagraphSpacing;
    f32 block_padding = kDefaultMarkdownBlockPadding;
    f32 indent_step = kDefaultMarkdownIndentStep;
    f32 rule_height = 2.0f;
    f32 table_cell_padding = kDefaultMarkdownTableCellPadding;
    Vec4 text_color = kDefaultMdTextColor;
    Vec4 heading_color = kDefaultMdHeadingColor;
    Vec4 link_color = kDefaultMdLinkColor;
    Vec4 code_bg_color = kDefaultMdCodeBgColor;
    Vec4 code_text_color = kDefaultMdCodeTextColor;
    Vec4 quote_bar_color = kDefaultMdQuoteBarColor;
    Vec4 rule_color = kDefaultMdRuleColor;
    Vec4 table_header_bg = kDefaultMdTableHeaderBg;
    Vec4 table_border_color = kDefaultMdTableBorderColor;
    Vec4 strike_color = kDefaultMdStrikeColor;
    Vec4 marker_color = kDefaultMdMarkerColor;
};

// Optional glyph-width measurement callback (e.g. backed by TextShaper).
// When empty, a deterministic monospace-em estimator is used.
using MarkdownMeasureFn = std::function<f32(StrView text, f32 font_size, u8 style_mask)>;

struct MarkdownLayoutQuad {
    UIRect rect{};
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
};

struct MarkdownLayoutLabel {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 font_size = kDefaultMarkdownFontSize;
    Str text;
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
    u8 style_mask = kMdStyleNone;
    Str link_url;
};

struct MarkdownLayout {
    std::vector<MarkdownLayoutQuad> quads;
    std::vector<MarkdownLayoutLabel> labels;
    f32 content_width = 0.0f;
    f32 content_height = 0.0f;
};

// Parses UTF-8 CommonMark (and optional GFM tables, strikethrough, autolinks, task lists)
// via MIT md4c. Dangerous link schemes (javascript:, vbscript:, data:) are stripped.
[[nodiscard]] Expected<UIMarkdownDocument, Str> ParseUiMarkdown(StrView utf8, bool enable_gfm = true);

// Bounded LRU cache of word-wrapped MarkdownLayout results keyed by source hash, length, width, theme hash, and GFM.
class UIMarkdownLayoutCache {
public:
    static constexpr usize kCapacity = 32u;

    UIMarkdownLayoutCache() = default;

    [[nodiscard]] const MarkdownLayout& GetOrBuild(StrView utf8, f32 max_width, const MarkdownTheme& theme = {},
                                                   const MarkdownMeasureFn& measure = {}, bool enable_gfm = true);

    void Invalidate() noexcept;
    [[nodiscard]] u64 RebuildCount() const noexcept { return m_rebuild_count; }
    [[nodiscard]] bool IsValid() const noexcept;

private:
    struct EntryKey {
        u64 source_hash = 0u;
        usize source_len = 0u;
        u64 theme_hash = 0u;
        f32 max_width = 0.0f;
        bool gfm = true;
        bool valid = false;
    };

    std::array<EntryKey, kCapacity> m_keys{};
    std::array<u64, kCapacity> m_last_used{};
    std::array<MarkdownLayout, kCapacity> m_layouts{};
    usize m_last_hit = 0u;
    u64 m_use_tick = 0u;
    u64 m_rebuild_count = 0u;
};

// Emits clipped, scrolled markdown quads and labels into RenderFrameOutput (normalized [0, 1] coords).
void RenderMarkdownToFrame(sim::RenderFrameOutput& frame, const MarkdownLayout& layout, UIRect viewport,
                           u32 physical_width, u32 physical_height, u32 base_layer, f32 scroll_y = 0.0f);

// Emits clipped, scrolled markdown background/decoration quads into ArenaUIDrawList with zero heap allocations.
usize RenderMarkdownToDrawList(ArenaUIDrawList& draw_list, const MarkdownLayout& layout, UIRect viewport,
                               u32 base_layer, f32 scroll_y = 0.0f) noexcept;

} // namespace client
