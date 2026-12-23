#include <bof3/ui/ui_screen_validator.hpp>

#include "ui_contrast.hpp"

#include <algorithm>
#include <ranges>

namespace bof3::ui {

namespace {

inline constexpr usize kHrefPrefixLen = 6u;
inline constexpr usize kClassPrefixLen = 7u;
inline constexpr StrView kXmlCommentOpen = "<!--";
inline constexpr StrView kXmlCommentClose = "-->";

[[nodiscard]] bool IsVoidTag(StrView name) noexcept {
    return name == "link" || name == "br" || name == "hr" || name == "img" || name == "input";
}

[[nodiscard]] bool IsClassTokenChar(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

[[nodiscard]] bool HasClassToken(StrView classes, StrView target) noexcept {
    usize pos = 0u;
    while (pos < classes.size()) {
        const usize hit = classes.find(target, pos);
        if (hit == StrView::npos) return false;
        const bool left_ok = hit == 0u || !IsClassTokenChar(classes[hit - 1u]);
        const usize end = hit + target.size();
        const bool right_ok = end == classes.size() || !IsClassTokenChar(classes[end]);
        if (left_ok && right_ok) return true;
        pos = hit + 1u;
    }
    return false;
}

[[nodiscard]] StrView ExtractClassAttr(StrView inner) noexcept {
    const usize key = inner.find("class=\"");
    if (key == StrView::npos) return {};
    const usize start = key + kClassPrefixLen;
    const usize end = inner.find('"', start);
    return end == StrView::npos ? StrView{} : inner.substr(start, end - start);
}

[[nodiscard]] bool IsPanelClass(StrView classes) noexcept {
    return HasClassToken(classes, "ui-panel") || HasClassToken(classes, "ui-confirm-modal") ||
           HasClassToken(classes, "ui-dialogue-box") || HasClassToken(classes, "ui-command-wheel") ||
           HasClassToken(classes, "ui-boss-bar");
}

[[nodiscard]] Str NormalizeRelativePath(StrView base_file, StrView href) {
    const usize slash = base_file.rfind('/');
    const Str combined = slash == StrView::npos ? Str{href} : Str{base_file.substr(0u, slash + 1u)} + Str{href};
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

struct XmlFrame {
    Str tag;
    bool is_panel = false;
    u32 focal_cta_count = 0u;
};

void IncrementNearestPanelCta(std::vector<XmlFrame>& stack) noexcept {
    for (auto& frame : std::ranges::reverse_view(stack)) {
        if (frame.is_panel) {
            ++frame.focal_cta_count;
            return;
        }
    }
    if (!stack.empty()) ++stack.front().focal_cta_count;
}

[[nodiscard]] bool ProcessXmlTag(StrView inner, std::vector<XmlFrame>& stack, std::vector<Str>& errors) {
    if (inner.empty() || inner[0] == '?' || inner[0] == '!') return true;
    if (inner[0] == '/') {
        const StrView close_name = inner.substr(1u);
        if (stack.empty() || stack.back().tag != close_name) {
            errors.push_back(Str{"mismatched closing tag </"} + Str{close_name} + ">");
            return false;
        }
        if (stack.back().focal_cta_count > 1u) {
            errors.emplace_back("panel contains more than one ui-cta-focal primary action");
        }
        stack.pop_back();
        return true;
    }
    const usize name_end = inner.find_first_of(" \t\r\n/");
    const StrView tag = name_end == StrView::npos ? inner : inner.substr(0u, name_end);
    const StrView classes = ExtractClassAttr(inner);
    if (HasClassToken(classes, "ui-cta-focal")) IncrementNearestPanelCta(stack);
    const bool self_close = inner.back() == '/' || IsVoidTag(tag);
    if (!self_close && !tag.empty()) {
        stack.push_back(XmlFrame{.tag = Str{tag}, .is_panel = IsPanelClass(classes), .focal_cta_count = 0u});
    }
    return true;
}

void CheckXmlAndHierarchy(StrView rml_text, std::vector<Str>& errors) {
    std::vector<XmlFrame> stack;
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
        if (!ProcessXmlTag(rml_text.substr(lt + 1u, gt - lt - 1u), stack, errors)) return;
        pos = gt + 1u;
    }
    if (!stack.empty()) errors.push_back(Str{"unclosed tag <"} + stack.back().tag + ">");
}

void CheckLinks(StrView doc_path, StrView rml_text, Span<const Str> known_assets, std::vector<Str>& errors) {
    usize pos = 0u;
    while (pos < rml_text.size()) {
        const usize href = rml_text.find("href=\"", pos);
        if (href == StrView::npos) break;
        const usize val_start = href + kHrefPrefixLen;
        const usize val_end = rml_text.find('"', val_start);
        if (val_end == StrView::npos) {
            errors.emplace_back("unterminated href attribute");
            return;
        }
        const Str resolved = NormalizeRelativePath(doc_path, rml_text.substr(val_start, val_end - val_start));
        if (!std::ranges::any_of(known_assets, [&resolved](const Str& path) { return path == resolved; })) {
            errors.push_back(Str{"missing referenced asset: "} + resolved);
        }
        pos = val_end + 1u;
    }
}

[[nodiscard]] bool HasClassicCapLiteral(StrView text) noexcept {
    return text.find("max=999") != StrView::npos || text.find("9999999") != StrView::npos ||
           text.find("party_cap=3") != StrView::npos;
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
            if (--depth < 0) {
                errors.emplace_back("unexpected '}' in RCSS");
                return;
            }
        }
        ++pos;
    }
    if (depth != 0) errors.emplace_back("unbalanced '{' in RCSS");
}

} // namespace

f64 UIScreenValidator::ComputeContrastRatio(StrView fg_hex, StrView bg_hex, StrView backdrop_hex) {
    const auto fg = detail::ParseHexColor(fg_hex);
    const auto bg = detail::ParseHexColor(bg_hex);
    const auto base =
        detail::ParseHexColor(backdrop_hex).value_or(detail::Rgba{.r = 0.0, .g = 0.0, .b = 0.0, .a = 1.0});
    if (!fg || !bg) return 0.0;
    const detail::Rgba base_opaque = detail::CompositeOver(base, detail::Rgba{.r = 0.0, .g = 0.0, .b = 0.0, .a = 1.0});
    const detail::Rgba bg_opaque = detail::CompositeOver(*bg, base_opaque);
    const detail::Rgba fg_opaque = detail::CompositeOver(*fg, bg_opaque);
    const f64 l1 = detail::RelativeLuminance(fg_opaque);
    const f64 l2 = detail::RelativeLuminance(bg_opaque);
    return (std::max(l1, l2) + detail::kContrastOffset) / (std::min(l1, l2) + detail::kContrastOffset);
}

UIValidationReport UIScreenValidator::ValidateRml(StrView document_path, StrView rml_text,
                                                  Span<const Str> known_asset_paths, bool is_screen) {
    UIValidationReport report;
    CheckXmlAndHierarchy(rml_text, report.errors);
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
    if (HasClassicCapLiteral(rml_text)) {
        report.errors.emplace_back("contains forbidden hardcoded classic cap literal");
    }
    return report;
}

UIValidationReport UIScreenValidator::ValidateRcss(StrView stylesheet_path, StrView rcss_text,
                                                   bool require_token_only) {
    UIValidationReport report;
    CheckRcssBraces(rcss_text, report.errors);
    if (stylesheet_path.ends_with("tokens.rcss")) {
        detail::CheckTouchAndTokens(rcss_text, report.errors);
        detail::CheckWcagContrastPairs(rcss_text, report.errors);
    } else if (stylesheet_path.ends_with("theme_classic.rcss") || stylesheet_path.ends_with("theme_modern.rcss")) {
        detail::CheckWcagContrastPairs(rcss_text, report.errors);
    }
    if (!require_token_only) return report;
    if (rcss_text.find(":focus") == StrView::npos) report.errors.emplace_back("components.rcss missing :focus rule");
    if (rcss_text.find('#') != StrView::npos) {
        report.errors.emplace_back("components.rcss must use var(--color-*) instead of raw hex colors");
    }
    if (rcss_text.find("px") != StrView::npos) {
        report.errors.emplace_back("components.rcss must use var(--*) instead of raw px literals");
    }
    if (rcss_text.find("var(--touch-min-size)") == StrView::npos) {
        report.errors.emplace_back("components.rcss missing var(--touch-min-size) touch target rule");
    }
    if (rcss_text.find("var(--safe-inset-") == StrView::npos || rcss_text.find("var(--optical-") == StrView::npos ||
        rcss_text.find(".ui-cta-focal") == StrView::npos) {
        report.errors.emplace_back("components.rcss missing safe-area, optical alignment, or hierarchy rules");
    }
    return report;
}

} // namespace bof3::ui
