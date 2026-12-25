#include <engine/client/ui_markdown.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace client {

namespace {

constexpr u64 kFnvOffset = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr f32 kStrikeBaselineRatio = 0.52f;
constexpr f32 kStrikeThicknessPx = 1.5f;
constexpr f32 kWidthCacheEpsilon = 0.01f;

[[nodiscard]] u64 Fnv1aBytes(u64 seed, const void* data, usize len) noexcept {
    const auto* bytes = static_cast<const u8*>(data);
    u64 h = seed;
    for (usize i = 0u; i < len; ++i) {
        h ^= static_cast<u64>(bytes[i]);
        h *= kFnvPrime;
    }
    return h;
}

template <class T> void MixPod(u64& hash, const T& value) noexcept {
    hash = Fnv1aBytes(hash, &value, sizeof(T));
}

[[nodiscard]] u64 HashTheme(const MarkdownTheme& t) noexcept {
    u64 h = kFnvOffset;
    MixPod(h, t.base_font_size);
    MixPod(h, t.heading_scales);
    MixPod(h, t.line_height_factor);
    MixPod(h, t.paragraph_spacing);
    MixPod(h, t.block_padding);
    MixPod(h, t.indent_step);
    MixPod(h, t.rule_height);
    MixPod(h, t.table_cell_padding);
    MixPod(h, t.text_color);
    MixPod(h, t.heading_color);
    MixPod(h, t.link_color);
    MixPod(h, t.code_bg_color);
    MixPod(h, t.code_text_color);
    MixPod(h, t.quote_bar_color);
    MixPod(h, t.rule_color);
    MixPod(h, t.table_header_bg);
    MixPod(h, t.table_border_color);
    MixPod(h, t.strike_color);
    MixPod(h, t.marker_color);
    return h;
}

[[nodiscard]] f32 EstimateTextWidth(StrView text, f32 font_size, u8 style_mask, const MarkdownMeasureFn& measure) {
    if (measure) return std::max(0.0f, measure(text, font_size, style_mask));
    const f32 factor = (style_mask & kMdStyleCode) != 0u ? 0.60f : 0.54f;
    return static_cast<f32>(text.size()) * font_size * factor;
}

struct WrapContext {
    MarkdownLayout& out;
    const MarkdownTheme& theme;
    const MarkdownMeasureFn& measure;
    f32 x_start = 0.0f;
    f32 max_width = 0.0f;
    f32 font_size = kDefaultMarkdownFontSize;
    f32 line_h = kDefaultMarkdownFontSize * kDefaultMarkdownLineHeightFactor;
    Vec4 base_color{1.0f, 1.0f, 1.0f, 1.0f};
};

[[nodiscard]] Vec4 ResolveRunColor(const MarkdownInlineRun& run, const MarkdownTheme& theme, Vec4 fallback) noexcept {
    if ((run.style_mask & kMdStyleLink) != 0u) return theme.link_color;
    if ((run.style_mask & kMdStyleCode) != 0u) return theme.code_text_color;
    if ((run.style_mask & kMdStyleStrike) != 0u) return theme.strike_color;
    return fallback;
}

void EmitWrappedSegment(WrapContext& ctx, f32& cursor_x, f32& cursor_y, const MarkdownInlineRun& run, StrView token) {
    const f32 w = EstimateTextWidth(token, ctx.font_size, run.style_mask, ctx.measure);
    if (cursor_x > ctx.x_start && (cursor_x - ctx.x_start) + w > ctx.max_width) {
        cursor_x = ctx.x_start;
        cursor_y += ctx.line_h;
    }
    const Vec4 color = ResolveRunColor(run, ctx.theme, ctx.base_color);
    if ((run.style_mask & kMdStyleStrike) != 0u) {
        ctx.out.quads.push_back(MarkdownLayoutQuad{
            .rect = UIRect{cursor_x, cursor_y + ctx.font_size * kStrikeBaselineRatio, w, kStrikeThicknessPx},
            .rgba = ctx.theme.strike_color,
        });
    }
    ctx.out.labels.push_back(MarkdownLayoutLabel{
        .x = cursor_x,
        .y = cursor_y,
        .font_size = ctx.font_size,
        .text = Str{token},
        .rgba = color,
        .style_mask = run.style_mask,
        .link_url = run.link_url,
    });
    cursor_x += w;
    ctx.out.content_width = std::max(ctx.out.content_width, cursor_x);
}

void LayoutInlineRuns(WrapContext& ctx, const std::vector<MarkdownInlineRun>& runs, f32& cursor_y) {
    f32 cursor_x = ctx.x_start;
    for (const MarkdownInlineRun& run : runs) {
        usize pos = 0u;
        const StrView text = run.text;
        while (pos < text.size()) {
            const usize nl = text.find('\n', pos);
            const StrView line = nl == StrView::npos ? text.substr(pos) : text.substr(pos, nl - pos);
            usize tok = 0u;
            while (tok < line.size()) {
                const usize sp = line.find(' ', tok);
                const StrView word = sp == StrView::npos ? line.substr(tok) : line.substr(tok, sp - tok + 1u);
                if (!word.empty()) EmitWrappedSegment(ctx, cursor_x, cursor_y, run, word);
                tok = sp == StrView::npos ? line.size() : sp + 1u;
            }
            if (nl == StrView::npos) break;
            cursor_x = ctx.x_start;
            cursor_y += ctx.line_h;
            pos = nl + 1u;
        }
    }
    cursor_y += ctx.line_h;
}

void LayoutTableBlock(MarkdownLayout& out, const MarkdownBlock& blk, const MarkdownTheme& theme,
                      const MarkdownMeasureFn& measure, f32 max_width, f32& cursor_y) {
    usize cols = 0u;
    for (const auto& row : blk.table_rows) cols = std::max(cols, row.cells.size());
    if (cols == 0u) return;

    const f32 indent = static_cast<f32>(blk.indent_depth) * theme.indent_step;
    const f32 table_w = std::max(1.0f, max_width - indent);
    const f32 col_w = table_w / static_cast<f32>(cols);
    const f32 pad = theme.table_cell_padding;
    const f32 line_h = theme.base_font_size * theme.line_height_factor;

    for (const auto& row : blk.table_rows) {
        const bool is_hdr = !row.cells.empty() && row.cells.front().is_header;
        const f32 row_top = cursor_y;
        f32 row_bottom = row_top + line_h + 2.0f * pad;
        const usize quad_start = out.quads.size();
        if (is_hdr) out.quads.push_back(MarkdownLayoutQuad{.rect = {}, .rgba = theme.table_header_bg});

        for (usize c = 0u; c < row.cells.size(); ++c) {
            f32 cell_y = row_top + pad;
            WrapContext cell_ctx{
                .out = out,
                .theme = theme,
                .measure = measure,
                .x_start = indent + static_cast<f32>(c) * col_w + pad,
                .max_width = std::max(1.0f, col_w - 2.0f * pad),
                .font_size = theme.base_font_size,
                .line_h = line_h,
                .base_color = is_hdr ? theme.heading_color : theme.text_color,
            };
            LayoutInlineRuns(cell_ctx, row.cells[c].runs, cell_y);
            row_bottom = std::max(row_bottom, cell_y + pad);
        }
        if (is_hdr) out.quads[quad_start].rect = UIRect{indent, row_top, table_w, row_bottom - row_top};
        out.quads.push_back(MarkdownLayoutQuad{
            .rect = UIRect{indent, row_bottom - 1.0f, table_w, 1.0f},
            .rgba = theme.table_border_color,
        });
        out.content_width = std::max(out.content_width, indent + table_w);
        cursor_y = row_bottom;
    }
    cursor_y += theme.paragraph_spacing;
}

Str FormatListMarker(const MarkdownBlock& blk) {
    if (blk.is_task_item) return blk.task_checked ? "[x] " : "[ ] ";
    if (blk.ordered_item) return std::to_string(blk.list_index) + ". ";
    return "- ";
}

void LayoutSingleBlock(MarkdownLayout& out, const MarkdownBlock& blk, const MarkdownTheme& theme,
                       const MarkdownMeasureFn& measure, f32 max_width, f32& cursor_y) {
    const f32 indent = static_cast<f32>(blk.indent_depth) * theme.indent_step;
    const f32 avail_w = std::max(1.0f, max_width - indent);
    if (blk.kind == MarkdownBlockKind::Rule) {
        out.quads.push_back(MarkdownLayoutQuad{
            .rect = UIRect{indent, cursor_y + theme.paragraph_spacing * 0.5f, avail_w, theme.rule_height},
            .rgba = theme.rule_color,
        });
        cursor_y += theme.rule_height + theme.paragraph_spacing;
        return;
    }
    if (blk.kind == MarkdownBlockKind::Table) {
        LayoutTableBlock(out, blk, theme, measure, max_width, cursor_y);
        return;
    }
    if (blk.kind == MarkdownBlockKind::CodeBlock) {
        const f32 pad = theme.block_padding;
        const f32 top = cursor_y;
        const usize bg_idx = out.quads.size();
        out.quads.push_back(MarkdownLayoutQuad{.rect = {}, .rgba = theme.code_bg_color});
        f32 inner_y = top + pad;
        WrapContext code_ctx{
            .out = out,
            .theme = theme,
            .measure = measure,
            .x_start = indent + pad,
            .max_width = std::max(1.0f, avail_w - 2.0f * pad),
            .font_size = theme.base_font_size,
            .line_h = theme.base_font_size * theme.line_height_factor,
            .base_color = theme.code_text_color,
        };
        LayoutInlineRuns(code_ctx, blk.runs, inner_y);
        const f32 box_h = (inner_y - top) + pad;
        out.quads[bg_idx].rect = UIRect{indent, top, avail_w, box_h};
        cursor_y = top + box_h + theme.paragraph_spacing;
        return;
    }
    f32 font_size = theme.base_font_size;
    Vec4 color = theme.text_color;
    if (blk.kind == MarkdownBlockKind::Heading) {
        const usize idx = blk.heading_level > 0u ? std::min<usize>(blk.heading_level - 1u, 5u) : 0u;
        font_size *= theme.heading_scales[idx];
        color = theme.heading_color;
    } else if (blk.kind == MarkdownBlockKind::ListItem) {
        Str marker = FormatListMarker(blk);
        const f32 mw = EstimateTextWidth(marker, font_size, kMdStyleNone, measure);
        out.labels.push_back(MarkdownLayoutLabel{
            .x = std::max(0.0f, indent - mw),
            .y = cursor_y,
            .font_size = font_size,
            .text = std::move(marker),
            .rgba = theme.marker_color,
            .style_mask = kMdStyleNone,
            .link_url = {},
        });
    }
    WrapContext ctx{
        .out = out,
        .theme = theme,
        .measure = measure,
        .x_start = indent,
        .max_width = avail_w,
        .font_size = font_size,
        .line_h = font_size * theme.line_height_factor,
        .base_color = color,
    };
    LayoutInlineRuns(ctx, blk.runs, cursor_y);
    cursor_y += theme.paragraph_spacing;
}

} // namespace

const MarkdownLayout& UIMarkdownLayoutCache::GetOrBuild(StrView utf8, f32 max_width, const MarkdownTheme& theme,
                                                        const MarkdownMeasureFn& measure, bool enable_gfm) {
    const u64 src_hash = core::HashStr64(utf8);
    const u64 t_hash = HashTheme(theme);
    const f32 clamped_w = std::max(1.0f, max_width);
    const auto matches = [&](usize idx) noexcept {
        const EntryKey& key = m_keys[idx];
        return key.valid && key.source_hash == src_hash && key.source_len == utf8.size() && key.theme_hash == t_hash &&
               key.gfm == enable_gfm && std::abs(key.max_width - clamped_w) < kWidthCacheEpsilon;
    };

    if (matches(m_last_hit)) {
        m_last_used[m_last_hit] = ++m_use_tick;
        return m_layouts[m_last_hit];
    }

    usize victim = 0u;
    u64 oldest_tick = m_last_used[0];
    bool found_empty = !m_keys[0].valid;
    for (usize i = 0u; i < kCapacity; ++i) {
        if (matches(i)) {
            m_last_hit = i;
            m_last_used[i] = ++m_use_tick;
            return m_layouts[i];
        }
        if (!found_empty) {
            if (!m_keys[i].valid) {
                victim = i;
                found_empty = true;
            } else if (m_last_used[i] < oldest_tick) {
                oldest_tick = m_last_used[i];
                victim = i;
            }
        }
    }

    MarkdownLayout& layout = m_layouts[victim];
    layout.quads.clear();
    layout.labels.clear();
    layout.content_width = 0.0f;
    layout.content_height = 0.0f;
    if (auto parsed = ParseUiMarkdown(utf8, enable_gfm); parsed.has_value()) {
        f32 cursor_y = 0.0f;
        for (const MarkdownBlock& blk : parsed->blocks) {
            LayoutSingleBlock(layout, blk, theme, measure, clamped_w, cursor_y);
        }
        layout.content_height = cursor_y;
    }

    m_keys[victim] = EntryKey{
        .source_hash = src_hash,
        .source_len = utf8.size(),
        .theme_hash = t_hash,
        .max_width = clamped_w,
        .gfm = enable_gfm,
        .valid = true,
    };
    m_last_used[victim] = ++m_use_tick;
    m_last_hit = victim;
    ++m_rebuild_count;
    return layout;
}

void UIMarkdownLayoutCache::Invalidate() noexcept {
    for (usize i = 0u; i < kCapacity; ++i) {
        m_keys[i] = EntryKey{};
        m_last_used[i] = 0u;
        m_layouts[i] = MarkdownLayout{};
    }
    m_last_hit = 0u;
    m_use_tick = 0u;
}

bool UIMarkdownLayoutCache::IsValid() const noexcept {
    for (const EntryKey& key : m_keys) {
        if (key.valid) return true;
    }
    return false;
}

} // namespace client
