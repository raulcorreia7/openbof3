#include "../format/codecs.hpp"
#include "markdown_internal.hpp"

#include <array>
#include <limits>
#include <memory>
#include <utility>

namespace core {

namespace {

using detail::MarkdownRenderState;

unsigned ParserFlags(MarkdownFlavor flavor) noexcept {
    auto flags = static_cast<unsigned>(MD_FLAG_NOHTML);
    if (flavor == MarkdownFlavor::GitHub) flags |= static_cast<unsigned>(MD_DIALECT_GITHUB);
    return flags;
}

StrView StaticBlockOpenTag(MD_BLOCKTYPE type) noexcept {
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

BlockCloseSpec StaticBlockCloseSpec(MD_BLOCKTYPE type) noexcept {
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

StrView StaticSpanOpenTag(MD_SPANTYPE type) noexcept {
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

StrView StaticSpanCloseTag(MD_SPANTYPE type) noexcept {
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

int OnEnterBlock(MD_BLOCKTYPE type, void* detail_ptr, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;
    if (type != MD_BLOCK_DOC && !detail::EnterMarkdownBlockScope(st)) return 1;

    bool ok = true;
    if (const StrView tag = StaticBlockOpenTag(type); !tag.empty()) {
        ok = detail::AppendMarkdownLiteral(st, st.doc.html, tag);
    } else if (type == MD_BLOCK_OL) {
        ok = detail::EnterMarkdownOrderedList(st, static_cast<const MD_BLOCK_OL_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_LI) {
        ok = detail::EnterMarkdownListItem(st, static_cast<const MD_BLOCK_LI_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_H) {
        ok = detail::EnterMarkdownHeading(st, static_cast<const MD_BLOCK_H_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_CODE) {
        ok = detail::EnterMarkdownCodeBlock(st, static_cast<const MD_BLOCK_CODE_DETAIL*>(detail_ptr));
    } else if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
        ok = detail::EnterMarkdownTableCell(st, type, static_cast<const MD_BLOCK_TD_DETAIL*>(detail_ptr));
    }
    return ok && !st.failed ? 0 : 1;
}

int OnLeaveBlock(MD_BLOCKTYPE type, void*, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;

    bool ok = true;
    if (type == MD_BLOCK_H) {
        ok = detail::LeaveMarkdownHeading(st);
    } else {
        const BlockCloseSpec spec = StaticBlockCloseSpec(type);
        if (!spec.tag.empty()) ok = detail::AppendMarkdownLiteral(st, st.doc.html, spec.tag);
        if (spec.text_break > 0u) detail::RequestMarkdownTextBreak(st, spec.text_break);
    }

    if (type != MD_BLOCK_DOC && st.depth > 0u) --st.depth;
    return ok && !st.failed ? 0 : 1;
}

int OnEnterSpan(MD_SPANTYPE type, void* detail_ptr, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;
    if (!detail::EnterMarkdownSpanScope(st)) return 1;

    bool ok = true;
    if (type == MD_SPAN_A) {
        ok = detail::EnterMarkdownLink(st, static_cast<const MD_SPAN_A_DETAIL*>(detail_ptr));
    } else if (type == MD_SPAN_IMG) {
        ok = detail::EnterMarkdownImage(st, static_cast<const MD_SPAN_IMG_DETAIL*>(detail_ptr));
    } else if (st.images.empty()) {
        if (const StrView tag = StaticSpanOpenTag(type); !tag.empty()) {
            ok = detail::AppendMarkdownLiteral(st, st.doc.html, tag);
        }
    }
    return ok && !st.failed ? 0 : 1;
}

int OnLeaveSpan(MD_SPANTYPE type, void*, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;

    bool ok = true;
    if (type == MD_SPAN_A) {
        ok = detail::LeaveMarkdownLink(st);
    } else if (type == MD_SPAN_IMG) {
        ok = detail::LeaveMarkdownImage(st);
    } else if (st.images.empty()) {
        if (const StrView tag = StaticSpanCloseTag(type); !tag.empty()) {
            ok = detail::AppendMarkdownLiteral(st, st.doc.html, tag);
        }
    }

    if (st.depth > 0u) --st.depth;
    return ok && !st.failed ? 0 : 1;
}

int OnText(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
    auto& st = *static_cast<MarkdownRenderState*>(userdata);
    if (st.failed) return 1;

    const StrView view = text != nullptr && size > 0u ? StrView{text, static_cast<usize>(size)} : StrView{};
    bool ok = true;
    switch (type) {
    case MD_TEXT_NORMAL:
    case MD_TEXT_CODE:
    case MD_TEXT_HTML:
    case MD_TEXT_LATEXMATH:
        ok = detail::AppendMarkdownTextRun(st, view);
        break;
    case MD_TEXT_NULLCHAR:
        ok = detail::AppendMarkdownTextRun(st, detail::kMarkdownReplacementView);
        break;
    case MD_TEXT_ENTITY: {
        const Str decoded = detail::DecodeMarkdownEntity(view);
        ok = detail::AppendMarkdownTextRun(st, decoded);
        break;
    }
    case MD_TEXT_BR:
        ok = detail::AppendMarkdownLineBreak(st, true);
        break;
    case MD_TEXT_SOFTBR:
        ok = detail::AppendMarkdownLineBreak(st, false);
        break;
    }
    return ok && !st.failed ? 0 : 1;
}

} // namespace

Expected<MarkdownDocument, AssetError> ParseMarkdown(ByteSpan utf8, const MarkdownOptions& options) {
    if (utf8.size() > options.max_input_bytes) return std::unexpected(AssetError::DecodeFailed);
    if (utf8.size() > static_cast<usize>(std::numeric_limits<MD_SIZE>::max())) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    if (!detail::ValidMarkdownUtf8(utf8)) return std::unexpected(AssetError::DecodeFailed);

    constexpr std::array<u8, 3> kUtf8Bom{0xEFu, 0xBBu, 0xBFu};
    const auto* data = reinterpret_cast<const u8*>(utf8.data());
    usize size = utf8.size();
    if (size >= kUtf8Bom.size() && data[0] == kUtf8Bom[0] && data[1] == kUtf8Bom[1] && data[2] == kUtf8Bom[2]) {
        data += kUtf8Bom.size();
        size -= kUtf8Bom.size();
    }

    MarkdownRenderState state{options};
    MD_PARSER parser{};
    parser.flags = ParserFlags(options.flavor);
    parser.enter_block = &OnEnterBlock;
    parser.leave_block = &OnLeaveBlock;
    parser.enter_span = &OnEnterSpan;
    parser.leave_span = &OnLeaveSpan;
    parser.text = &OnText;

    const MD_CHAR* input = size == 0u ? "" : reinterpret_cast<const MD_CHAR*>(data);
    const int result = md_parse(input, static_cast<MD_SIZE>(size), &parser, &state);
    if (result != 0 || state.failed) return std::unexpected(AssetError::DecodeFailed);
    return std::move(state.doc);
}

} // namespace core

namespace core::detail {

Expected<AssetPayload, AssetError> DecodeMarkdown(StrID format, ByteSpan raw, const MarkdownOptions& options) {
    auto parsed = ParseMarkdown(raw, options);
    if (!parsed) return std::unexpected(parsed.error());
    AssetPayload out{};
    out.format = format;
    out.custom = std::make_shared<const MarkdownDocument>(std::move(*parsed));
    return out;
}

} // namespace core::detail

namespace core {} // namespace core
