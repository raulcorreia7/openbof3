#include <engine/client/ui_document.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <toml++/toml.hpp>
#include <utility>

namespace client {

namespace {

constexpr int kHexRadix = 16;
constexpr usize kRgbHexLen = 6u;
constexpr usize kRgbaHexLen = 8u;
constexpr usize kRgbChannelCount = 3u;
constexpr usize kRgbaChannelCount = 4u;

[[nodiscard]] Opt<u8> HexByte(StrView s) noexcept {
    u8 val = 0u;
    const char* end = s.data() + 2u;
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage) bounded by end
    auto res = std::from_chars(s.data(), end, val, kHexRadix);
    if (res.ec != std::errc{} || res.ptr != end) return std::nullopt;
    return val;
}

[[nodiscard]] Opt<Vec4> ParseHexColor(StrView hex) noexcept {
    if (hex.empty() || hex.front() != '#') return std::nullopt;
    hex.remove_prefix(1u);
    if (hex.size() != kRgbHexLen && hex.size() != kRgbaHexLen) return std::nullopt;
    const auto r = HexByte(hex.substr(0u, 2u));
    const auto g = HexByte(hex.substr(2u, 2u));
    const auto b = HexByte(hex.substr(4u, 2u));
    const Opt<u8> a = hex.size() == kRgbaHexLen ? HexByte(hex.substr(6u, 2u)) : Opt<u8>{255u};
    if (!r || !g || !b || !a) return std::nullopt;
    constexpr f32 kInv = 1.0f / 255.0f;
    return Vec4{static_cast<f32>(*r) * kInv, static_cast<f32>(*g) * kInv, static_cast<f32>(*b) * kInv,
                static_cast<f32>(*a) * kInv};
}

[[nodiscard]] Expected<Vec4, Str> ParseColorNode(const toml::node& node) {
    if (const auto* s = node.as_string()) {
        if (const auto c = ParseHexColor(s->get())) return *c;
        return std::unexpected(Str{"invalid hex color (expected #RRGGBB or #RRGGBBAA)"});
    }
    if (const auto* arr = node.as_array()) {
        if (arr->size() != kRgbChannelCount && arr->size() != kRgbaChannelCount) {
            return std::unexpected(Str{"color array must have 3 or 4 floats"});
        }
        std::array<f32, kRgbaChannelCount> rgba{1.0f, 1.0f, 1.0f, 1.0f};
        for (usize i = 0u; i < arr->size(); ++i) {
            const auto v = (*arr)[i].value<f64>();
            if (!v.has_value() || !std::isfinite(*v)) {
                return std::unexpected(Str{"color array elements must be finite numbers"});
            }
            rgba[i] = std::clamp(static_cast<f32>(*v), 0.0f, 1.0f);
        }
        return Vec4{rgba[0], rgba[1], rgba[2], rgba[kRgbChannelCount]};
    }
    return std::unexpected(Str{"color must be a hex string or float array"});
}

[[nodiscard]] Expected<UIElementKind, Str> ParseKind(StrView s) {
    if (s == "container") return UIElementKind::Container;
    if (s == "panel") return UIElementKind::Panel;
    if (s == "text") return UIElementKind::Text;
    if (s == "markdown") return UIElementKind::Markdown;
    if (s == "sprite") return UIElementKind::Sprite;
    if (s == "spacer") return UIElementKind::Spacer;
    return std::unexpected(Str{"unknown UI element kind: "} + Str{s});
}

[[nodiscard]] Expected<FlexDirection, Str> ParseDirection(StrView s) {
    if (s == "row") return FlexDirection::Row;
    if (s == "column") return FlexDirection::Column;
    return std::unexpected(Str{"unknown direction: "} + Str{s});
}

[[nodiscard]] Expected<FlexJustify, Str> ParseJustify(StrView s) {
    if (s == "start") return FlexJustify::Start;
    if (s == "center") return FlexJustify::Center;
    if (s == "end") return FlexJustify::End;
    if (s == "space_between") return FlexJustify::SpaceBetween;
    return std::unexpected(Str{"unknown justify: "} + Str{s});
}

[[nodiscard]] Expected<FlexAlign, Str> ParseAlign(StrView s) {
    if (s == "start") return FlexAlign::Start;
    if (s == "center") return FlexAlign::Center;
    if (s == "end") return FlexAlign::End;
    if (s == "stretch") return FlexAlign::Stretch;
    return std::unexpected(Str{"unknown align: "} + Str{s});
}

[[nodiscard]] Expected<UIViewState, Str> ParseViewState(StrView s) {
    if (s == "hidden") return UIViewState::Hidden;
    if (s == "entering") return UIViewState::Entering;
    if (s == "visible") return UIViewState::Visible;
    if (s == "focused") return UIViewState::Focused;
    if (s == "disabled") return UIViewState::Disabled;
    if (s == "exiting") return UIViewState::Exiting;
    return std::unexpected(Str{"unknown initial_state: "} + Str{s});
}

void ReadOptF32(const toml::table& tbl, StrView key, f32& dst) noexcept {
    if (const auto v = tbl[key].value<f64>(); v.has_value() && std::isfinite(*v)) {
        dst = static_cast<f32>(*v);
    }
}

[[nodiscard]] Expected<void, Str> ParseStyleFields(const toml::table& tbl, UIStyle& style) {
    if (const auto v = tbl["direction"].value<std::string_view>()) {
        auto parsed = ParseDirection(*v);
        if (!parsed) return std::unexpected(parsed.error());
        style.direction = *parsed;
    }
    if (const auto v = tbl["justify"].value<std::string_view>()) {
        auto parsed = ParseJustify(*v);
        if (!parsed) return std::unexpected(parsed.error());
        style.justify = *parsed;
    }
    if (const auto v = tbl["align"].value<std::string_view>()) {
        auto parsed = ParseAlign(*v);
        if (!parsed) return std::unexpected(parsed.error());
        style.align = *parsed;
    }
    ReadOptF32(tbl, "width", style.width);
    ReadOptF32(tbl, "height", style.height);
    ReadOptF32(tbl, "min_width", style.min_width);
    ReadOptF32(tbl, "max_width", style.max_width);
    ReadOptF32(tbl, "min_height", style.min_height);
    ReadOptF32(tbl, "max_height", style.max_height);
    ReadOptF32(tbl, "flex_grow", style.flex_grow);
    ReadOptF32(tbl, "flex_shrink", style.flex_shrink);
    ReadOptF32(tbl, "padding", style.padding);
    ReadOptF32(tbl, "gap", style.gap);
    ReadOptF32(tbl, "aspect_ratio", style.aspect_ratio);
    return {};
}

[[nodiscard]] Expected<UIDocumentNode, Str> ParseDocNode(const toml::table& tbl, usize depth);

[[nodiscard]] Expected<void, Str> ParseDocChildren(const toml::table& tbl, usize depth,
                                                   std::vector<UIDocumentNode>& out) {
    const auto* children = tbl["children"].as_array();
    if (children == nullptr) return {};
    out.reserve(children->size());
    for (const toml::node& entry : *children) {
        const auto* child_tbl = entry.as_table();
        if (child_tbl == nullptr) return std::unexpected(Str{"UI child entry must be a table"});
        auto child = ParseDocNode(*child_tbl, depth + 1u);
        if (!child) return std::unexpected(child.error());
        out.push_back(std::move(*child));
    }
    return {};
}

[[nodiscard]] Expected<UIDocumentNode, Str> ParseDocNode(const toml::table& tbl, usize depth) {
    if (depth > kMaxUITreeDepth) return std::unexpected(Str{"UI document exceeds maximum nesting depth"});

    UIDocumentNode node{};
    if (const auto v = tbl["id"].value<std::string_view>()) node.id = Str{*v};
    if (const auto v = tbl["kind"].value<std::string_view>()) {
        auto k = ParseKind(*v);
        if (!k) return std::unexpected(k.error());
        node.kind = *k;
    }
    if (auto ok = ParseStyleFields(tbl, node.style); !ok) return std::unexpected(ok.error());
    if (const auto v = tbl["text"].value<std::string_view>()) node.text = Str{*v};
    if (const auto v = tbl["sprite"].value<std::string_view>()) node.sprite = Str{*v};
    if (const auto v = tbl["visible_if"].value<std::string_view>()) node.visible_if = Str{*v};
    if (const auto* color_node = tbl.get("color")) {
        auto c = ParseColorNode(*color_node);
        if (!c) return std::unexpected(c.error());
        node.color = *c;
    }
    if (const auto v = tbl["initial_state"].value<std::string_view>()) {
        auto st = ParseViewState(*v);
        if (!st) return std::unexpected(st.error());
        node.initial_state = *st;
    }
    if (auto ok = ParseDocChildren(tbl, depth, node.children); !ok) return std::unexpected(ok.error());
    return node;
}

} // namespace

Expected<UIDocument, Str> ParseUiDocumentToml(StrView toml_text) {
    toml::table doc_tbl;
    try {
        doc_tbl = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return std::unexpected(Str{"TOML parse error: "} + Str{err.description()});
    }
    const auto schema = doc_tbl["schema"].value<i64>();
    if (!schema.has_value() || *schema != kUIDocumentSchemaVersion) {
        return std::unexpected(Str{"UI document requires schema = 1"});
    }
    const auto* root_tbl = doc_tbl["root"].as_table();
    if (root_tbl == nullptr) return std::unexpected(Str{"UI document missing [root] table"});

    auto root = ParseDocNode(*root_tbl, 0u);
    if (!root) return std::unexpected(root.error());
    return UIDocument{.schema = *schema, .root = std::move(*root)};
}

} // namespace client
