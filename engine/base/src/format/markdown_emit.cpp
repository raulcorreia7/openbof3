#include "markdown_internal.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>
#include <utility>

namespace core::detail {

namespace {

bool reserve_output(MarkdownRenderState& st, usize bytes) noexcept {
    if (st.failed) return false;
    if (st.budget_used > st.options.max_output_bytes || bytes > st.options.max_output_bytes - st.budget_used) {
        st.failed = true;
        return false;
    }
    st.budget_used += bytes;
    return true;
}

bool append_html_escaped(MarkdownRenderState& st, Str& out, StrView input) {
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
        if (i > start && !append_markdown_literal(st, out, input.substr(start, i - start))) return false;
        if (!append_markdown_literal(st, out, replacement)) return false;
        start = i + 1u;
    }
    return start >= input.size() || append_markdown_literal(st, out, input.substr(start));
}

bool append_title_attr(MarkdownRenderState& st, StrView title) {
    if (title.empty()) return true;
    return append_markdown_literal(st, st.doc.html, " title=\"") && append_html_escaped(st, st.doc.html, title) &&
           append_markdown_literal(st, st.doc.html, "\"");
}

bool flush_pending_text_break(MarkdownRenderState& st) {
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
        if (!append_markdown_literal(st, st.doc.text, separator)) return false;
    }
    st.pending_text_break = 0u;
    return true;
}

bool append_plain(MarkdownRenderState& st, StrView value) {
    if (value.empty()) return true;
    if (!flush_pending_text_break(st)) return false;
    if (!append_markdown_literal(st, st.doc.text, value)) return false;
    st.text_started = true;
    return true;
}

bool capture_text(MarkdownRenderState& st, StrView value) {
    if (value.empty()) return true;
    if (st.in_heading && !append_markdown_literal(st, st.heading_text, value)) return false;
    for (auto& link : st.links) {
        if (!append_markdown_literal(st, link.label, value)) return false;
    }
    return st.images.empty() || append_markdown_literal(st, st.images.back().alt, value);
}

bool append_decimal(MarkdownRenderState& st, unsigned value) {
    char buffer[16];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{}) {
        st.failed = true;
        return false;
    }
    return append_markdown_literal(st, st.doc.html, StrView{buffer, static_cast<usize>(result.ptr - buffer)});
}

bool append_level_tag(MarkdownRenderState& st, StrView prefix, u8 level, StrView suffix) {
    const char digit = static_cast<char>('0' + level);
    return append_markdown_literal(st, st.doc.html, prefix) &&
           append_markdown_literal(st, st.doc.html, StrView{&digit, 1u}) &&
           append_markdown_literal(st, st.doc.html, suffix);
}

bool enter_scoped_node(MarkdownRenderState& st, usize& counter, usize limit) noexcept {
    if (counter >= limit || st.depth >= st.options.max_nesting) {
        st.failed = true;
        return false;
    }
    ++counter;
    ++st.depth;
    return true;
}

} // namespace

bool append_markdown_literal(MarkdownRenderState& st, Str& out, StrView value) {
    if (value.empty()) return true;
    if (!reserve_output(st, value.size())) return false;
    out.append(value.data(), value.size());
    return true;
}

void request_markdown_text_break(MarkdownRenderState& st, u8 count) noexcept {
    st.pending_text_break = std::max(count, st.pending_text_break);
}

bool append_markdown_text_run(MarkdownRenderState& st, StrView value) {
    if (value.empty()) return true;
    return append_html_escaped(st, st.doc.html, value) && append_plain(st, value) && capture_text(st, value);
}

bool append_markdown_line_break(MarkdownRenderState& st, bool hard) {
    StrView html_break = " ";
    if (st.images.empty()) {
        html_break = hard ? StrView{"<br>\n"} : StrView{"\n"};
    }
    return append_markdown_literal(st, st.doc.html, html_break) && append_plain(st, "\n") && capture_text(st, " ");
}

bool enter_markdown_block_scope(MarkdownRenderState& st) {
    return enter_scoped_node(st, st.blocks, st.options.max_blocks);
}

bool enter_markdown_span_scope(MarkdownRenderState& st) {
    return enter_scoped_node(st, st.spans, st.options.max_spans);
}

bool enter_markdown_image(MarkdownRenderState& st, const MD_SPAN_IMG_DETAIL* detail) {
    MarkdownActiveImage image;
    if (detail != nullptr) {
        image.src = decode_markdown_attribute(detail->src);
        image.title = decode_markdown_attribute(detail->title);
        image.safe = is_safe_markdown_url(image.src);
    }
    if (st.images.empty() && image.safe) {
        if (!reserve_output(st, image.src.size()) || !reserve_output(st, image.title.size())) return false;
        if (!append_markdown_literal(st, st.doc.html, "<img src=\"") ||
            !append_html_escaped(st, st.doc.html, image.src) ||
            !append_markdown_literal(st, st.doc.html, "\" alt=\"")) {
            return false;
        }
        image.emitted = true;
    }
    st.images.push_back(std::move(image));
    return true;
}

bool leave_markdown_image(MarkdownRenderState& st) {
    if (st.images.empty()) {
        st.failed = true;
        return false;
    }
    MarkdownActiveImage image = std::move(st.images.back());
    st.images.pop_back();
    if (!st.images.empty()) return append_markdown_literal(st, st.images.back().alt, image.alt);
    if (!image.emitted) return true;
    if (!append_markdown_literal(st, st.doc.html, "\"") || !append_title_attr(st, image.title) ||
        !append_markdown_literal(st, st.doc.html, ">")) {
        return false;
    }
    trim_ascii_in_place(image.alt);
    st.doc.images.push_back(MarkdownLink{std::move(image.alt), std::move(image.src), std::move(image.title)});
    return true;
}

bool enter_markdown_link(MarkdownRenderState& st, const MD_SPAN_A_DETAIL* detail) {
    MarkdownActiveLink link;
    if (detail != nullptr) {
        link.url = decode_markdown_attribute(detail->href);
        link.title = decode_markdown_attribute(detail->title);
        link.safe = is_safe_markdown_url(link.url);
    }
    link.emitted = link.safe && st.images.empty();
    if (link.emitted) {
        if (!reserve_output(st, link.url.size()) || !reserve_output(st, link.title.size())) return false;
        if (!append_markdown_literal(st, st.doc.html, "<a href=\"") ||
            !append_html_escaped(st, st.doc.html, link.url) || !append_markdown_literal(st, st.doc.html, "\"") ||
            !append_title_attr(st, link.title) || !append_markdown_literal(st, st.doc.html, ">")) {
            return false;
        }
    }
    st.links.push_back(std::move(link));
    return true;
}

bool leave_markdown_link(MarkdownRenderState& st) {
    if (st.links.empty()) {
        st.failed = true;
        return false;
    }
    MarkdownActiveLink link = std::move(st.links.back());
    st.links.pop_back();
    if (!link.emitted) return true;
    if (!append_markdown_literal(st, st.doc.html, "</a>")) return false;
    trim_ascii_in_place(link.label);
    st.doc.links.push_back(MarkdownLink{std::move(link.label), std::move(link.url), std::move(link.title)});
    return true;
}

bool enter_markdown_code_block(MarkdownRenderState& st, const MD_BLOCK_CODE_DETAIL* detail) {
    if (!append_markdown_literal(st, st.doc.html, "<pre><code")) return false;
    if (detail != nullptr && detail->lang.text != nullptr && detail->lang.size > 0u) {
        const Str lang = decode_markdown_attribute(detail->lang);
        if (!lang.empty() &&
            (!append_markdown_literal(st, st.doc.html, " class=\"language-") ||
             !append_html_escaped(st, st.doc.html, lang) || !append_markdown_literal(st, st.doc.html, "\""))) {
            return false;
        }
    }
    return append_markdown_literal(st, st.doc.html, ">");
}

bool enter_markdown_list_item(MarkdownRenderState& st, const MD_BLOCK_LI_DETAIL* detail) {
    const bool task = detail != nullptr && detail->is_task != 0;
    const bool checked = task && (detail->task_mark == 'x' || detail->task_mark == 'X');
    if (!task) return append_markdown_literal(st, st.doc.html, "<li>");
    if (!append_markdown_literal(st, st.doc.html,
                                 "<li class=\"task-list-item\"><input type=\"checkbox\" "
                                 "class=\"task-list-item-checkbox\" disabled")) {
        return false;
    }
    if (checked && !append_markdown_literal(st, st.doc.html, " checked")) return false;
    if (!append_markdown_literal(st, st.doc.html, ">")) return false;
    request_markdown_text_break(st, 1u);
    return append_plain(st, checked ? StrView{"[x] "} : StrView{"[ ] "});
}

bool enter_markdown_table_cell(MarkdownRenderState& st, MD_BLOCKTYPE type, const MD_BLOCK_TD_DETAIL* detail) {
    if (!append_markdown_literal(st, st.doc.html, type == MD_BLOCK_TH ? "<th" : "<td")) return false;
    if (detail != nullptr) {
        StrView align;
        if (detail->align == MD_ALIGN_LEFT) align = " align=\"left\"";
        if (detail->align == MD_ALIGN_CENTER) align = " align=\"center\"";
        if (detail->align == MD_ALIGN_RIGHT) align = " align=\"right\"";
        if (!align.empty() && !append_markdown_literal(st, st.doc.html, align)) return false;
    }
    return append_markdown_literal(st, st.doc.html, ">");
}

bool enter_markdown_ordered_list(MarkdownRenderState& st, const MD_BLOCK_OL_DETAIL* ol) {
    if (ol == nullptr || ol->start == 1u) return append_markdown_literal(st, st.doc.html, "<ol>\n");
    return append_markdown_literal(st, st.doc.html, "<ol start=\"") && append_decimal(st, ol->start) &&
           append_markdown_literal(st, st.doc.html, "\">\n");
}

bool enter_markdown_heading(MarkdownRenderState& st, const MD_BLOCK_H_DETAIL* h) {
    const u32 raw_level = h != nullptr ? h->level : 1u;
    const u8 level = static_cast<u8>(std::clamp(raw_level, 1u, 6u));
    st.in_heading = true;
    st.heading_level = level;
    st.heading_text.clear();
    return append_level_tag(st, "<h", level, ">");
}

bool leave_markdown_heading(MarkdownRenderState& st) {
    if (!st.in_heading) return true;
    if (!append_level_tag(st, "</h", st.heading_level, ">\n")) return false;
    trim_ascii_in_place(st.heading_text);
    st.doc.headings.push_back(MarkdownHeading{st.heading_level, std::move(st.heading_text)});
    st.heading_text.clear();
    st.in_heading = false;
    st.heading_level = 0u;
    request_markdown_text_break(st, 2u);
    return true;
}

} // namespace core::detail
