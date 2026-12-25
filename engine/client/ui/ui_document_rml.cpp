#include <engine/client/ui_document.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <string_view>

namespace client {

namespace {

constexpr u32 kHexBase = 16u;
constexpr u32 kShortHexLen = 3u;
constexpr u32 kFullHexLen = 6u;
constexpr u32 kAlphaHexLen = 8u;
constexpr f32 kByteMax = 255.0f;
constexpr f32 kNibbleScale = 17.0f;
constexpr usize kStyleChunkReserve = 8u;
constexpr u32 kRgbRedShift = 16u;
constexpr u32 kRgbGreenShift = 8u;
constexpr u32 kRgbaRedShift = 24u;
constexpr u32 kRgbaGreenShift = 16u;
constexpr u32 kRgbaBlueShift = 8u;
constexpr u32 kByteMask = 0xFFu;
constexpr usize kHeadingH1Size = 28u;
constexpr usize kHeadingH2Size = 22u;
constexpr usize kHeadingH3Size = 18u;
constexpr f32 kDefaultTextHeight = 20.0f;
constexpr Vec4 kDefaultPanelBg{0.10f, 0.12f, 0.16f, 0.85f};
constexpr Vec4 kDefaultButtonBg{0.18f, 0.24f, 0.34f, 0.94f};
constexpr Vec4 kDefaultTextFg{0.94f, 0.96f, 0.99f, 1.0f};
constexpr Vec4 kTransparentBg{0.0f, 0.0f, 0.0f, 0.0f};

struct StyleRule {
    Str selector;
    std::vector<std::pair<Str, Str>> props;
};

struct RmlElementInfo {
    Str tag;
    Str id;
    Str classes;
    Str sprite;
    Str visible_if;
    Str inline_style;
    bool self_closing = false;
};

[[nodiscard]] StrView TrimWs(StrView s) noexcept {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0) s.remove_prefix(1u);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) s.remove_suffix(1u);
    return s;
}

[[nodiscard]] Str ToLowerAscii(StrView s) {
    Str out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

[[nodiscard]] Opt<f32> ParsePxNumber(StrView raw) noexcept {
    StrView v = TrimWs(raw);
    if (v.ends_with("px")) v.remove_suffix(2u);
    v = TrimWs(v);
    if (v.empty()) return {};
    f32 result = 0.0f;
    const auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), result);
    if (ec != std::errc{} || ptr != v.data() + v.size()) return {};
    return result;
}

[[nodiscard]] Opt<Vec4> ParseHexColor(StrView hex) noexcept {
    if (hex.size() == kShortHexLen) {
        u32 rgb = 0u;
        const auto [ptr, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), rgb, static_cast<i32>(kHexBase));
        if (ec != std::errc{} || ptr != hex.data() + hex.size()) return {};
        const f32 r = static_cast<f32>((rgb >> 8u) & 0xFu) * kNibbleScale / kByteMax;
        const f32 g = static_cast<f32>((rgb >> 4u) & 0xFu) * kNibbleScale / kByteMax;
        const f32 b = static_cast<f32>(rgb & 0xFu) * kNibbleScale / kByteMax;
        return Vec4{r, g, b, 1.0f};
    }
    if (hex.size() == kFullHexLen) {
        u32 rgb = 0u;
        const auto [ptr, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), rgb, static_cast<i32>(kHexBase));
        if (ec != std::errc{} || ptr != hex.data() + hex.size()) return {};
        return Vec4{
            static_cast<f32>((rgb >> kRgbRedShift) & kByteMask) / kByteMax,
            static_cast<f32>((rgb >> kRgbGreenShift) & kByteMask) / kByteMax,
            static_cast<f32>(rgb & kByteMask) / kByteMax,
            1.0f,
        };
    }
    if (hex.size() == kAlphaHexLen) {
        u32 rgba = 0u;
        const auto [ptr, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), rgba, static_cast<i32>(kHexBase));
        if (ec != std::errc{} || ptr != hex.data() + hex.size()) return {};
        return Vec4{
            static_cast<f32>((rgba >> kRgbaRedShift) & kByteMask) / kByteMax,
            static_cast<f32>((rgba >> kRgbaGreenShift) & kByteMask) / kByteMax,
            static_cast<f32>((rgba >> kRgbaBlueShift) & kByteMask) / kByteMax,
            static_cast<f32>(rgba & kByteMask) / kByteMax,
        };
    }
    return {};
}

[[nodiscard]] Opt<Vec4> ParseColor(StrView raw) noexcept {
    const StrView v = TrimWs(raw);
    if (v.empty()) return {};
    if (v.front() == '#') return ParseHexColor(v.substr(1u));
    struct NamedColor {
        StrView name;
        Vec4 rgba;
    };
    constexpr std::array<NamedColor, 5> kNamed{{
        {"white", Vec4{1.0f, 1.0f, 1.0f, 1.0f}},
        {"black", Vec4{0.0f, 0.0f, 0.0f, 1.0f}},
        {"red", Vec4{1.0f, 0.0f, 0.0f, 1.0f}},
        {"green", Vec4{0.0f, 1.0f, 0.0f, 1.0f}},
        {"transparent", Vec4{0.0f, 0.0f, 0.0f, 0.0f}},
    }};
    const Str lower = ToLowerAscii(v);
    for (const NamedColor& nc : kNamed) {
        if (lower == nc.name) return nc.rgba;
    }
    return {};
}

void ParseDeclarations(StrView decls, std::vector<std::pair<Str, Str>>& out) {
    usize pos = 0u;
    while (pos < decls.size()) {
        const usize semi = decls.find(';', pos);
        const StrView part = TrimWs(semi == StrView::npos ? decls.substr(pos) : decls.substr(pos, semi - pos));
        pos = semi == StrView::npos ? decls.size() : semi + 1u;
        const usize colon = part.find(':');
        if (colon == StrView::npos) continue;
        const Str key = ToLowerAscii(TrimWs(part.substr(0u, colon)));
        const Str val{TrimWs(part.substr(colon + 1u))};
        if (!key.empty()) out.emplace_back(key, val);
    }
}

void ParseStyleBlock(StrView css, std::vector<StyleRule>& rules) {
    usize pos = 0u;
    while (pos < css.size()) {
        const usize open = css.find('{', pos);
        if (open == StrView::npos) break;
        const usize close = css.find('}', open + 1u);
        if (close == StrView::npos) break;
        const StrView sel = TrimWs(css.substr(pos, open - pos));
        const StrView body = css.substr(open + 1u, close - open - 1u);
        pos = close + 1u;
        if (sel.empty()) continue;
        StyleRule rule{};
        rule.selector = ToLowerAscii(sel);
        rule.props.reserve(kStyleChunkReserve);
        ParseDeclarations(body, rule.props);
        rules.push_back(std::move(rule));
    }
}

[[nodiscard]] bool HasClass(StrView classes, StrView wanted) noexcept {
    usize pos = 0u;
    while (pos < classes.size()) {
        while (pos < classes.size() && std::isspace(static_cast<unsigned char>(classes[pos])) != 0) ++pos;
        const usize start = pos;
        while (pos < classes.size() && std::isspace(static_cast<unsigned char>(classes[pos])) == 0) ++pos;
        if (pos > start && classes.substr(start, pos - start) == wanted) return true;
    }
    return false;
}

[[nodiscard]] bool SelectorMatches(StrView sel, const RmlElementInfo& info) noexcept {
    if (sel.empty()) return false;
    if (sel.front() == '#') return info.id == sel.substr(1u);
    if (sel.front() == '.') return HasClass(info.classes, sel.substr(1u));
    return info.tag == sel;
}

void ApplyLayoutProp(UIStyle& style, StrView key, StrView val) noexcept {
    const Str lower = ToLowerAscii(val);
    if (key == "flex-direction") {
        style.direction = lower == "column" ? FlexDirection::Column : FlexDirection::Row;
    } else if (key == "justify-content") {
        if (lower == "center")
            style.justify = FlexJustify::Center;
        else if (lower == "flex-end" || lower == "end")
            style.justify = FlexJustify::End;
        else if (lower == "space-between")
            style.justify = FlexJustify::SpaceBetween;
        else
            style.justify = FlexJustify::Start;
    } else if (key == "align-items") {
        if (lower == "center")
            style.align = FlexAlign::Center;
        else if (lower == "flex-end" || lower == "end")
            style.align = FlexAlign::End;
        else if (lower == "stretch")
            style.align = FlexAlign::Stretch;
        else
            style.align = FlexAlign::Start;
    }
}

void ApplyBoxProp(UIStyle& style, StrView key, StrView val) noexcept {
    const auto num = ParsePxNumber(val);
    if (!num) return;
    if (key == "width")
        style.width = *num;
    else if (key == "height")
        style.height = *num;
    else if (key == "min-width")
        style.min_width = *num;
    else if (key == "min-height")
        style.min_height = *num;
    else if (key == "max-width")
        style.max_width = *num;
    else if (key == "max-height")
        style.max_height = *num;
    else if (key == "flex-grow")
        style.flex_grow = *num;
    else if (key == "padding")
        style.padding = *num;
    else if (key == "gap")
        style.gap = *num;
}

void ApplyProperty(UIDocumentNode& node, StrView key, StrView val, bool& has_bg, bool& has_fg) noexcept {
    ApplyLayoutProp(node.style, key, val);
    ApplyBoxProp(node.style, key, val);
    if (key == "background-color") {
        if (const auto c = ParseColor(val)) {
            node.color = *c;
            has_bg = true;
        }
    } else if (key == "color") {
        if (const auto c = ParseColor(val)) {
            if (!has_bg) node.color = *c;
            has_fg = true;
        }
    }
}

void ApplyStyles(UIDocumentNode& node, const RmlElementInfo& info, Span<const StyleRule> rules) {
    bool has_bg = false;
    bool has_fg = false;
    for (const StyleRule& rule : rules) {
        if (!SelectorMatches(rule.selector, info)) continue;
        for (const auto& [k, v] : rule.props) ApplyProperty(node, k, v, has_bg, has_fg);
    }
    if (!info.inline_style.empty()) {
        std::vector<std::pair<Str, Str>> inline_props;
        ParseDeclarations(info.inline_style, inline_props);
        for (const auto& [k, v] : inline_props) ApplyProperty(node, k, v, has_bg, has_fg);
    }
    if (node.kind == UIElementKind::Panel && !has_bg) {
        node.color = info.tag == "button" ? kDefaultButtonBg : kDefaultPanelBg;
    } else if (node.kind == UIElementKind::Text && !has_fg) {
        node.color = kDefaultTextFg;
    } else if (node.kind == UIElementKind::Container && !has_bg) {
        node.color = kTransparentBg;
    }
}

[[nodiscard]] Str NormalizeInterpolation(StrView raw) {
    const StrView trimmed = TrimWs(raw);
    Str out;
    out.reserve(trimmed.size());
    usize i = 0u;
    while (i < trimmed.size()) {
        if (i + 1u < trimmed.size() && trimmed[i] == '{' && trimmed[i + 1u] == '{') {
            const usize end = trimmed.find("}}", i + 2u);
            if (end != StrView::npos) {
                const StrView key = TrimWs(trimmed.substr(i + 2u, end - (i + 2u)));
                out.append("${");
                out.append(key);
                out.push_back('}');
                i = end + 2u;
                continue;
            }
        }
        out.push_back(trimmed[i++]);
    }
    return out;
}

[[nodiscard]] UIElementKind KindForTag(StrView tag) noexcept {
    if (tag == "img") return UIElementKind::Sprite;
    if (tag == "panel" || tag == "button" || tag == "progress") return UIElementKind::Panel;
    if (tag == "span" || tag == "p" || tag == "h1" || tag == "h2" || tag == "h3") return UIElementKind::Text;
    return UIElementKind::Container;
}

[[nodiscard]] f32 DefaultHeightForTag(StrView tag) noexcept {
    if (tag == "h1") return static_cast<f32>(kHeadingH1Size);
    if (tag == "h2") return static_cast<f32>(kHeadingH2Size);
    if (tag == "h3") return static_cast<f32>(kHeadingH3Size);
    if (tag == "span" || tag == "p") return kDefaultTextHeight;
    return 0.0f;
}

void AssignAttribute(RmlElementInfo& info, StrView name, StrView value) {
    if (name == "id")
        info.id = Str{value};
    else if (name == "class")
        info.classes = Str{value};
    else if (name == "src")
        info.sprite = Str{value};
    else if (name == "style")
        info.inline_style = Str{value};
    else if (name == "data-if")
        info.visible_if = Str{value};
}

void SkipWs(StrView s, usize& pos) noexcept {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos])) != 0) ++pos;
}

[[nodiscard]] Expected<bool, Str> ParseNextAttribute(StrView s, usize& pos, RmlElementInfo& info) {
    SkipWs(s, pos);
    if (pos >= s.size()) return false;
    const usize name_start = pos;
    while (pos < s.size() && s[pos] != '=' && std::isspace(static_cast<unsigned char>(s[pos])) == 0) ++pos;
    const Str name = ToLowerAscii(s.substr(name_start, pos - name_start));
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '=') return true;
    ++pos;
    SkipWs(s, pos);
    if (pos >= s.size() || (s[pos] != '"' && s[pos] != '\'')) {
        return std::unexpected(Str{"expected quoted attribute value in RML"});
    }
    const char quote = s[pos++];
    const usize val_start = pos;
    const usize val_end = s.find(quote, pos);
    if (val_end == StrView::npos) return std::unexpected(Str{"unterminated attribute quote in RML"});
    AssignAttribute(info, name, s.substr(val_start, val_end - val_start));
    pos = val_end + 1u;
    return true;
}

[[nodiscard]] Expected<RmlElementInfo, Str> ParseStartTag(StrView raw) {
    RmlElementInfo info{};
    StrView s = TrimWs(raw);
    if (!s.empty() && s.back() == '/') {
        info.self_closing = true;
        s.remove_suffix(1u);
        s = TrimWs(s);
    }
    usize pos = 0u;
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos])) == 0) ++pos;
    if (pos == 0u) return std::unexpected(Str{"empty RML tag name"});
    info.tag = ToLowerAscii(s.substr(0u, pos));
    while (pos < s.size()) {
        const auto next = ParseNextAttribute(s, pos, info);
        if (!next) return std::unexpected(next.error());
        if (!*next) break;
    }
    return info;
}

void AppendTextChild(UIDocumentNode& parent, StrView text) {
    const Str norm = NormalizeInterpolation(text);
    if (norm.empty()) return;
    if (parent.kind == UIElementKind::Text || parent.kind == UIElementKind::Panel) {
        if (!parent.text.empty()) parent.text.push_back(' ');
        parent.text.append(norm);
        return;
    }
    UIDocumentNode txt{};
    txt.kind = UIElementKind::Text;
    txt.text = norm;
    txt.color = kDefaultTextFg;
    txt.style.height = kDefaultTextHeight;
    parent.children.push_back(std::move(txt));
}

struct RmlParserState {
    std::vector<StyleRule> rules;
    std::vector<Str> open_tags;
    std::vector<UIDocumentNode*> node_stack;
    bool in_head = false;
    bool in_style = false;
};

[[nodiscard]] bool IsMetadataTag(StrView tag) noexcept {
    return tag == "rml" || tag == "link" || tag == "meta" || tag == "title";
}

[[nodiscard]] Expected<void, Str> HandleClosingTag(RmlParserState& st, StrView name_raw) {
    const Str name = ToLowerAscii(TrimWs(name_raw));
    if (st.open_tags.empty() || st.open_tags.back() != name) {
        return std::unexpected(Str{"mismatched closing tag in RML: </"} + name + ">");
    }
    st.open_tags.pop_back();
    if (name == "style")
        st.in_style = false;
    else if (name == "head")
        st.in_head = false;
    else if (!st.node_stack.empty() && !IsMetadataTag(name)) {
        st.node_stack.pop_back();
    }
    return {};
}

[[nodiscard]] bool HandleHeaderOrMetaTag(RmlParserState& st, const RmlElementInfo& info) {
    const bool is_meta = info.tag == "head" || info.tag == "style" || IsMetadataTag(info.tag) || st.in_head;
    if (!is_meta) return false;
    if (!info.self_closing) {
        st.open_tags.push_back(info.tag);
        if (info.tag == "head")
            st.in_head = true;
        else if (info.tag == "style")
            st.in_style = true;
    }
    return true;
}

[[nodiscard]] UIDocumentNode BuildDocumentNode(const RmlElementInfo& info, Span<const StyleRule> rules) {
    UIDocumentNode node{};
    node.id = info.id;
    node.kind = KindForTag(info.tag);
    node.sprite = info.sprite;
    node.visible_if = info.visible_if;
    node.style.height = DefaultHeightForTag(info.tag);
    if (info.tag == "body") node.style.direction = FlexDirection::Column;
    ApplyStyles(node, info, rules);
    return node;
}

[[nodiscard]] Expected<void, Str> HandleOpeningTag(RmlParserState& st, StrView raw, UIDocument& doc) {
    auto info_res = ParseStartTag(raw);
    if (!info_res) return std::unexpected(info_res.error());
    const RmlElementInfo& info = *info_res;
    if (HandleHeaderOrMetaTag(st, info)) return {};
    if (st.node_stack.size() >= kMaxUITreeDepth) return std::unexpected(Str{"RML tree exceeds max depth"});
    UIDocumentNode node = BuildDocumentNode(info, st.rules);
    UIDocumentNode* inserted = nullptr;
    if (st.node_stack.empty()) {
        doc.root = std::move(node);
        inserted = &doc.root;
    } else {
        st.node_stack.back()->children.push_back(std::move(node));
        inserted = &st.node_stack.back()->children.back();
    }
    if (!info.self_closing) {
        st.node_stack.push_back(inserted);
        st.open_tags.push_back(info.tag);
    }
    return {};
}

void ConsumeTextChunk(RmlParserState& st, StrView chunk) {
    if (chunk.empty()) return;
    if (st.in_style) {
        ParseStyleBlock(chunk, st.rules);
    } else if (!st.in_head && !st.node_stack.empty()) {
        AppendTextChild(*st.node_stack.back(), chunk);
    }
}

[[nodiscard]] Expected<usize, Str> ConsumeTagOrComment(RmlParserState& st, StrView rml, usize lt, UIDocument& doc) {
    if (rml.substr(lt).starts_with("<!--")) {
        constexpr usize kCommentOpenLen = 4u;
        constexpr usize kCommentCloseLen = 3u;
        const usize end_c = rml.find("-->", lt + kCommentOpenLen);
        if (end_c == StrView::npos) return std::unexpected(Str{"unterminated comment in RML"});
        return end_c + kCommentCloseLen;
    }
    const usize gt = rml.find('>', lt + 1u);
    if (gt == StrView::npos) return std::unexpected(Str{"unterminated tag in RML"});
    const StrView inside = rml.substr(lt + 1u, gt - lt - 1u);
    const auto res = !inside.empty() && inside.front() == '/' ? HandleClosingTag(st, inside.substr(1u))
                                                              : HandleOpeningTag(st, inside, doc);
    if (!res) return std::unexpected(res.error());
    return gt + 1u;
}

} // namespace

Expected<UIDocument, Str> ParseUiDocumentRml(StrView rml_markup) {
    if (TrimWs(rml_markup).empty()) return std::unexpected(Str{"empty RML document"});
    UIDocument doc{};
    doc.schema = kUIDocumentSchemaVersion;
    RmlParserState st{};
    usize pos = 0u;
    while (pos < rml_markup.size()) {
        const usize lt = rml_markup.find('<', pos);
        if (lt == StrView::npos) {
            ConsumeTextChunk(st, rml_markup.substr(pos));
            break;
        }
        ConsumeTextChunk(st, rml_markup.substr(pos, lt - pos));
        const auto next_pos = ConsumeTagOrComment(st, rml_markup, lt, doc);
        if (!next_pos) return std::unexpected(next_pos.error());
        pos = *next_pos;
    }
    if (!st.open_tags.empty()) {
        return std::unexpected(Str{"unclosed tag in RML: <"} + st.open_tags.back() + ">");
    }
    return doc;
}

} // namespace client
