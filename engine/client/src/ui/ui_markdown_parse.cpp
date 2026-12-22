#include "ui_markdown_internal.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace client {

namespace {

// Explicit portable flags matching md4c 0.5.3+ (avoids 0.6.0 MD_DIALECT_GITHUB additions).
constexpr unsigned kPortableGfmFlags =
    MD_FLAG_PERMISSIVEAUTOLINKS | MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS | MD_FLAG_NOHTML;
constexpr unsigned kPortableCommonMarkFlags = MD_FLAG_NOHTML;

struct ListFrame {
    bool ordered = false;
    u32 next_index = 1u;
};

struct ParseState {
    UIMarkdownDocument doc;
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
        return style_stack.empty() ? u8{kMdStyleNone} : style_stack.back();
    }
    [[nodiscard]] StrView current_link() const noexcept {
        return link_stack.empty() ? StrView{} : StrView{link_stack.back()};
    }

    [[nodiscard]] std::vector<MarkdownInlineRun>* active_runs() noexcept {
        if (doc.blocks.empty()) return nullptr;
        MarkdownBlock& blk = doc.blocks.back();
        if (blk.kind == MarkdownBlockKind::Table && in_table_cell && !blk.table_rows.empty()) {
            MarkdownTableRow& row = blk.table_rows.back();
            return row.cells.empty() ? nullptr : &row.cells.back().runs;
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

void enter_list_block(ParseState& st, MD_BLOCKTYPE type, void* detail_ptr) {
    ListFrame frame{};
    if (type == MD_BLOCK_OL) {
        const auto* ol = static_cast<const MD_BLOCK_OL_DETAIL*>(detail_ptr);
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

bool enter_list_item_block(ParseState& st, void* detail_ptr, MarkdownBlock& blk) {
    const auto* li = static_cast<const MD_BLOCK_LI_DETAIL*>(detail_ptr);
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

bool enter_content_block(ParseState& st, MD_BLOCKTYPE type, void* detail_ptr) {
    MarkdownBlock blk{};
    blk.indent_depth = static_cast<u8>(st.quote_depth + st.lists.size());
    switch (type) {
    case MD_BLOCK_H: {
        const auto* h = static_cast<const MD_BLOCK_H_DETAIL*>(detail_ptr);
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
        return enter_list_item_block(st, detail_ptr, blk);
    default:
        return true;
    }
}

int on_enter_block(MD_BLOCKTYPE type, void* detail_ptr, void* userdata) {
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
        enter_list_block(st, type, detail_ptr);
        return 0;
    }
    if (type == MD_BLOCK_TABLE || type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY || type == MD_BLOCK_TR ||
        type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
        return enter_table_block(st, type) ? 0 : 1;
    }
    return enter_content_block(st, type, detail_ptr) ? 0 : 1;
}

int on_leave_block(MD_BLOCKTYPE type, void*, void* userdata) {
    auto& st = *static_cast<ParseState*>(userdata);
    if (st.depth > 0u) --st.depth;
    if (type == MD_BLOCK_QUOTE && st.quote_depth > 0u)
        --st.quote_depth;
    else if ((type == MD_BLOCK_UL || type == MD_BLOCK_OL) && !st.lists.empty())
        st.lists.pop_back();
    else if (type == MD_BLOCK_TH || type == MD_BLOCK_TD)
        st.in_table_cell = false;
    else if (type == MD_BLOCK_CODE)
        st.in_code_block = false;
    else if (type == MD_BLOCK_THEAD)
        st.in_table_header = false;
    return 0;
}

int on_enter_span(MD_SPANTYPE type, void* detail_ptr, void* userdata) {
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
        const auto* a = static_cast<const MD_SPAN_A_DETAIL*>(detail_ptr);
        const Str safe = a != nullptr ? detail::sanitize_markdown_url(detail::extract_md_attr(a->href)) : Str{};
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
    if (type == MD_SPAN_IMG)
        st.append_text("]");
    else if (type == MD_SPAN_A && !st.link_stack.empty())
        st.link_stack.pop_back();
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
        st.append_text(detail::decode_markdown_entity(view));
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

} // namespace

Expected<UIMarkdownDocument, Str> parse_ui_markdown(StrView utf8, bool enable_gfm) {
    if (utf8.size() > kMaxMarkdownBytes) return std::unexpected(Str{"markdown input exceeds 1 MiB limit"});
    if (utf8.size() > static_cast<usize>(std::numeric_limits<MD_SIZE>::max())) {
        return std::unexpected(Str{"markdown input exceeds parser size limit"});
    }

    ParseState st{};
    st.doc.source_bytes = utf8.size();
    st.doc.gfm_enabled = enable_gfm;
    st.doc.content_hash = core::hash_str64(utf8);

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

} // namespace client
