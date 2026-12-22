#include "codecs.hpp"
#include "markdown_internal.hpp"

#include <limits>
#include <memory>
#include <utility>

namespace core {

namespace {

using detail::MarkdownRenderState;

unsigned parser_flags(MarkdownFlavor flavor) noexcept {
    auto flags = static_cast<unsigned>(MD_FLAG_NOHTML);
    if (flavor == MarkdownFlavor::GitHub) flags |= static_cast<unsigned>(MD_DIALECT_GITHUB);
    return flags;
}

StrView static_block_open_tag(MD_BLOCKTYPE type) noexcept {
    switch (type) {
    case MD_BLOCK_QUOTE:
        return "<blockquote>\n";
    case MD_BLOCK_UL:
        return "<ul>\n";
    case MD_BLOCK_HR:
        return "<hr>\n";
    case MD_BLOCK_P:
        return "<p>";
    case MD_BLOCK_TABLE:
        return "<table>\n";
    case MD_BLOCK_THEAD:
        return "<thead>\n";
    case MD_BLOCK_TBODY:
        return "<tbody>\n";
    case MD_BLOCK_TR:
        return "<tr>\n";
    default:
        return {};
    }
}

struct BlockCloseSpec {
    StrView tag;
    u8 text_break = 0;
};

BlockCloseSpec static_block_close_spec(MD_BLOCKTYPE type) noexcept {
    switch (type) {
    case MD_BLOCK_QUOTE:
        return {"</blockquote>\n", 2u};
    case MD_BLOCK_UL:
        return {"</ul>\n", 2u};
    case MD_BLOCK_OL:
        return {"</ol>\n", 2u};
    case MD_BLOCK_LI:
        return {"</li>\n", 1u};
    case MD_BLOCK_HR:
    case MD_BLOCK_HTML:
        return {{}, 2u};
    case MD_BLOCK_CODE:
        return {"</code></pre>\n", 2u};
    case MD_BLOCK_P:
        return {"</p>\n", 2u};
    case MD_BLOCK_TABLE:
        return {"</table>\n", 2u};
    case MD_BLOCK_THEAD:
        return {"</thead>\n", 0u};
    case MD_BLOCK_TBODY:
        return {"</tbody>\n", 0u};
    case MD_BLOCK_TR:
        return {"</tr>\n", 1u};
    case MD_BLOCK_TH:
        return {"</th>\n", 1u};
    case MD_BLOCK_TD:
        return {"</td>\n", 1u};
    default:
        return {};
    }
}

StrView static_span_open_tag(MD_SPANTYPE type) noexcept {
    switch (type) {
    case MD_SPAN_EM:
        return "<em>";
    case MD_SPAN_STRONG:
        return "<strong>";
    case MD_SPAN_CODE:
    case MD_SPAN_LATEXMATH:
    case MD_SPAN_LATEXMATH_DISPLAY:
        return "<code>";
    case MD_SPAN_DEL:
        return "<del>";
    case MD_SPAN_U:
        return "<u>";
    default:
        return {};
    }
}

StrView static_span_close_tag(MD_SPANTYPE type) noexcept {
    switch (type) {
    case MD_SPAN_EM:
        return "</em>";
    case MD_SPAN_STRONG:
        return "</strong>";
    case MD_SPAN_CODE:
    case MD_SPAN_LATEXMATH:
    case MD_SPAN_LATEXMATH_DISPLAY:
        return "</code>";
    case MD_SPAN_DEL:
        return "</del>";
    case MD_SPAN_U:
        return "</u>";
    default:
        return {};
    }
}

int on_enter_block(MD_BLOCKTYPE type, void* detail_ptr, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;
    if (type != MD_BLOCK_DOC && !detail::enter_markdown_block_scope(st)) return 1;

    bool ok = true;
    if (const StrView tag = static_block_open_tag(type); !tag.empty()) {
        ok = detail::append_markdown_literal(st, st.doc.html, tag);
    } else if (type == MD_BLOCK_OL) {
        ok = detail::enter_markdown_ordered_list(st, static_cast<const MD_BLOCK_OL_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_LI) {
        ok = detail::enter_markdown_list_item(st, static_cast<const MD_BLOCK_LI_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_H) {
        ok = detail::enter_markdown_heading(st, static_cast<const MD_BLOCK_H_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_CODE) {
        ok = detail::enter_markdown_code_block(st, static_cast<const MD_BLOCK_CODE_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
        ok = detail::enter_markdown_table_cell(st, type, static_cast<const MD_BLOCK_TD_DETAIL*>(detail_ptr));
    }
    return ok && !st.failed ? 0 : 1;
}

int on_leave_block(MD_BLOCKTYPE type, void*, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;

    bool ok = true;
    if (type == MD_BLOCK_H) {
        ok = detail::leave_markdown_heading(st);
    } else {
        const BlockCloseSpec spec = static_block_close_spec(type);
        if (!spec.tag.empty()) ok = detail::append_markdown_literal(st, st.doc.html, spec.tag);
        if (spec.text_break > 0u) detail::request_markdown_text_break(st, spec.text_break);
    }

    if (type != MD_BLOCK_DOC && st.depth > 0u) --st.depth;
    return ok && !st.failed ? 0 : 1;
}

int on_enter_span(MD_SPANTYPE type, void* detail_ptr, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;
    if (!detail::enter_markdown_span_scope(st)) return 1;

    bool ok = true;
    if (type == MD_SPAN_A) {
        ok = detail::enter_markdown_link(st, static_cast<const MD_SPAN_A_DETAIL*>(detail_ptr));
    } else if (type == MD_SPAN_IMG) {
        ok = detail::enter_markdown_image(st, static_cast<const MD_SPAN_IMG_DETAIL*>(detail_ptr));
    } else if (st.images.empty()) {
        if (const StrView tag = static_span_open_tag(type); !tag.empty()) {
            ok = detail::append_markdown_literal(st, st.doc.html, tag);
        }
    }
    return ok && !st.failed ? 0 : 1;
}

int on_leave_span(MD_SPANTYPE type, void*, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;

    bool ok = true;
    if (type == MD_SPAN_A) {
        ok = detail::leave_markdown_link(st);
    } else if (type == MD_SPAN_IMG) {
        ok = detail::leave_markdown_image(st);
    } else if (st.images.empty()) {
        if (const StrView tag = static_span_close_tag(type); !tag.empty()) {
            ok = detail::append_markdown_literal(st, st.doc.html, tag);
        }
    }

    if (st.depth > 0u) --st.depth;
    return ok && !st.failed ? 0 : 1;
}

int on_text(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;

    const StrView view = text != nullptr && size > 0u ? StrView{text, static_cast<usize>(size)} : StrView{};
    bool ok = true;
    switch (type) {
    case MD_TEXT_NORMAL:
    case MD_TEXT_CODE:
    case MD_TEXT_HTML:
    case MD_TEXT_LATEXMATH:
        ok = detail::append_markdown_text_run(st, view);
        break;
    case MD_TEXT_NULLCHAR:
        ok = detail::append_markdown_text_run(st, detail::kMarkdownReplacementView);
        break;
    case MD_TEXT_ENTITY: {
        const Str decoded = detail::decode_markdown_entity(view);
        ok = detail::append_markdown_text_run(st, decoded);
        break;
    }
    case MD_TEXT_BR:
        ok = detail::append_markdown_line_break(st, true);
        break;
    case MD_TEXT_SOFTBR:
        ok = detail::append_markdown_line_break(st, false);
        break;
    }
    return ok && !st.failed ? 0 : 1;
}

} // namespace

Expected<MarkdownDocument, AssetError> parse_markdown(ByteSpan utf8, const MarkdownOptions& options) {
    if (utf8.size() > options.max_input_bytes) return std::unexpected(AssetError::DecodeFailed);
    if (utf8.size() > static_cast<usize>(std::numeric_limits<MD_SIZE>::max())) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    if (!detail::valid_markdown_utf8(utf8)) return std::unexpected(AssetError::DecodeFailed);

    const auto* data = reinterpret_cast<const u8*>(utf8.data());
    usize size = utf8.size();
    if (size >= 3u && data[0] == 0xEFu && data[1] == 0xBBu && data[2] == 0xBFu) {
        data += 3;
        size -= 3u;
    }

    MarkdownRenderState state{options};
    MD_PARSER parser{};
    parser.flags = parser_flags(options.flavor);
    parser.enter_block = &on_enter_block;
    parser.leave_block = &on_leave_block;
    parser.enter_span = &on_enter_span;
    parser.leave_span = &on_leave_span;
    parser.text = &on_text;

    const MD_CHAR* input = size == 0u ? "" : reinterpret_cast<const MD_CHAR*>(data);
    const int result = md_parse(input, static_cast<MD_SIZE>(size), &parser, &state);
    if (result != 0 || state.failed) return std::unexpected(AssetError::DecodeFailed);
    return std::move(state.doc);
}

namespace detail {

Expected<AssetPayload, AssetError> decode_markdown(StrID format, ByteSpan raw, const MarkdownOptions& options) {
    auto parsed = parse_markdown(raw, options);
    if (!parsed) return std::unexpected(parsed.error());
    AssetPayload out{};
    out.format = format;
    out.custom = std::make_shared<const MarkdownDocument>(std::move(*parsed));
    return out;
}

} // namespace detail

} // namespace core
