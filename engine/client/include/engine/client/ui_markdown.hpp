#pragma once

// MIT md4c-backed CommonMark + GFM Markdown parser, layout cache, and renderer
// targeting both RenderFrameOutput (normalized quads/labels) and ArenaUiDrawList.

#include <engine/client/ui.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>

#include <array>
#include <functional>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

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

struct UiMarkdownDocument {
    std::vector<MarkdownBlock> blocks;
    u64 content_hash = 0u;
    usize source_bytes = 0u;
    bool gfm_enabled = true;
};

struct MarkdownTheme {
    f32 base_font_size = 16.0f;
    std::array<f32, 6> heading_scales{1.75f, 1.5f, 1.3f, 1.15f, 1.05f, 0.95f};
    f32 line_height_factor = 1.35f;
    f32 paragraph_spacing = 10.0f;
    f32 block_padding = 8.0f;
    f32 indent_step = 20.0f;
    f32 rule_height = 2.0f;
    f32 table_cell_padding = 6.0f;
    Vec4 text_color{0.92f, 0.93f, 0.96f, 1.0f};
    Vec4 heading_color{1.0f, 0.96f, 0.85f, 1.0f};
    Vec4 link_color{0.45f, 0.72f, 1.0f, 1.0f};
    Vec4 code_bg_color{0.08f, 0.09f, 0.12f, 0.92f};
    Vec4 code_text_color{0.82f, 0.91f, 0.75f, 1.0f};
    Vec4 quote_bar_color{0.55f, 0.62f, 0.78f, 0.95f};
    Vec4 rule_color{0.40f, 0.44f, 0.52f, 0.85f};
    Vec4 table_header_bg{0.14f, 0.17f, 0.24f, 0.95f};
    Vec4 table_border_color{0.32f, 0.36f, 0.44f, 0.90f};
    Vec4 strike_color{0.62f, 0.64f, 0.70f, 0.90f};
    Vec4 marker_color{0.72f, 0.78f, 0.90f, 1.0f};
};

// Optional glyph-width measurement callback (e.g. backed by TextShaper).
// When empty, a deterministic monospace-em estimator is used.
using MarkdownMeasureFn = std::function<f32(StrView text, f32 font_size, u8 style_mask)>;

struct MarkdownLayoutQuad {
    UiRect rect{};
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
};

struct MarkdownLayoutLabel {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 font_size = 16.0f;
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
[[nodiscard]] Expected<UiMarkdownDocument, Str> parse_ui_markdown(StrView utf8, bool enable_gfm = true);

// Caches word-wrapped MarkdownLayout results keyed by source hash, length, width, theme hash, and GFM flag.
class UiMarkdownLayoutCache {
public:
    UiMarkdownLayoutCache() = default;

    [[nodiscard]] const MarkdownLayout& get_or_build(StrView utf8, f32 max_width, const MarkdownTheme& theme = {},
                                                     const MarkdownMeasureFn& measure = {}, bool enable_gfm = true);

    void invalidate() noexcept;
    [[nodiscard]] u64 rebuild_count() const noexcept { return rebuild_count_; }
    [[nodiscard]] bool is_valid() const noexcept { return valid_; }

private:
    u64 cached_source_hash_ = 0u;
    usize cached_source_len_ = 0u;
    u64 cached_theme_hash_ = 0u;
    f32 cached_max_width_ = 0.0f;
    bool cached_gfm_ = true;
    bool valid_ = false;
    u64 rebuild_count_ = 0u;
    MarkdownLayout cached_layout_;
};

// Emits clipped, scrolled markdown quads and labels into RenderFrameOutput (normalized [0, 1] coords).
void render_markdown_to_frame(engine::sim::RenderFrameOutput& frame, const MarkdownLayout& layout, UiRect viewport,
                              u32 physical_width, u32 physical_height, u32 base_layer, f32 scroll_y = 0.0f);

// Emits clipped, scrolled markdown background/decoration quads into ArenaUiDrawList with zero heap allocations.
usize render_markdown_to_draw_list(ArenaUiDrawList& draw_list, const MarkdownLayout& layout, UiRect viewport,
                                   u32 base_layer, f32 scroll_y = 0.0f) noexcept;

} // namespace engine::client
