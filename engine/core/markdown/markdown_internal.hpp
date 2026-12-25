#pragma once

#include <engine/core/format_adapters.hpp>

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

[[nodiscard]] bool ValidMarkdownUtf8(ByteSpan raw) noexcept;
[[nodiscard]] Str DecodeMarkdownEntity(StrView entity);
[[nodiscard]] Str DecodeMarkdownAttribute(const MD_ATTRIBUTE& attr);
[[nodiscard]] bool IsSafeMarkdownUrl(StrView url) noexcept;
void TrimAsciiInPlace(Str& value);

[[nodiscard]] bool AppendMarkdownLiteral(MarkdownRenderState& st, Str& out, StrView value);
[[nodiscard]] bool AppendMarkdownTextRun(MarkdownRenderState& st, StrView value);
[[nodiscard]] bool AppendMarkdownLineBreak(MarkdownRenderState& st, bool hard);
void RequestMarkdownTextBreak(MarkdownRenderState& st, u8 count) noexcept;

[[nodiscard]] bool EnterMarkdownBlockScope(MarkdownRenderState& st);
[[nodiscard]] bool EnterMarkdownSpanScope(MarkdownRenderState& st);
[[nodiscard]] bool EnterMarkdownImage(MarkdownRenderState& st, const MD_SPAN_IMG_DETAIL* detail);
[[nodiscard]] bool LeaveMarkdownImage(MarkdownRenderState& st);
[[nodiscard]] bool EnterMarkdownLink(MarkdownRenderState& st, const MD_SPAN_A_DETAIL* detail);
[[nodiscard]] bool LeaveMarkdownLink(MarkdownRenderState& st);
[[nodiscard]] bool EnterMarkdownCodeBlock(MarkdownRenderState& st, const MD_BLOCK_CODE_DETAIL* detail);
[[nodiscard]] bool EnterMarkdownListItem(MarkdownRenderState& st, const MD_BLOCK_LI_DETAIL* detail);
[[nodiscard]] bool EnterMarkdownTableCell(MarkdownRenderState& st, MD_BLOCKTYPE type, const MD_BLOCK_TD_DETAIL* detail);
[[nodiscard]] bool EnterMarkdownOrderedList(MarkdownRenderState& st, const MD_BLOCK_OL_DETAIL* ol);
[[nodiscard]] bool EnterMarkdownHeading(MarkdownRenderState& st, const MD_BLOCK_H_DETAIL* h);
[[nodiscard]] bool LeaveMarkdownHeading(MarkdownRenderState& st);

} // namespace core::detail
