#include <engine/client/ui_markdown.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <md4c.h>
#include <string>
#include <utility>

namespace engine::client {

namespace {

constexpr u64 kFnvOffset = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;

// Explicit portable flags matching md4c 0.5.3+ (avoids 0.6.0 MD_DIALECT_GITHUB additions).
constexpr unsigned kPortableGfmFlags =
    MD_FLAG_PERMISSIVEAUTOLINKS | MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS | MD_FLAG_NOHTML;
constexpr unsigned kPortableCommonMarkFlags = MD_FLAG_NOHTML;

[[nodiscard]] u64 fnv1a_bytes(u64 seed, const void* data, usize len) noexcept {
    const auto* bytes = static_cast<const u8*>(data);
    u64 h = seed;
    for (usize i = 0u; i < len; ++i) {
        h ^= static_cast<u64>(bytes[i]);
        h *= kFnvPrime;
    }
    return h;
}

[[nodiscard]] u64 hash_str(StrView s) noexcept {
    return engine::core::hash_str64(s);
}

[[nodiscard]] u64 hash_theme(const MarkdownTheme& t) noexcept {
    u64 h = kFnvOffset;
    h = fnv1a_bytes(h, &t.base_font_size, sizeof(t.base_font_size));
    h = fnv1a_bytes(h, t.heading_scales.data(), sizeof(t.heading_scales));
    h = fnv1a_bytes(h, &t.line_height_factor, sizeof(t.line_height_factor));
    h = fnv1a_bytes(h, &t.paragraph_spacing, sizeof(t.paragraph_spacing));
    h = fnv1a_bytes(h, &t.block_padding, sizeof(t.block_padding));
    h = fnv1a_bytes(h, &t.indent_step, sizeof(t.indent_step));
    h = fnv1a_bytes(h, &t.rule_height, sizeof(t.rule_height));
    h = fnv1a_bytes(h, &t.table_cell_padding, sizeof(t.table_cell_padding));
    h = fnv1a_bytes(h, &t.text_color, sizeof(t.text_color));
    h = fnv1a_bytes(h, &t.heading_color, sizeof(t.heading_color));
    h = fnv1a_bytes(h, &t.link_color, sizeof(t.link_color));
    h = fnv1a_bytes(h, &t.code_bg_color, sizeof(t.code_bg_color));
    h = fnv1a_bytes(h, &t.code_text_color, sizeof(t.code_text_color));
    h = fnv1a_bytes(h, &t.quote_bar_color, sizeof(t.quote_bar_color));
    h = fnv1a_bytes(h, &t.rule_color, sizeof(t.rule_color));
    h = fnv1a_bytes(h, &t.table_header_bg, sizeof(t.table_header_bg));
    h = fnv1a_bytes(h, &t.table_border_color, sizeof(t.table_border_color));
    h = fnv1a_bytes(h, &t.strike_color, sizeof(t.strike_color));
    h = fnv1a_bytes(h, &t.marker_color, sizeof(t.marker_color));
    return h;
}

[[nodiscard]] char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool starts_with_icase(StrView s, StrView prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    for (usize i = 0u; i < prefix.size(); ++i) {
        if (ascii_lower(s[i]) != ascii_lower(prefix[i])) return false;
    }
    return true;
}

[[nodiscard]] Str sanitize_url(StrView raw) {
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t')) raw.remove_prefix(1u);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t')) raw.remove_suffix(1u);
    if (starts_with_icase(raw, "javascript:") || starts_with_icase(raw, "vbscript:") ||
        starts_with_icase(raw, "data:")) {
        return {};
    }
    return Str{raw};
}

void append_utf8_cp(Str& out, u32 cp) {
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

[[nodiscard]] int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

[[nodiscard]] bool decode_numeric_entity(StrView ent, Str& out) {
    const bool hex = ent.size() > 3u && (ent[2] == 'x' || ent[2] == 'X');
    const usize start = hex ? 3u : 2u;
    const u32 base = hex ? 16u : 10u;
    u32 cp = 0u;
    bool any = false;
    usize i = start;
    for (; i < ent.size() && ent[i] != ';'; ++i) {
        int d = -1;
        if (hex) {
            d = hex_digit(ent[i]);
        } else if (ent[i] >= '0' && ent[i] <= '9') {
            d = ent[i] - '0';
        }
        if (d < 0) return false;
        any = true;
        if (cp <= 0x10FFFFu / base) cp = (cp * base) + static_cast<u32>(d);
    }
    if (!any || i + 1u != ent.size() || ent[i] != ';') return false;
    append_utf8_cp(out, cp);
    return true;
}

[[nodiscard]] Str decode_entity(StrView ent) {
    if (ent == "&amp;") return "&";
    if (ent == "&lt;") return "<";
    if (ent == "&gt;") return ">";
    if (ent == "&quot;") return "\"";
    if (ent == "&apos;") return "'";
    if (ent == "&nbsp;") return " ";
    if (ent.size() >= 4u && ent[0] == '&' && ent[1] == '#') {
        Str out;
        if (decode_numeric_entity(ent, out)) return out;
    }
    return Str{ent};
}

[[nodiscard]] Str extract_md_attr(const MD_ATTRIBUTE& attr) {
    if (attr.text == nullptr || attr.size == 0u) return {};
    return Str{attr.text, static_cast<usize>(attr.size)};
}

struct ListFrame {
    bool ordered = false;
    u32 next_index = 1u;
};

struct ParseState {
    UiMarkdownDocument doc;
    std::vector<ListFrame> lists;
    std::vector<u8> style_stack;
    std::vector<Str> link_stack;
    usize block_count = 0u;
    usize depth = 0u;
    u8 quote_depth = 0u;
    bool in_table_header = false;
    bool in_table_cell = false;
    bool in_code_block = false;
    bool failed = false;
    Str error;

    [[nodiscard]] u8 current_style() const noexcept {
        return style_stack.empty() ? static_cast<u8>(kMdStyleNone) : style_stack.back();
    }

    [[nodiscard]] StrView current_link() const noexcept {
        return link_stack.empty() ? StrView{} : StrView{link_stack.back()};
    }

    [[nodiscard]] std::vector<MarkdownInlineRun>* active_runs() noexcept {
        if (doc.blocks.empty()) return nullptr;
        MarkdownBlock& blk = doc.blocks.back();
        if (blk.kind == MarkdownBlockKind::Table && in_table_cell && !blk.table_rows.empty()) {
            MarkdownTableRow& row = blk.table_rows.back();
            if (!row.cells.empty()) return &row.cells.back().runs;
            return nullptr;
        }
        return &blk.runs;
    }

    bool push_block(MarkdownBlock blk) {
        if (block_count >= kMaxMarkdownBlocks) {
            failed = true;
            error = "markdown block limit exceeded";
            return false;
        }
        ++block_count;
        doc.blocks.push_back(std::move(blk));
        return true;
    }

    void append_text(StrView view, u8 extra_style = kMdStyleNone) {
        auto* runs = active_runs();
        if (runs == nullptr || view.empty()) return;
        const u8 mask = static_cast<u8>(current_style() | extra_style);
        const StrView link = current_link();
        if (!runs->empty() && runs->back().style_mask == mask && runs->back().link_url == link) {
            runs->back().text.append(view);
            return;
        }
        runs->push_back(MarkdownInlineRun{.text = Str{view}, .link_url = Str{link}, .style_mask = mask});
    }
};

void enter_list_block(ParseState& st, MD_BLOCKTYPE type, void* detail) {
    ListFrame frame{};
    if (type == MD_BLOCK_OL) {
        const auto* ol = static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
        frame.ordered = true;
        frame.next_index = ol != nullptr ? static_cast<u32>(ol->start) : 1u;
    }
    st.lists.push_back(frame);
}

bool enter_table_block(ParseState& st, MD_BLOCKTYPE type) {
    if (type == MD_BLOCK_TABLE) {
        MarkdownBlock blk{};
        blk.kind = MarkdownBlockKind::Table;
        blk.indent_depth = st.quote_depth;
        return st.push_block(std::move(blk));
    }
    if (type == MD_BLOCK_THEAD) {
        st.in_table_header = true;
    } else if (type == MD_BLOCK_TBODY) {
        st.in_table_header = false;
    } else if (type == MD_BLOCK_TR && !st.doc.blocks.empty() && st.doc.blocks.back().kind == MarkdownBlockKind::Table) {
        st.doc.blocks.back().table_rows.emplace_back();
    } else if ((type == MD_BLOCK_TH || type == MD_BLOCK_TD) && !st.doc.blocks.empty() &&
               st.doc.blocks.back().kind == MarkdownBlockKind::Table && !st.doc.blocks.back().table_rows.empty()) {
        MarkdownTableCell cell{};
        cell.is_header = (type == MD_BLOCK_TH) || st.in_table_header;
        st.doc.blocks.back().table_rows.back().cells.push_back(std::move(cell));
        st.in_table_cell = true;
    }
    return true;
}

bool enter_list_item_block(ParseState& st, void* detail, MarkdownBlock& blk) {
    const auto* li = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
    blk.kind = MarkdownBlockKind::ListItem;
    if (!st.lists.empty()) {
        blk.ordered_item = st.lists.back().ordered;
        blk.list_index = st.lists.back().next_index++;
    }
    if (li != nullptr && li->is_task != 0) {
        blk.is_task_item = true;
        blk.task_checked = (li->task_mark == 'x' || li->task_mark == 'X');
    }
    return st.push_block(std::move(blk));
}

bool enter_content_block(ParseState& st, MD_BLOCKTYPE type, void* detail) {
    MarkdownBlock blk{};
    blk.indent_depth = static_cast<u8>(st.quote_depth + st.lists.size());
    switch (type) {
    case MD_BLOCK_H: {
        const auto* h = static_cast<const MD_BLOCK_H_DETAIL*>(detail);
        blk.kind = MarkdownBlockKind::Heading;
        blk.heading_level = h != nullptr ? static_cast<u8>(std::clamp(h->level, 1u, 6u)) : 1u;
        return st.push_block(std::move(blk));
    }
    case MD_BLOCK_P: {
        const bool in_empty_list_item = !st.doc.blocks.empty() &&
                                        st.doc.blocks.back().kind == MarkdownBlockKind::ListItem &&
                                        st.doc.blocks.back().runs.empty();
        if (st.in_table_cell || in_empty_list_item) return true;
        blk.kind = MarkdownBlockKind::Paragraph;
        return st.push_block(std::move(blk));
    }
    case MD_BLOCK_CODE:
        blk.kind = MarkdownBlockKind::CodeBlock;
        st.in_code_block = true;
        return st.push_block(std::move(blk));
    case MD_BLOCK_HR:
        blk.kind = MarkdownBlockKind::Rule;
        return st.push_block(std::move(blk));
    case MD_BLOCK_LI:
        return enter_list_item_block(st, detail, blk);
    default:
        return true;
    }
}

int on_enter_block(MD_BLOCKTYPE type, void* detail, void* userdata) {
    auto& st = *static_cast<ParseState*>(userdata);
    if (st.failed) return 1;
    if (++st.depth > kMaxMarkdownNesting) {
        st.failed = true;
        st.error = "markdown nesting limit exceeded";
        return 1;
    }
    if (type == MD_BLOCK_DOC) return 0;
    if (type == MD_BLOCK_QUOTE) {
        ++st.quote_depth;
        return 0;
    }
    if (type == MD_BLOCK_UL || type == MD_BLOCK_OL) {
        enter_list_block(st, type, detail);
        return 0;
    }
    if (type == MD_BLOCK_TABLE || type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY || type == MD_BLOCK_TR ||
        type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
        return enter_table_block(st, type) ? 0 : 1;
    }
    return enter_content_block(st, type, detail) ? 0 : 1;
}

int on_leave_block(MD_BLOCKTYPE type, void*, void* userdata) {
    auto& st = *static_cast<ParseState*>(userdata);
    if (st.depth > 0u) --st.depth;
    if (type == MD_BLOCK_QUOTE && st.quote_depth > 0u) {
        --st.quote_depth;
    } else if ((type == MD_BLOCK_UL || type == MD_BLOCK_OL) && !st.lists.empty()) {
        st.lists.pop_back();
    } else if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
        st.in_table_cell = false;
    } else if (type == MD_BLOCK_CODE) {
        st.in_code_block = false;
    } else if (type == MD_BLOCK_THEAD) {
        st.in_table_header = false;
    }
    return 0;
}

int on_enter_span(MD_SPANTYPE type, void* detail, void* userdata) {
    auto& st = *static_cast<ParseState*>(userdata);
    if (st.failed) return 1;
    u8 next = st.current_style();
    switch (type) {
    case MD_SPAN_STRONG:
        next = static_cast<u8>(next | kMdStyleBold);
        break;
    case MD_SPAN_EM:
        next = static_cast<u8>(next | kMdStyleItalic);
        break;
    case MD_SPAN_CODE:
        next = static_cast<u8>(next | kMdStyleCode);
        break;
    case MD_SPAN_DEL:
        next = static_cast<u8>(next | kMdStyleStrike);
        break;
    case MD_SPAN_A: {
        const auto* a = static_cast<const MD_SPAN_A_DETAIL*>(detail);
        const Str safe = a != nullptr ? sanitize_url(extract_md_attr(a->href)) : Str{};
        st.link_stack.push_back(safe);
        if (!safe.empty()) next = static_cast<u8>(next | kMdStyleLink);
        break;
    }
    case MD_SPAN_IMG:
        st.append_text("[img: ");
        break;
    default:
        break;
    }
    st.style_stack.push_back(next);
    return 0;
}

int on_leave_span(MD_SPANTYPE type, void*, void* userdata) {
    auto& st = *static_cast<ParseState*>(userdata);
    if (type == MD_SPAN_IMG) {
        st.append_text("]");
    } else if (type == MD_SPAN_A && !st.link_stack.empty()) {
        st.link_stack.pop_back();
    }
    if (!st.style_stack.empty()) st.style_stack.pop_back();
    return 0;
}

int on_text(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
    auto& st = *static_cast<ParseState*>(userdata);
    if (st.failed) return 1;
    const StrView view = (text != nullptr && size > 0u) ? StrView{text, static_cast<usize>(size)} : StrView{};
    switch (type) {
    case MD_TEXT_NORMAL:
    case MD_TEXT_HTML:
    case MD_TEXT_LATEXMATH:
        st.append_text(view);
        break;
    case MD_TEXT_CODE:
        st.append_text(view, kMdStyleCode);
        break;
    case MD_TEXT_NULLCHAR:
        st.append_text("\xEF\xBF\xBD");
        break;
    case MD_TEXT_ENTITY:
        st.append_text(decode_entity(view));
        break;
    case MD_TEXT_BR:
        st.append_text("\n");
        break;
    case MD_TEXT_SOFTBR:
        st.append_text(st.in_code_block ? "\n" : " ");
        break;
    default:
        break;
    }
    return 0;
}

[[nodiscard]] f32 estimate_text_width(StrView text, f32 font_size, u8 style_mask, const MarkdownMeasureFn& measure) {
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
    f32 font_size = 16.0f;
    f32 line_h = 21.6f;
    Vec4 base_color{1.0f, 1.0f, 1.0f, 1.0f};
};

[[nodiscard]] Vec4 resolve_run_color(const MarkdownInlineRun& run, const MarkdownTheme& theme, Vec4 fallback) noexcept {
    if ((run.style_mask & kMdStyleLink) != 0u) return theme.link_color;
    if ((run.style_mask & kMdStyleCode) != 0u) return theme.code_text_color;
    if ((run.style_mask & kMdStyleStrike) != 0u) return theme.strike_color;
    return fallback;
}

void emit_wrapped_segment(WrapContext& ctx, f32& cursor_x, f32& cursor_y, const MarkdownInlineRun& run, StrView token) {
    const f32 w = estimate_text_width(token, ctx.font_size, run.style_mask, ctx.measure);
    if (cursor_x > ctx.x_start && (cursor_x - ctx.x_start) + w > ctx.max_width) {
        cursor_x = ctx.x_start;
        cursor_y += ctx.line_h;
    }
    const Vec4 color = resolve_run_color(run, ctx.theme, ctx.base_color);
    if ((run.style_mask & kMdStyleStrike) != 0u) {
        ctx.out.quads.push_back(MarkdownLayoutQuad{
            .rect = UiRect{cursor_x, cursor_y + ctx.font_size * 0.52f, w, 1.5f},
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

void layout_inline_runs(WrapContext& ctx, const std::vector<MarkdownInlineRun>& runs, f32& cursor_y) {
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
                if (!word.empty()) emit_wrapped_segment(ctx, cursor_x, cursor_y, run, word);
                tok = sp == StrView::npos ? line.size() : sp + 1u;
            }
            if (nl != StrView::npos) {
                cursor_x = ctx.x_start;
                cursor_y += ctx.line_h;
                pos = nl + 1u;
            } else {
                break;
            }
        }
    }
    cursor_y += ctx.line_h;
}

void layout_table_block(MarkdownLayout& out, const MarkdownBlock& blk, const MarkdownTheme& theme,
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
            layout_inline_runs(cell_ctx, row.cells[c].runs, cell_y);
            row_bottom = std::max(row_bottom, cell_y + pad);
        }
        const f32 row_h = row_bottom - row_top;
        if (is_hdr) out.quads[quad_start].rect = UiRect{indent, row_top, table_w, row_h};
        out.quads.push_back(MarkdownLayoutQuad{
            .rect = UiRect{indent, row_bottom - 1.0f, table_w, 1.0f},
            .rgba = theme.table_border_color,
        });
        out.content_width = std::max(out.content_width, indent + table_w);
        cursor_y = row_bottom;
    }
    cursor_y += theme.paragraph_spacing;
}

void layout_single_block(MarkdownLayout& out, const MarkdownBlock& blk, const MarkdownTheme& theme,
                         const MarkdownMeasureFn& measure, f32 max_width, f32& cursor_y) {
    const f32 indent = static_cast<f32>(blk.indent_depth) * theme.indent_step;
    const f32 avail_w = std::max(1.0f, max_width - indent);
    if (blk.kind == MarkdownBlockKind::Rule) {
        out.quads.push_back(MarkdownLayoutQuad{
            .rect = UiRect{indent, cursor_y + theme.paragraph_spacing * 0.5f, avail_w, theme.rule_height},
            .rgba = theme.rule_color,
        });
        cursor_y += theme.rule_height + theme.paragraph_spacing;
        return;
    }
    if (blk.kind == MarkdownBlockKind::Table) {
        layout_table_block(out, blk, theme, measure, max_width, cursor_y);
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
        layout_inline_runs(code_ctx, blk.runs, inner_y);
        const f32 box_h = (inner_y - top) + pad;
        out.quads[bg_idx].rect = UiRect{indent, top, avail_w, box_h};
        cursor_y = top + box_h + theme.paragraph_spacing;
        return;
    }
    f32 font_size = theme.base_font_size;
    Vec4 color = theme.text_color;
    f32 text_x = indent;
    if (blk.kind == MarkdownBlockKind::Heading) {
        const usize idx = blk.heading_level > 0u ? std::min<usize>(blk.heading_level - 1u, 5u) : 0u;
        font_size *= theme.heading_scales[idx];
        color = theme.heading_color;
    } else if (blk.kind == MarkdownBlockKind::ListItem) {
        Str marker;
        if (blk.is_task_item) {
            marker = blk.task_checked ? "[x] " : "[ ] ";
        } else if (blk.ordered_item) {
            marker = std::to_string(blk.list_index) + ". ";
        } else {
            marker = "- ";
        }
        const f32 mw = estimate_text_width(marker, font_size, kMdStyleNone, measure);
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
        .x_start = text_x,
        .max_width = avail_w,
        .font_size = font_size,
        .line_h = font_size * theme.line_height_factor,
        .base_color = color,
    };
    layout_inline_runs(ctx, blk.runs, cursor_y);
    cursor_y += theme.paragraph_spacing;
}

[[nodiscard]] bool clip_rect(UiRect local, UiRect viewport, f32 scroll_y, UiRect& clipped) noexcept {
    const f32 x0 = viewport.x + local.x;
    const f32 y0 = viewport.y + local.y - scroll_y;
    const f32 x1 = x0 + local.w;
    const f32 y1 = y0 + local.h;
    const f32 cx0 = std::max(x0, viewport.x);
    const f32 cy0 = std::max(y0, viewport.y);
    const f32 cx1 = std::min(x1, viewport.x + viewport.w);
    const f32 cy1 = std::min(y1, viewport.y + viewport.h);
    if (cx1 <= cx0 || cy1 <= cy0) return false;
    clipped = UiRect{cx0, cy0, cx1 - cx0, cy1 - cy0};
    return true;
}

} // namespace

Expected<UiMarkdownDocument, Str> parse_ui_markdown(StrView utf8, bool enable_gfm) {
    if (utf8.size() > kMaxMarkdownBytes) return std::unexpected(Str{"markdown input exceeds 1 MiB limit"});
    if (utf8.size() > static_cast<usize>(std::numeric_limits<MD_SIZE>::max())) {
        return std::unexpected(Str{"markdown input exceeds parser size limit"});
    }

    ParseState st{};
    st.doc.source_bytes = utf8.size();
    st.doc.gfm_enabled = enable_gfm;
    st.doc.content_hash = hash_str(utf8);

    MD_PARSER parser{};
    parser.flags = enable_gfm ? kPortableGfmFlags : kPortableCommonMarkFlags;
    parser.enter_block = &on_enter_block;
    parser.leave_block = &on_leave_block;
    parser.enter_span = &on_enter_span;
    parser.leave_span = &on_leave_span;
    parser.text = &on_text;

    const MD_CHAR* input = utf8.empty() ? "" : utf8.data();
    const int rc = md_parse(input, static_cast<MD_SIZE>(utf8.size()), &parser, &st);
    if (rc != 0 || st.failed) {
        return std::unexpected(st.error.empty() ? Str{"md4c failed to parse markdown input"} : std::move(st.error));
    }
    return std::move(st.doc);
}

const MarkdownLayout& UiMarkdownLayoutCache::get_or_build(StrView utf8, f32 max_width, const MarkdownTheme& theme,
                                                          const MarkdownMeasureFn& measure, bool enable_gfm) {
    const u64 src_hash = hash_str(utf8);
    const u64 t_hash = hash_theme(theme);
    const f32 clamped_w = std::max(1.0f, max_width);
    if (valid_ && cached_source_hash_ == src_hash && cached_source_len_ == utf8.size() &&
        cached_theme_hash_ == t_hash && cached_gfm_ == enable_gfm && std::abs(cached_max_width_ - clamped_w) < 0.01f) {
        return cached_layout_;
    }

    cached_layout_ = MarkdownLayout{};
    if (auto parsed = parse_ui_markdown(utf8, enable_gfm); parsed.has_value()) {
        f32 cursor_y = 0.0f;
        for (const MarkdownBlock& blk : parsed->blocks) {
            layout_single_block(cached_layout_, blk, theme, measure, clamped_w, cursor_y);
        }
        cached_layout_.content_height = cursor_y;
    }

    cached_source_hash_ = src_hash;
    cached_source_len_ = utf8.size();
    cached_theme_hash_ = t_hash;
    cached_max_width_ = clamped_w;
    cached_gfm_ = enable_gfm;
    valid_ = true;
    ++rebuild_count_;
    return cached_layout_;
}

void UiMarkdownLayoutCache::invalidate() noexcept {
    valid_ = false;
    cached_layout_ = MarkdownLayout{};
}

void render_markdown_to_frame(engine::sim::RenderFrameOutput& frame, const MarkdownLayout& layout, UiRect viewport,
                              u32 physical_width, u32 physical_height, u32 base_layer, f32 scroll_y) {
    if (physical_width == 0u || physical_height == 0u || viewport.w <= 0.0f || viewport.h <= 0.0f) return;
    const f32 inv_w = 1.0f / static_cast<f32>(physical_width);
    const f32 inv_h = 1.0f / static_cast<f32>(physical_height);

    for (const MarkdownLayoutQuad& q : layout.quads) {
        UiRect clipped{};
        if (!clip_rect(q.rect, viewport, scroll_y, clipped)) continue;
        frame.quads.push_back(engine::sim::RenderQuad2D{
            .x = clipped.x * inv_w,
            .y = clipped.y * inv_h,
            .w = clipped.w * inv_w,
            .h = clipped.h * inv_h,
            .rgba = q.rgba,
            .depth = 0.0f,
            .layer = base_layer,
        });
    }

    for (const MarkdownLayoutLabel& lbl : layout.labels) {
        const f32 py = viewport.y + lbl.y - scroll_y;
        if (py + lbl.font_size < viewport.y || py > viewport.y + viewport.h) continue;
        const f32 px = viewport.x + lbl.x;
        if (px > viewport.x + viewport.w) continue;
        frame.labels.push_back(engine::sim::RenderLabel{
            .x = px * inv_w,
            .y = py * inv_h,
            .height = lbl.font_size * inv_h,
            .text = lbl.text,
            .rgba = lbl.rgba,
            .layer = base_layer + 1u,
        });
    }
}

usize render_markdown_to_draw_list(ArenaUiDrawList& draw_list, const MarkdownLayout& layout, UiRect viewport,
                                   u32 base_layer, f32 scroll_y) noexcept {
    if (viewport.w <= 0.0f || viewport.h <= 0.0f) return 0u;
    usize emitted = 0u;
    for (const MarkdownLayoutQuad& q : layout.quads) {
        UiRect clipped{};
        if (!clip_rect(q.rect, viewport, scroll_y, clipped)) continue;
        if (!draw_list.push_quad(UiDrawQuad{.rect = clipped, .rgba = q.rgba, .layer = base_layer})) break;
        ++emitted;
    }
    return emitted;
}

} // namespace engine::client
