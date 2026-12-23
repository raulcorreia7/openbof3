#include <bof3/ui/ui_screen_validator.hpp>

#include <algorithm>
#include <charconv>

namespace bof3::ui {

namespace {

inline constexpr u32 kMinTouchTargetDp = 48u;
inline constexpr StrView kXmlCommentOpen = "<!--";
inline constexpr StrView kXmlCommentClose = "-->";
inline constexpr StrView kTouchTokenKey = "--touch-min-size:";

[[nodiscard]] bool IsVoidTag(StrView name) noexcept {
    return name == "link" || name == "br" || name == "hr" || name == "img" || name == "input";
}

[[nodiscard]] Str NormalizeRelativePath(StrView base_file, StrView href) {
    const usize slash = base_file.rfind('/');
    Str combined = slash == StrView::npos ? Str{href} : Str{base_file.substr(0u, slash + 1u)} + Str{href};
    std::vector<StrView> parts;
    usize start = 0u;
    while (start <= combined.size()) {
        const usize next = combined.find('/', start);
        const StrView seg =
            next == StrView::npos ? StrView{combined}.substr(start) : StrView{combined}.substr(start, next - start);
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!seg.empty() && seg != ".") {
            parts.push_back(seg);
        }
        if (next == StrView::npos) break;
        start = next + 1u;
    }
    Str out;
    for (usize i = 0u; i < parts.size(); ++i) {
        if (i > 0u) out.push_back('/');
        out.append(parts[i]);
    }
    return out;
}

[[nodiscard]] bool ProcessXmlTag(StrView inner, std::vector<Str>& stack, std::vector<Str>& errors) {
    if (inner.empty()) {
        return true;
    }
    if (inner[0] == '/') {
        const StrView close_name = inner.substr(1u);
        if (stack.empty() || stack.back() != close_name) {
            errors.push_back(Str{"mismatched closing tag </"} + Str{close_name} + ">");
            return false;
        }
        stack.pop_back();
        return true;
    }
    if (inner[0] == '?' || inner[0] == '!') {
        return true;
    }
    const usize name_end = inner.find_first_of(" \t\r\n/");
    const StrView tag = name_end == StrView::npos ? inner : inner.substr(0u, name_end);
    const bool self_close = inner.back() == '/' || IsVoidTag(tag);
    if (!self_close && !tag.empty()) {
        stack.emplace_back(tag);
    }
    return true;
}

void CheckXmlTags(StrView rml_text, std::vector<Str>& errors) {
    std::vector<Str> stack;
    usize pos = 0u;
    while (pos < rml_text.size()) {
        const usize lt = rml_text.find('<', pos);
        if (lt == StrView::npos) break;
        if (rml_text.substr(lt, kXmlCommentOpen.size()) == kXmlCommentOpen) {
            const usize end = rml_text.find(kXmlCommentClose, lt + kXmlCommentOpen.size());
            if (end == StrView::npos) {
                errors.emplace_back("unclosed XML comment");
                return;
            }
            pos = end + kXmlCommentClose.size();
            continue;
        }
        const usize gt = rml_text.find('>', lt + 1u);
        if (gt == StrView::npos) {
            errors.emplace_back("unclosed '<' tag delimiter");
            return;
        }
        if (!ProcessXmlTag(rml_text.substr(lt + 1u, gt - lt - 1u), stack, errors)) {
            return;
        }
        pos = gt + 1u;
    }
    if (!stack.empty()) {
        errors.push_back(Str{"unclosed tag <"} + stack.back() + ">");
    }
}

void CheckLinks(StrView doc_path, StrView rml_text, Span<const Str> known_assets, std::vector<Str>& errors) {
    usize pos = 0u;
    while (pos < rml_text.size()) {
        const usize href = rml_text.find("href=\"", pos);
        if (href == StrView::npos) break;
        const usize val_start = href + 6u;
        const usize val_end = rml_text.find('"', val_start);
        if (val_end == StrView::npos) {
            errors.emplace_back("unterminated href attribute");
            return;
        }
        const Str resolved = NormalizeRelativePath(doc_path, rml_text.substr(val_start, val_end - val_start));
        const bool exists =
            std::ranges::any_of(known_assets, [&resolved](const Str& path) { return path == resolved; });
        if (!exists) {
            errors.push_back(Str{"missing referenced asset: "} + resolved);
        }
        pos = val_end + 1u;
    }
}

[[nodiscard]] bool HasLegacyCapLiteral(StrView text) noexcept {
    return text.find("max=999") != StrView::npos || text.find("9999999") != StrView::npos ||
           text.find("party_cap=3") != StrView::npos;
}

void CheckTouchToken(StrView rcss_text, std::vector<Str>& errors) {
    const usize key = rcss_text.find(kTouchTokenKey);
    if (key == StrView::npos) {
        errors.emplace_back("tokens.rcss missing --touch-min-size");
        return;
    }
    usize start = key + kTouchTokenKey.size();
    while (start < rcss_text.size() && (rcss_text[start] == ' ' || rcss_text[start] == '\t')) {
        ++start;
    }
    const usize dp = rcss_text.find("dp", start);
    if (dp == StrView::npos) {
        errors.emplace_back("--touch-min-size must use dp units");
        return;
    }
    const StrView digits = rcss_text.substr(start, dp - start);
    u32 value = 0u;
    const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (ec != std::errc{} || ptr != digits.data() + digits.size() || value < kMinTouchTargetDp) {
        errors.emplace_back("--touch-min-size must be >= 48dp");
    }
}

void CheckRcssBraces(StrView rcss_text, std::vector<Str>& errors) {
    i32 depth = 0;
    usize pos = 0u;
    while (pos < rcss_text.size()) {
        if (rcss_text.substr(pos, 2u) == "/*") {
            const usize end = rcss_text.find("*/", pos + 2u);
            if (end == StrView::npos) {
                errors.emplace_back("unclosed RCSS comment");
                return;
            }
            pos = end + 2u;
            continue;
        }
        if (rcss_text[pos] == '{') {
            ++depth;
        } else if (rcss_text[pos] == '}') {
            --depth;
            if (depth < 0) {
                errors.emplace_back("unexpected '}' in RCSS");
                return;
            }
        }
        ++pos;
    }
    if (depth != 0) {
        errors.emplace_back("unbalanced '{' in RCSS");
    }
}

} // namespace

UIValidationReport UIScreenValidator::ValidateRml(StrView document_path, StrView rml_text,
                                                  Span<const Str> known_asset_paths, bool is_screen) {
    UIValidationReport report;
    CheckXmlTags(rml_text, report.errors);
    CheckLinks(document_path, rml_text, known_asset_paths, report.errors);
    if (rml_text.find("data-model=\"bof3_ui\"") == StrView::npos) {
        report.errors.emplace_back("missing required data-model=\"bof3_ui\" binding");
    }
    const bool has_nav = rml_text.find("nav-up=") != StrView::npos && rml_text.find("nav-down=") != StrView::npos &&
                         rml_text.find("nav-left=") != StrView::npos && rml_text.find("nav-right=") != StrView::npos;
    if (!has_nav) {
        report.errors.emplace_back("missing explicit nav-up/down/left/right gamepad focus attributes");
    }
    if (is_screen && rml_text.find("theme_classic.rcss") == StrView::npos) {
        report.errors.emplace_back("screen missing theme_classic.rcss link");
    }
    if (is_screen && rml_text.find("theme_modern.rcss") == StrView::npos) {
        report.errors.emplace_back("screen missing theme_modern.rcss link");
    }
    if (HasLegacyCapLiteral(rml_text)) {
        report.errors.emplace_back("contains forbidden hardcoded legacy cap literal");
    }
    return report;
}

UIValidationReport UIScreenValidator::ValidateRcss(StrView stylesheet_path, StrView rcss_text,
                                                   bool require_token_only) {
    UIValidationReport report;
    CheckRcssBraces(rcss_text, report.errors);
    if (stylesheet_path.ends_with("tokens.rcss")) {
        CheckTouchToken(rcss_text, report.errors);
    }
    if (!require_token_only) {
        return report;
    }
    if (rcss_text.find(":focus") == StrView::npos) {
        report.errors.emplace_back("components.rcss missing :focus style rule");
    }
    if (rcss_text.find('#') != StrView::npos) {
        report.errors.emplace_back("components.rcss must use var(--color-*) instead of raw hex colors");
    }
    if (rcss_text.find("px") != StrView::npos) {
        report.errors.emplace_back("components.rcss must use var(--*) instead of raw px literals");
    }
    if (rcss_text.find("var(--touch-min-size)") == StrView::npos) {
        report.errors.emplace_back("components.rcss missing var(--touch-min-size) touch target rule");
    }
    return report;
}

} // namespace bof3::ui
