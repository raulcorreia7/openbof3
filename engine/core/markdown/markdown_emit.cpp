#include "markdown_internal.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>
#include <utility>

namespace core::detail {

namespace {

bool ReserveOutput(MarkdownRenderState& st, usize bytes) noexcept {
    if (st.failed) return false;
    if (st.budget_used > st.options.max_output_bytes || bytes > st.options.max_output_bytes - st.budget_used) {
        st.failed = true;
        return false;
    }
    st.budget_used += bytes;
    return true;
}

bool AppendHtmlEscaped(MarkdownRenderState& st, Str& out, StrView input) {
    usize start = 0;
    for (usize i = 0; i < input.size(); ++i) {
        StrView replacement;
        switch (input[i]) {
        case '&':
            replacement = "&amp;";
            break;
        case '<':
            replacement = "&lt;";
            break;
        case '>':
            replacement = "&gt;";
            break;
        case '"':
            replacement = "&quot;";
            break;
        case '\0':
            replacement = kMarkdownReplacementView;
            break;
        default:
            continue;
        }
        if (i > start && !AppendMarkdownLiteral(st, out, input.substr(start, i - start))) return false;
        if (!AppendMarkdownLiteral(st, out, replacement)) return false;
        start = i + 1u;
    }
    return start >= input.size() || AppendMarkdownLiteral(st, out, input.substr(start));
}

bool AppendTitleAttr(MarkdownRenderState& st, StrView title) {
    if (title.empty()) return true;
    return AppendMarkdownLiteral(st, st.doc.html, " title=\"") && AppendHtmlEscaped(st, st.doc.html, title) &&
           AppendMarkdownLiteral(st, st.doc.html, "\"");
}

bool FlushPendingTextBreak(MarkdownRenderState& st) {
    if (st.pending_text_break == 0u) return true;
    if (!st.text_started) {
        st.pending_text_break = 0u;
        return true;
    }
    const usize desired = st.pending_text_break >= 2u ? 2u : 1u;
    usize existing = 0u;
    for (usize i = st.doc.text.size(); i > 0u && st.doc.text[i - 1u] == '\n' && existing < desired; --i) {
        ++existing;
    }
    if (existing < desired) {
        const StrView separator = desired - existing >= 2u ? "\n\n" : "\n";
        if (!AppendMarkdownLiteral(st, st.doc.text, separator)) return false;
    }
    st.pending_text_break = 0u;
    return true;
}

bool AppendPlain(MarkdownRenderState& st, StrView value) {
    if (value.empty()) return true;
    if (!FlushPendingTextBreak(st)) return false;
    if (!AppendMarkdownLiteral(st, st.doc.text, value)) return false;
    st.text_started = true;
    return true;
}

bool CaptureText(MarkdownRenderState& st, StrView value) {
    if (value.empty()) return true;
    if (st.in_heading && !AppendMarkdownLiteral(st, st.heading_text, value)) return false;
    for (auto& link : st.links) {
        if (!AppendMarkdownLiteral(st, link.label, value)) return false;
    }
    return st.images.empty() || AppendMarkdownLiteral(st, st.images.back().alt, value);
}

bool AppendDecimal(MarkdownRenderState& st, unsigned value) {
    constexpr usize kDecimalBufferBytes = 16u;
    char buffer[kDecimalBufferBytes];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{}) {
        st.failed = true;
        return false;
    }
    return AppendMarkdownLiteral(st, st.doc.html, StrView{buffer, static_cast<usize>(result.ptr - buffer)});
}

bool AppendLevelTag(MarkdownRenderState& st, StrView prefix, u8 level, StrView suffix) {
    const char digit = static_cast<char>('0' + level);
    return AppendMarkdownLiteral(st, st.doc.html, prefix) &&
           AppendMarkdownLiteral(st, st.doc.html, StrView{&digit, 1u}) &&
           AppendMarkdownLiteral(st, st.doc.html, suffix);
}

bool EnterScopedNode(MarkdownRenderState& st, usize& counter, usize limit) noexcept {
    if (counter >= limit || st.depth >= st.options.max_nesting) {
        st.failed = true;
        return false;
    }
    ++counter;
    ++st.depth;
    return true;
}

} // namespace

bool AppendMarkdownLiteral(MarkdownRenderState& st, Str& out, StrView value) {
    if (value.empty()) return true;
    if (!ReserveOutput(st, value.size())) return false;
    out.append(value.data(), value.size());
    return true;
}

void RequestMarkdownTextBreak(MarkdownRenderState& st, u8 count) noexcept {
    st.pending_text_break = std::max(count, st.pending_text_break);
}

bool AppendMarkdownTextRun(MarkdownRenderState& st, StrView value) {
    if (value.empty()) return true;
    return AppendHtmlEscaped(st, st.doc.html, value) && AppendPlain(st, value) && CaptureText(st, value);
}

bool AppendMarkdownLineBreak(MarkdownRenderState& st, bool hard) {
    StrView html_break = " ";
    if (st.images.empty()) {
        html_break = hard ? StrView{"<br>\n"} : StrView{"\n"};
    }
    return AppendMarkdownLiteral(st, st.doc.html, html_break) && AppendPlain(st, "\n") && CaptureText(st, " ");
}

bool EnterMarkdownBlockScope(MarkdownRenderState& st) {
    return EnterScopedNode(st, st.blocks, st.options.max_blocks);
}

bool EnterMarkdownSpanScope(MarkdownRenderState& st) {
    return EnterScopedNode(st, st.spans, st.options.max_spans);
}

bool EnterMarkdownImage(MarkdownRenderState& st, const MD_SPAN_IMG_DETAIL* detail) {
    MarkdownActiveImage image;
    if (detail != nullptr) {
        image.src = DecodeMarkdownAttribute(detail->src);
        image.title = DecodeMarkdownAttribute(detail->title);
        image.safe = IsSafeMarkdownUrl(image.src);
    }
    if (st.images.empty() && image.safe) {
        if (!ReserveOutput(st, image.src.size()) || !ReserveOutput(st, image.title.size())) return false;
        if (!AppendMarkdownLiteral(st, st.doc.html, "<img src=\"") || !AppendHtmlEscaped(st, st.doc.html, image.src) ||
            !AppendMarkdownLiteral(st, st.doc.html, "\" alt=\"")) {
            return false;
        }
        image.emitted = true;
    }
    st.images.push_back(std::move(image));
    return true;
}

bool LeaveMarkdownImage(MarkdownRenderState& st) {
    if (st.images.empty()) {
        st.failed = true;
        return false;
    }
    MarkdownActiveImage image = std::move(st.images.back());
    st.images.pop_back();
    if (!st.images.empty()) return AppendMarkdownLiteral(st, st.images.back().alt, image.alt);
    if (!image.emitted) return true;
    if (!AppendMarkdownLiteral(st, st.doc.html, "\"") || !AppendTitleAttr(st, image.title) ||
        !AppendMarkdownLiteral(st, st.doc.html, ">")) {
        return false;
    }
    TrimAsciiInPlace(image.alt);
    st.doc.images.push_back(MarkdownLink{std::move(image.alt), std::move(image.src), std::move(image.title)});
    return true;
}

bool EnterMarkdownLink(MarkdownRenderState& st, const MD_SPAN_A_DETAIL* detail) {
    MarkdownActiveLink link;
    if (detail != nullptr) {
        link.url = DecodeMarkdownAttribute(detail->href);
        link.title = DecodeMarkdownAttribute(detail->title);
        link.safe = IsSafeMarkdownUrl(link.url);
    }
    link.emitted = link.safe && st.images.empty();
    if (link.emitted) {
        if (!ReserveOutput(st, link.url.size()) || !ReserveOutput(st, link.title.size())) return false;
        if (!AppendMarkdownLiteral(st, st.doc.html, "<a href=\"") || !AppendHtmlEscaped(st, st.doc.html, link.url) ||
            !AppendMarkdownLiteral(st, st.doc.html, "\"") || !AppendTitleAttr(st, link.title) ||
            !AppendMarkdownLiteral(st, st.doc.html, ">")) {
            return false;
        }
    }
    st.links.push_back(std::move(link));
    return true;
}

bool LeaveMarkdownLink(MarkdownRenderState& st) {
    if (st.links.empty()) {
        st.failed = true;
        return false;
    }
    MarkdownActiveLink link = std::move(st.links.back());
    st.links.pop_back();
    if (!link.emitted) return true;
    if (!AppendMarkdownLiteral(st, st.doc.html, "</a>")) return false;
    TrimAsciiInPlace(link.label);
    st.doc.links.push_back(MarkdownLink{std::move(link.label), std::move(link.url), std::move(link.title)});
    return true;
}

bool EnterMarkdownCodeBlock(MarkdownRenderState& st, const MD_BLOCK_CODE_DETAIL* detail) {
    if (!AppendMarkdownLiteral(st, st.doc.html, "<pre><code")) return false;
    if (detail != nullptr && detail->lang.text != nullptr && detail->lang.size > 0u) {
        const Str lang = DecodeMarkdownAttribute(detail->lang);
        if (!lang.empty() &&
            (!AppendMarkdownLiteral(st, st.doc.html, " class=\"language-") ||
             !AppendHtmlEscaped(st, st.doc.html, lang) || !AppendMarkdownLiteral(st, st.doc.html, "\""))) {
            return false;
        }
    }
    return AppendMarkdownLiteral(st, st.doc.html, ">");
}

bool EnterMarkdownListItem(MarkdownRenderState& st, const MD_BLOCK_LI_DETAIL* detail) {
    const bool task = detail != nullptr && detail->is_task != 0;
    const bool checked = task && (detail->task_mark == 'x' || detail->task_mark == 'X');
    if (!task) return AppendMarkdownLiteral(st, st.doc.html, "<li>");
    if (!AppendMarkdownLiteral(st, st.doc.html,
                               "<li class=\"task-list-item\"><input type=\"checkbox\" "
                               "class=\"task-list-item-checkbox\" disabled")) {
        return false;
    }
    if (checked && !AppendMarkdownLiteral(st, st.doc.html, " checked")) return false;
    if (!AppendMarkdownLiteral(st, st.doc.html, ">")) return false;
    RequestMarkdownTextBreak(st, 1u);
    return AppendPlain(st, checked ? StrView{"[x] "} : StrView{"[ ] "});
}

bool EnterMarkdownTableCell(MarkdownRenderState& st, MD_BLOCKTYPE type, const MD_BLOCK_TD_DETAIL* detail) {
    if (!AppendMarkdownLiteral(st, st.doc.html, type == MD_BLOCK_TH ? "<th" : "<td")) return false;
    if (detail != nullptr) {
        StrView align;
        if (detail->align == MD_ALIGN_LEFT) align = " align=\"left\"";
        if (detail->align == MD_ALIGN_CENTER) align = " align=\"center\"";
        if (detail->align == MD_ALIGN_RIGHT) align = " align=\"right\"";
        if (!align.empty() && !AppendMarkdownLiteral(st, st.doc.html, align)) return false;
    }
    return AppendMarkdownLiteral(st, st.doc.html, ">");
}

bool EnterMarkdownOrderedList(MarkdownRenderState& st, const MD_BLOCK_OL_DETAIL* ol) {
    if (ol == nullptr || ol->start == 1u) return AppendMarkdownLiteral(st, st.doc.html, "<ol>\n");
    return AppendMarkdownLiteral(st, st.doc.html, "<ol start=\"") && AppendDecimal(st, ol->start) &&
           AppendMarkdownLiteral(st, st.doc.html, "\">\n");
}

bool EnterMarkdownHeading(MarkdownRenderState& st, const MD_BLOCK_H_DETAIL* h) {
    const u32 raw_level = h != nullptr ? h->level : 1u;
    const u8 level = static_cast<u8>(std::clamp(raw_level, 1u, 6u));
    st.in_heading = true;
    st.heading_level = level;
    st.heading_text.clear();
    return AppendLevelTag(st, "<h", level, ">");
}

bool LeaveMarkdownHeading(MarkdownRenderState& st) {
    if (!st.in_heading) return true;
    if (!AppendLevelTag(st, "</h", st.heading_level, ">\n")) return false;
    TrimAsciiInPlace(st.heading_text);
    st.doc.headings.push_back(MarkdownHeading{st.heading_level, std::move(st.heading_text)});
    st.heading_text.clear();
    st.in_heading = false;
    st.heading_level = 0u;
    RequestMarkdownTextBreak(st, 2u);
    return true;
}

} // namespace core::detail
