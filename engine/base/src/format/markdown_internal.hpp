#pragma once

#include <engine/base/format_adapters.hpp>

#include <md4c.h>
#include <vector>

namespace core::detail {

inline constexpr StrView kMarkdownReplacementView{"\xEF\xBF\xBD"};

struct MarkdownActiveLink {
    Str url;
    Str title;
    bool safe = false;
    bool emitted = false;
    Str label;
};

struct MarkdownActiveImage {
    Str src;
    Str title;
    bool safe = false;
    bool emitted = false;
    Str alt;
};

struct MarkdownRenderState {
    explicit MarkdownRenderState(const MarkdownOptions& opts) : options(opts) {}

    const MarkdownOptions& options;
    MarkdownDocument doc;
    usize budget_used = 0;
    usize blocks = 0;
    usize spans = 0;
    usize depth = 0;
    u8 pending_text_break = 0;
    bool text_started = false;
    bool failed = false;

    bool in_heading = false;
    u8 heading_level = 0;
    Str heading_text;

    std::vector<MarkdownActiveLink> links;
    std::vector<MarkdownActiveImage> images;
};

[[nodiscard]] bool valid_markdown_utf8(ByteSpan raw) noexcept;
[[nodiscard]] Str decode_markdown_entity(StrView entity);
[[nodiscard]] Str decode_markdown_attribute(const MD_ATTRIBUTE& attr);
[[nodiscard]] bool is_safe_markdown_url(StrView url) noexcept;
void trim_ascii_in_place(Str& value);

[[nodiscard]] bool append_markdown_literal(MarkdownRenderState& st, Str& out, StrView value);
[[nodiscard]] bool append_markdown_text_run(MarkdownRenderState& st, StrView value);
[[nodiscard]] bool append_markdown_line_break(MarkdownRenderState& st, bool hard);
void request_markdown_text_break(MarkdownRenderState& st, u8 count) noexcept;

[[nodiscard]] bool enter_markdown_block_scope(MarkdownRenderState& st);
[[nodiscard]] bool enter_markdown_span_scope(MarkdownRenderState& st);
[[nodiscard]] bool enter_markdown_image(MarkdownRenderState& st, const MD_SPAN_IMG_DETAIL* detail);
[[nodiscard]] bool leave_markdown_image(MarkdownRenderState& st);
[[nodiscard]] bool enter_markdown_link(MarkdownRenderState& st, const MD_SPAN_A_DETAIL* detail);
[[nodiscard]] bool leave_markdown_link(MarkdownRenderState& st);
[[nodiscard]] bool enter_markdown_code_block(MarkdownRenderState& st, const MD_BLOCK_CODE_DETAIL* detail);
[[nodiscard]] bool enter_markdown_list_item(MarkdownRenderState& st, const MD_BLOCK_LI_DETAIL* detail);
[[nodiscard]] bool enter_markdown_table_cell(MarkdownRenderState& st, MD_BLOCKTYPE type,
                                             const MD_BLOCK_TD_DETAIL* detail);
[[nodiscard]] bool enter_markdown_ordered_list(MarkdownRenderState& st, const MD_BLOCK_OL_DETAIL* ol);
[[nodiscard]] bool enter_markdown_heading(MarkdownRenderState& st, const MD_BLOCK_H_DETAIL* h);
[[nodiscard]] bool leave_markdown_heading(MarkdownRenderState& st);

} // namespace core::detail
