#include <engine/core/format_adapters.hpp>

#include "codecs.hpp"

extern "C" {
#include <entity.h>
}
#include <algorithm>
#include <charconv>
#include <limits>
#include <md4c.h>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

namespace engine::core {

namespace {

constexpr StrView kReplacementView{"\xEF\xBF\xBD"};

constexpr bool is_ascii_ws(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

constexpr bool is_ascii_alpha(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

constexpr bool is_ascii_digit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

constexpr bool is_ascii_alnum(char ch) noexcept {
    return is_ascii_alpha(ch) || is_ascii_digit(ch);
}

bool valid_utf8(ByteSpan raw) noexcept {
    if (raw.empty()) return true;
    const auto* data = reinterpret_cast<const u8*>(raw.data());
    const usize size = raw.size();
    usize i = 0;
    while (i < size) {
        const u8 lead = data[i];
        if (lead < 0x80u) {
            ++i;
            continue;
        }

        usize extra = 0;
        u32 codepoint = 0;
        if (lead >= 0xC2u && lead <= 0xDFu) {
            extra = 1;
            codepoint = static_cast<u32>(lead & 0x1Fu);
        } else if (lead >= 0xE0u && lead <= 0xEFu) {
            extra = 2;
            codepoint = static_cast<u32>(lead & 0x0Fu);
        } else if (lead >= 0xF0u && lead <= 0xF4u) {
            extra = 3;
            codepoint = static_cast<u32>(lead & 0x07u);
        } else {
            return false;
        }

        if (extra > size - i - 1u) return false;
        for (usize j = 1; j <= extra; ++j) {
            const u8 next = data[i + j];
            if ((next & 0xC0u) != 0x80u) return false;
            codepoint = (codepoint << 6u) | static_cast<u32>(next & 0x3Fu);
        }

        if (extra == 2u && (codepoint < 0x800u || (codepoint >= 0xD800u && codepoint <= 0xDFFFu))) {
            return false;
        }
        if (extra == 3u && (codepoint < 0x10000u || codepoint > 0x10FFFFu)) return false;
        i += extra + 1u;
    }
    return true;
}

void append_utf8(Str& out, u32 codepoint) {
    if (codepoint == 0u || codepoint > 0x10FFFFu || (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) {
        codepoint = 0xFFFDu;
    }
    if (codepoint <= 0x7Fu) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((codepoint >> 6u) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    } else if (codepoint <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((codepoint >> 12u) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | ((codepoint >> 18u) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    }
}

Str decode_entity(StrView entity) {
    Str out;
    if (entity.size() >= 4u && entity[0] == '&' && entity[1] == '#') {
        const bool hex = entity[2] == 'x' || entity[2] == 'X';
        const usize first = hex ? 3u : 2u;
        u32 codepoint = 0u;
        bool any = false;
        bool overflow = false;
        usize i = first;
        for (; i < entity.size(); ++i) {
            const char ch = entity[i];
            if (ch == ';') break;
            int digit = -1;
            if (ch >= '0' && ch <= '9') {
                digit = ch - '0';
            } else if (hex && ch >= 'a' && ch <= 'f') {
                digit = ch - 'a' + 10;
            } else if (hex && ch >= 'A' && ch <= 'F') {
                digit = ch - 'A' + 10;
            }
            if (digit < 0) {
                overflow = true;
                break;
            }
            any = true;
            const u32 base = hex ? 16u : 10u;
            if (codepoint > 0x10FFFFu / base) {
                overflow = true;
            } else {
                codepoint = codepoint * base + static_cast<u32>(digit);
                if (codepoint > 0x10FFFFu) overflow = true;
            }
        }
        if (i + 1u == entity.size() && entity[i] == ';' && any) {
            append_utf8(out, overflow ? 0xFFFDu : codepoint);
            return out;
        }
        out.assign(entity);
        return out;
    }

    if (!entity.empty() && entity[0] == '&' && entity.back() == ';') {
        const ENTITY* found = entity_lookup(entity.data(), entity.size());
        if (found != nullptr) {
            append_utf8(out, found->codepoints[0]);
            if (found->codepoints[1] != 0u) append_utf8(out, found->codepoints[1]);
            return out;
        }
    }
    out.assign(entity);
    return out;
}

Str decode_attribute(const MD_ATTRIBUTE& attr) {
    Str out;
    if (attr.text == nullptr || attr.size == 0u) return out;
    if (attr.substr_offsets == nullptr || attr.substr_types == nullptr) {
        out.assign(attr.text, static_cast<usize>(attr.size));
        return out;
    }

    for (usize i = 0;; ++i) {
        const MD_OFFSET begin = attr.substr_offsets[i];
        if (begin >= attr.size) break;
        const MD_OFFSET end = attr.substr_offsets[i + 1u];
        if (end < begin || end > attr.size) break;
        const StrView part{attr.text + begin, static_cast<usize>(end - begin)};
        switch (attr.substr_types[i]) {
        case MD_TEXT_ENTITY: {
            const Str decoded = decode_entity(part);
            out.append(decoded);
            break;
        }
        case MD_TEXT_NULLCHAR:
            out.append(kReplacementView);
            break;
        default:
            out.append(part);
            break;
        }
    }
    return out;
}

bool is_safe_url(StrView url) noexcept {
    while (!url.empty() && is_ascii_ws(url.front())) url.remove_prefix(1u);
    while (!url.empty() && is_ascii_ws(url.back())) url.remove_suffix(1u);
    if (url.empty()) return true;

    for (const char ch : url) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20u || byte == 0x7Fu) return false;
    }

    const usize colon = url.find(':');
    if (colon == StrView::npos) return true;
    const usize delimiter = url.find_first_of("/?#");
    if (delimiter != StrView::npos && delimiter < colon) return true;

    const StrView scheme = url.substr(0u, colon);
    if (scheme.empty() || !is_ascii_alpha(scheme.front())) return false;
    for (const char ch : scheme) {
        if (!is_ascii_alnum(ch) && ch != '+' && ch != '-' && ch != '.') return false;
    }

    auto equals_ci = [](StrView value, StrView lower_literal) noexcept {
        if (value.size() != lower_literal.size()) return false;
        for (usize i = 0; i < value.size(); ++i) {
            char ch = value[i];
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            if (ch != lower_literal[i]) return false;
        }
        return true;
    };
    return equals_ci(scheme, "http") || equals_ci(scheme, "https") || equals_ci(scheme, "mailto") ||
           equals_ci(scheme, "tel");
}

void trim_ascii_in_place(Str& value) {
    usize begin = 0;
    while (begin < value.size() && is_ascii_ws(value[begin])) ++begin;
    usize end = value.size();
    while (end > begin && is_ascii_ws(value[end - 1u])) --end;
    if (begin == 0u && end == value.size()) return;
    if (begin > 0u) value.erase(0u, begin);
    value.resize(end - begin);
}

struct ActiveLink {
    Str url;
    Str title;
    bool safe = false;
    bool emitted = false;
    Str label;
};

struct ActiveImage {
    Str src;
    Str title;
    bool safe = false;
    bool emitted = false;
    Str alt;
};

struct RenderState {
    explicit RenderState(const MarkdownOptions& opts) : options(opts) {}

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

    std::vector<ActiveLink> links;
    std::vector<ActiveImage> images;
};

bool reserve_output(RenderState& st, usize bytes) noexcept {
    if (st.failed) return false;
    if (st.budget_used > st.options.max_output_bytes || bytes > st.options.max_output_bytes - st.budget_used) {
        st.failed = true;
        return false;
    }
    st.budget_used += bytes;
    return true;
}

bool append_literal(RenderState& st, Str& out, StrView value) {
    if (value.empty()) return true;
    if (!reserve_output(st, value.size())) return false;
    out.append(value.data(), value.size());
    return true;
}

bool append_html_escaped(RenderState& st, Str& out, StrView input) {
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
            replacement = kReplacementView;
            break;
        default:
            continue;
        }
        if (i > start && !append_literal(st, out, input.substr(start, i - start))) return false;
        if (!append_literal(st, out, replacement)) return false;
        start = i + 1u;
    }
    return start >= input.size() || append_literal(st, out, input.substr(start));
}

bool flush_pending_text_break(RenderState& st) {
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
        if (!append_literal(st, st.doc.text, separator)) return false;
    }
    st.pending_text_break = 0u;
    return true;
}

bool append_plain(RenderState& st, StrView value) {
    if (value.empty()) return true;
    if (!flush_pending_text_break(st)) return false;
    if (!append_literal(st, st.doc.text, value)) return false;
    st.text_started = true;
    return true;
}

void request_text_break(RenderState& st, u8 count) noexcept {
    st.pending_text_break = std::max(count, st.pending_text_break);
}

bool capture_text(RenderState& st, StrView value) {
    if (value.empty()) return true;
    if (st.in_heading && !append_literal(st, st.heading_text, value)) return false;
    for (auto& link : st.links) {
        if (!append_literal(st, link.label, value)) return false;
    }
    return st.images.empty() || append_literal(st, st.images.back().alt, value);
}

bool append_text_run(RenderState& st, StrView value) {
    if (value.empty()) return true;
    if (!append_html_escaped(st, st.doc.html, value)) return false;
    if (!append_plain(st, value)) return false;
    return capture_text(st, value);
}

bool append_line_break(RenderState& st, bool hard) {
    if (st.images.empty()) {
        if (!append_literal(st, st.doc.html, hard ? "<br>\n" : "\n")) return false;
    } else if (!append_literal(st, st.doc.html, " ")) {
        return false;
    }
    if (!append_plain(st, "\n")) return false;
    return capture_text(st, " ");
}

bool append_decimal(RenderState& st, unsigned value) {
    char buffer[16];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{}) {
        st.failed = true;
        return false;
    }
    return append_literal(st, st.doc.html, StrView{buffer, static_cast<usize>(result.ptr - buffer)});
}

bool append_level_tag(RenderState& st, StrView prefix, u8 level, StrView suffix) {
    if (!append_literal(st, st.doc.html, prefix)) return false;
    const char digit = static_cast<char>('0' + level);
    if (!append_literal(st, st.doc.html, StrView{&digit, 1u})) return false;
    return append_literal(st, st.doc.html, suffix);
}

bool enter_block_scope(RenderState& st) {
    if (st.blocks >= st.options.max_blocks) {
        st.failed = true;
        return false;
    }
    ++st.blocks;
    if (st.depth >= st.options.max_nesting) {
        st.failed = true;
        return false;
    }
    ++st.depth;
    return true;
}

bool enter_span_scope(RenderState& st) {
    if (st.spans >= st.options.max_spans) {
        st.failed = true;
        return false;
    }
    ++st.spans;
    if (st.depth >= st.options.max_nesting) {
        st.failed = true;
        return false;
    }
    ++st.depth;
    return true;
}

bool enter_image(RenderState& st, const MD_SPAN_IMG_DETAIL* detail) {
    ActiveImage image;
    if (detail != nullptr) {
        image.src = decode_attribute(detail->src);
        image.title = decode_attribute(detail->title);
        image.safe = is_safe_url(image.src);
    }
    const bool outermost = st.images.empty();
    if (outermost && image.safe) {
        if (!reserve_output(st, image.src.size()) || !reserve_output(st, image.title.size())) return false;
        if (!append_literal(st, st.doc.html, "<img src=\"")) return false;
        if (!append_html_escaped(st, st.doc.html, image.src)) return false;
        if (!append_literal(st, st.doc.html, "\" alt=\"")) return false;
        image.emitted = true;
    }
    st.images.push_back(std::move(image));
    return true;
}

bool enter_link(RenderState& st, const MD_SPAN_A_DETAIL* detail) {
    ActiveLink link;
    if (detail != nullptr) {
        link.url = decode_attribute(detail->href);
        link.title = decode_attribute(detail->title);
        link.safe = is_safe_url(link.url);
    }
    link.emitted = link.safe && st.images.empty();
    if (link.emitted) {
        if (!reserve_output(st, link.url.size()) || !reserve_output(st, link.title.size())) return false;
        if (!append_literal(st, st.doc.html, "<a href=\"")) return false;
        if (!append_html_escaped(st, st.doc.html, link.url)) return false;
        if (!append_literal(st, st.doc.html, "\"")) return false;
        if (!link.title.empty()) {
            if (!append_literal(st, st.doc.html, " title=\"")) return false;
            if (!append_html_escaped(st, st.doc.html, link.title)) return false;
            if (!append_literal(st, st.doc.html, "\"")) return false;
        }
        if (!append_literal(st, st.doc.html, ">")) return false;
    }
    st.links.push_back(std::move(link));
    return true;
}

bool leave_image(RenderState& st) {
    if (st.images.empty()) {
        st.failed = true;
        return false;
    }
    ActiveImage image = std::move(st.images.back());
    st.images.pop_back();
    if (!st.images.empty()) {
        return append_literal(st, st.images.back().alt, image.alt);
    }
    if (!image.emitted) return true;

    if (!append_literal(st, st.doc.html, "\"")) return false;
    if (!image.title.empty()) {
        if (!append_literal(st, st.doc.html, " title=\"")) return false;
        if (!append_html_escaped(st, st.doc.html, image.title)) return false;
        if (!append_literal(st, st.doc.html, "\"")) return false;
    }
    if (!append_literal(st, st.doc.html, ">")) return false;
    trim_ascii_in_place(image.alt);
    st.doc.images.push_back(MarkdownLink{std::move(image.alt), std::move(image.src), std::move(image.title)});
    return true;
}

bool leave_link(RenderState& st) {
    if (st.links.empty()) {
        st.failed = true;
        return false;
    }
    ActiveLink link = std::move(st.links.back());
    st.links.pop_back();
    if (!link.emitted) return true;
    if (!append_literal(st, st.doc.html, "</a>")) return false;
    trim_ascii_in_place(link.label);
    st.doc.links.push_back(MarkdownLink{std::move(link.label), std::move(link.url), std::move(link.title)});
    return true;
}

bool enter_code_block(RenderState& st, const MD_BLOCK_CODE_DETAIL* detail) {
    if (!append_literal(st, st.doc.html, "<pre><code")) return false;
    if (detail != nullptr && detail->lang.text != nullptr && detail->lang.size > 0u) {
        const Str lang = decode_attribute(detail->lang);
        if (!lang.empty()) {
            if (!append_literal(st, st.doc.html, " class=\"language-")) return false;
            if (!append_html_escaped(st, st.doc.html, lang)) return false;
            if (!append_literal(st, st.doc.html, "\"")) return false;
        }
    }
    return append_literal(st, st.doc.html, ">");
}

bool enter_list_item(RenderState& st, const MD_BLOCK_LI_DETAIL* detail) {
    const bool task = detail != nullptr && detail->is_task != 0;
    const bool checked = task && (detail->task_mark == 'x' || detail->task_mark == 'X');
    if (task) {
        if (!append_literal(st, st.doc.html,
                            "<li class=\"task-list-item\"><input type=\"checkbox\" "
                            "class=\"task-list-item-checkbox\" disabled")) {
            return false;
        }
        if (checked && !append_literal(st, st.doc.html, " checked")) return false;
        if (!append_literal(st, st.doc.html, ">")) return false;
        request_text_break(st, 1u);
        return append_plain(st, checked ? StrView{"[x] "} : StrView{"[ ] "});
    }
    return append_literal(st, st.doc.html, "<li>");
}

bool enter_table_cell(RenderState& st, MD_BLOCKTYPE type, const MD_BLOCK_TD_DETAIL* detail) {
    if (!append_literal(st, st.doc.html, type == MD_BLOCK_TH ? "<th" : "<td")) return false;
    if (detail != nullptr) {
        switch (detail->align) {
        case MD_ALIGN_LEFT:
            if (!append_literal(st, st.doc.html, " align=\"left\"")) return false;
            break;
        case MD_ALIGN_CENTER:
            if (!append_literal(st, st.doc.html, " align=\"center\"")) return false;
            break;
        case MD_ALIGN_RIGHT:
            if (!append_literal(st, st.doc.html, " align=\"right\"")) return false;
            break;
        default:
            break;
        }
    }
    return append_literal(st, st.doc.html, ">");
}

unsigned parser_flags(MarkdownFlavor flavor) noexcept {
    auto flags = static_cast<unsigned>(MD_FLAG_NOHTML);
    if (flavor == MarkdownFlavor::GitHub) flags |= static_cast<unsigned>(MD_DIALECT_GITHUB);
    return flags;
}

int on_enter_block(MD_BLOCKTYPE type, void* detail, void* userdata) {
    auto& st = *static_cast<RenderState*>(userdata);
    if (st.failed) return 1;
    if (type != MD_BLOCK_DOC && !enter_block_scope(st)) return 1;

    bool ok = true;
    switch (type) {
    case MD_BLOCK_DOC:
        break;
    case MD_BLOCK_QUOTE:
        ok = append_literal(st, st.doc.html, "<blockquote>\n");
        break;
    case MD_BLOCK_UL:
        ok = append_literal(st, st.doc.html, "<ul>\n");
        break;
    case MD_BLOCK_OL: {
        const auto* ol = static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
        if (ol == nullptr || ol->start == 1u) {
            ok = append_literal(st, st.doc.html, "<ol>\n");
        } else {
            ok = append_literal(st, st.doc.html, "<ol start=\"") && append_decimal(st, ol->start) &&
                 append_literal(st, st.doc.html, "\">\n");
        }
        break;
    }
    case MD_BLOCK_LI:
        ok = enter_list_item(st, static_cast<const MD_BLOCK_LI_DETAIL*>(detail));
        break;
    case MD_BLOCK_HR:
        ok = append_literal(st, st.doc.html, "<hr>\n");
        break;
    case MD_BLOCK_H: {
        const auto* h = static_cast<const MD_BLOCK_H_DETAIL*>(detail);
        const u32 raw_level = h != nullptr ? h->level : 1u;
        const u8 level = static_cast<u8>(std::clamp(raw_level, 1u, 6u));
        st.in_heading = true;
        st.heading_level = level;
        st.heading_text.clear();
        ok = append_level_tag(st, "<h", level, ">");
        break;
    }
    case MD_BLOCK_CODE:
        ok = enter_code_block(st, static_cast<const MD_BLOCK_CODE_DETAIL*>(detail));
        break;
    case MD_BLOCK_HTML:
        break;
    case MD_BLOCK_P:
        ok = append_literal(st, st.doc.html, "<p>");
        break;
    case MD_BLOCK_TABLE:
        ok = append_literal(st, st.doc.html, "<table>\n");
        break;
    case MD_BLOCK_THEAD:
        ok = append_literal(st, st.doc.html, "<thead>\n");
        break;
    case MD_BLOCK_TBODY:
        ok = append_literal(st, st.doc.html, "<tbody>\n");
        break;
    case MD_BLOCK_TR:
        ok = append_literal(st, st.doc.html, "<tr>\n");
        break;
    case MD_BLOCK_TH:
    case MD_BLOCK_TD:
        ok = enter_table_cell(st, type, static_cast<const MD_BLOCK_TD_DETAIL*>(detail));
        break;
    }
    return ok && !st.failed ? 0 : 1;
}

int on_leave_block(MD_BLOCKTYPE type, void*, void* userdata) {
    auto& st = *static_cast<RenderState*>(userdata);
    if (st.failed) return 1;

    bool ok = true;
    switch (type) {
    case MD_BLOCK_DOC:
        break;
    case MD_BLOCK_QUOTE:
        ok = append_literal(st, st.doc.html, "</blockquote>\n");
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_UL:
        ok = append_literal(st, st.doc.html, "</ul>\n");
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_OL:
        ok = append_literal(st, st.doc.html, "</ol>\n");
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_LI:
        ok = append_literal(st, st.doc.html, "</li>\n");
        request_text_break(st, 1u);
        break;
    case MD_BLOCK_HR:
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_H:
        if (st.in_heading) {
            ok = append_level_tag(st, "</h", st.heading_level, ">\n");
            if (ok) {
                trim_ascii_in_place(st.heading_text);
                st.doc.headings.push_back(MarkdownHeading{st.heading_level, std::move(st.heading_text)});
                st.heading_text.clear();
                st.in_heading = false;
                st.heading_level = 0u;
                request_text_break(st, 2u);
            }
        }
        break;
    case MD_BLOCK_CODE:
        ok = append_literal(st, st.doc.html, "</code></pre>\n");
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_HTML:
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_P:
        ok = append_literal(st, st.doc.html, "</p>\n");
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_TABLE:
        ok = append_literal(st, st.doc.html, "</table>\n");
        request_text_break(st, 2u);
        break;
    case MD_BLOCK_THEAD:
        ok = append_literal(st, st.doc.html, "</thead>\n");
        break;
    case MD_BLOCK_TBODY:
        ok = append_literal(st, st.doc.html, "</tbody>\n");
        break;
    case MD_BLOCK_TR:
        ok = append_literal(st, st.doc.html, "</tr>\n");
        request_text_break(st, 1u);
        break;
    case MD_BLOCK_TH:
        ok = append_literal(st, st.doc.html, "</th>\n");
        request_text_break(st, 1u);
        break;
    case MD_BLOCK_TD:
        ok = append_literal(st, st.doc.html, "</td>\n");
        request_text_break(st, 1u);
        break;
    }

    if (type != MD_BLOCK_DOC && st.depth > 0u) --st.depth;
    return ok && !st.failed ? 0 : 1;
}

int on_enter_span(MD_SPANTYPE type, void* detail, void* userdata) {
    auto& st = *static_cast<RenderState*>(userdata);
    if (st.failed) return 1;
    if (!enter_span_scope(st)) return 1;

    bool ok = true;
    switch (type) {
    case MD_SPAN_EM:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "<em>");
        break;
    case MD_SPAN_STRONG:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "<strong>");
        break;
    case MD_SPAN_A:
        ok = enter_link(st, static_cast<const MD_SPAN_A_DETAIL*>(detail));
        break;
    case MD_SPAN_IMG:
        ok = enter_image(st, static_cast<const MD_SPAN_IMG_DETAIL*>(detail));
        break;
    case MD_SPAN_CODE:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "<code>");
        break;
    case MD_SPAN_DEL:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "<del>");
        break;
    case MD_SPAN_U:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "<u>");
        break;
    case MD_SPAN_LATEXMATH:
    case MD_SPAN_LATEXMATH_DISPLAY:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "<code>");
        break;
    case MD_SPAN_WIKILINK:
        break;
    }
    return ok && !st.failed ? 0 : 1;
}

int on_leave_span(MD_SPANTYPE type, void*, void* userdata) {
    auto& st = *static_cast<RenderState*>(userdata);
    if (st.failed) return 1;

    bool ok = true;
    switch (type) {
    case MD_SPAN_EM:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "</em>");
        break;
    case MD_SPAN_STRONG:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "</strong>");
        break;
    case MD_SPAN_A:
        ok = leave_link(st);
        break;
    case MD_SPAN_IMG:
        ok = leave_image(st);
        break;
    case MD_SPAN_CODE:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "</code>");
        break;
    case MD_SPAN_DEL:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "</del>");
        break;
    case MD_SPAN_U:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "</u>");
        break;
    case MD_SPAN_LATEXMATH:
    case MD_SPAN_LATEXMATH_DISPLAY:
        if (st.images.empty()) ok = append_literal(st, st.doc.html, "</code>");
        break;
    case MD_SPAN_WIKILINK:
        break;
    }

    if (st.depth > 0u) --st.depth;
    return ok && !st.failed ? 0 : 1;
}

int on_text(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
    auto& st = *static_cast<RenderState*>(userdata);
    if (st.failed) return 1;

    const StrView view = text != nullptr && size > 0u ? StrView{text, static_cast<usize>(size)} : StrView{};
    bool ok = true;
    switch (type) {
    case MD_TEXT_NORMAL:
    case MD_TEXT_CODE:
    case MD_TEXT_HTML:
    case MD_TEXT_LATEXMATH:
        ok = append_text_run(st, view);
        break;
    case MD_TEXT_NULLCHAR:
        ok = append_text_run(st, kReplacementView);
        break;
    case MD_TEXT_ENTITY: {
        const Str decoded = decode_entity(view);
        ok = append_text_run(st, decoded);
        break;
    }
    case MD_TEXT_BR:
        ok = append_line_break(st, true);
        break;
    case MD_TEXT_SOFTBR:
        ok = append_line_break(st, false);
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
    if (!valid_utf8(utf8)) return std::unexpected(AssetError::DecodeFailed);

    const auto* data = reinterpret_cast<const u8*>(utf8.data());
    usize size = utf8.size();
    if (size >= 3u && data[0] == 0xEFu && data[1] == 0xBBu && data[2] == 0xBFu) {
        data += 3;
        size -= 3u;
    }

    RenderState state{options};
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

Expected<AssetPayload, AssetError> decode_markdown(StrId format, ByteSpan raw, const MarkdownOptions& options) {
    auto parsed = parse_markdown(raw, options);
    if (!parsed) return std::unexpected(parsed.error());
    AssetPayload out{};
    out.format = format;
    out.custom = std::make_shared<const MarkdownDocument>(std::move(*parsed));
    return out;
}

} // namespace detail

} // namespace engine::core
