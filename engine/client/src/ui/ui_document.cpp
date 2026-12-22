#include <engine/client/ui_document.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string>
#include <toml++/toml.hpp>
#include <utility>

namespace engine::client {

namespace {

[[nodiscard]] StrView trim_ws(StrView s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1u);
    }
    return s;
}

[[nodiscard]] bool parse_i64(StrView s, i64& out) noexcept {
    s = trim_ws(s);
    if (s.empty()) return false;
    const char* end = s.data() + s.size();
    auto res =
        std::from_chars(s.data(), end, out); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    return res.ec == std::errc{} && res.ptr == end;
}

[[nodiscard]] bool parse_f64(StrView s, f64& out) noexcept {
    s = trim_ws(s);
    if (s.empty()) return false;
    const char* end = s.data() + s.size();
    auto res =
        std::from_chars(s.data(), end, out); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    return res.ec == std::errc{} && res.ptr == end && std::isfinite(out);
}

[[nodiscard]] bool value_is_truthy(const UiDataValue& v) noexcept {
    if (std::holds_alternative<std::monostate>(v)) return false;
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* i = std::get_if<i64>(&v)) return *i != 0;
    if (const auto* f = std::get_if<f64>(&v)) return *f != 0.0;
    if (const auto* s = std::get_if<Str>(&v)) return !s->empty();
    return false;
}

[[nodiscard]] UiDataValue parse_literal_or_lookup(const UiDataStore& store, StrView token) {
    token = trim_ws(token);
    if (token.empty() || token == "null") return std::monostate{};
    if (token == "true") return true;
    if (token == "false") return false;
    if (token.size() >= 2u &&
        ((token.front() == '"' && token.back() == '"') || (token.front() == '\'' && token.back() == '\''))) {
        return Str{token.substr(1u, token.size() - 2u)};
    }
    i64 iv = 0;
    if (parse_i64(token, iv)) return iv;
    f64 fv = 0.0;
    if (parse_f64(token, fv)) return fv;
    if (const UiDataValue* found = store.get(token)) return *found;
    return std::monostate{};
}

[[nodiscard]] Opt<f64> as_number(const UiDataValue& v) noexcept {
    if (const auto* i = std::get_if<i64>(&v)) return static_cast<f64>(*i);
    if (const auto* f = std::get_if<f64>(&v)) return *f;
    return std::nullopt;
}

[[nodiscard]] bool compare_equal(const UiDataValue& a, const UiDataValue& b) noexcept {
    if (a.index() == b.index()) {
        if (std::holds_alternative<std::monostate>(a)) return true;
        if (const auto* ba = std::get_if<bool>(&a)) return *ba == *std::get_if<bool>(&b);
        if (const auto* ia = std::get_if<i64>(&a)) return *ia == *std::get_if<i64>(&b);
        if (const auto* fa = std::get_if<f64>(&a)) return *fa == *std::get_if<f64>(&b);
        if (const auto* sa = std::get_if<Str>(&a)) return *sa == *std::get_if<Str>(&b);
    }
    const auto na = as_number(a);
    const auto nb = as_number(b);
    if (na.has_value() && nb.has_value()) return *na == *nb;
    return false;
}

[[nodiscard]] bool apply_cmp_op(StrView op, const UiDataValue& lhs, const UiDataValue& rhs) noexcept {
    if (op == "==") return compare_equal(lhs, rhs);
    if (op == "!=") return !compare_equal(lhs, rhs);
    const auto nl = as_number(lhs);
    const auto nr = as_number(rhs);
    if (!nl.has_value() || !nr.has_value()) return false;
    if (op == "<") return *nl < *nr;
    if (op == "<=") return *nl <= *nr;
    if (op == ">") return *nl > *nr;
    if (op == ">=") return *nl >= *nr;
    return false;
}

[[nodiscard]] bool eval_atom(const UiDataStore& store, StrView atom) {
    atom = trim_ws(atom);
    if (atom.empty()) return false;
    bool negate = false;
    while (!atom.empty() && atom.front() == '!') {
        negate = !negate;
        atom.remove_prefix(1u);
        atom = trim_ws(atom);
    }
    constexpr std::array<StrView, 6> kOps{"==", "!=", "<=", ">=", "<", ">"};
    for (const StrView op : kOps) {
        const usize pos = atom.find(op);
        if (pos == StrView::npos) continue;
        const UiDataValue lhs = parse_literal_or_lookup(store, atom.substr(0u, pos));
        const UiDataValue rhs = parse_literal_or_lookup(store, atom.substr(pos + op.size()));
        const bool res = apply_cmp_op(op, lhs, rhs);
        return negate ? !res : res;
    }
    const UiDataValue val = parse_literal_or_lookup(store, atom);
    const bool truthy = value_is_truthy(val);
    return negate ? !truthy : truthy;
}

[[nodiscard]] bool eval_and_clause(const UiDataStore& store, StrView clause) {
    usize pos = 0u;
    while (pos <= clause.size()) {
        const usize next = clause.find("&&", pos);
        const StrView part = next == StrView::npos ? clause.substr(pos) : clause.substr(pos, next - pos);
        if (!eval_atom(store, part)) return false;
        if (next == StrView::npos) break;
        pos = next + 2u;
    }
    return true;
}

[[nodiscard]] Opt<u8> hex_byte(StrView s) noexcept {
    u8 val = 0u;
    const char* end = s.data() + 2u;
    auto res =
        std::from_chars(s.data(), end, val, 16); // NOLINT(bugprone-suspicious-stringview-data-usage) -- bounded by end
    if (res.ec != std::errc{} || res.ptr != end) return std::nullopt;
    return val;
}

[[nodiscard]] Opt<Vec4> parse_hex_color(StrView hex) noexcept {
    if (hex.empty() || hex.front() != '#') return std::nullopt;
    hex.remove_prefix(1u);
    if (hex.size() != 6u && hex.size() != 8u) return std::nullopt;
    const auto r = hex_byte(hex.substr(0u, 2u));
    const auto g = hex_byte(hex.substr(2u, 2u));
    const auto b = hex_byte(hex.substr(4u, 2u));
    const Opt<u8> a = hex.size() == 8u ? hex_byte(hex.substr(6u, 2u)) : Opt<u8>{255u};
    if (!r || !g || !b || !a) return std::nullopt;
    constexpr f32 kInv = 1.0f / 255.0f;
    return Vec4{static_cast<f32>(*r) * kInv, static_cast<f32>(*g) * kInv, static_cast<f32>(*b) * kInv,
                static_cast<f32>(*a) * kInv};
}

[[nodiscard]] Expected<Vec4, Str> parse_color_node(const toml::node& node) {
    if (const auto* s = node.as_string()) {
        if (const auto c = parse_hex_color(s->get())) return *c;
        return std::unexpected(Str{"invalid hex color (expected #RRGGBB or #RRGGBBAA)"});
    }
    if (const auto* arr = node.as_array()) {
        if (arr->size() != 3u && arr->size() != 4u) {
            return std::unexpected(Str{"color array must have 3 or 4 floats"});
        }
        std::array<f32, 4> rgba{1.0f, 1.0f, 1.0f, 1.0f};
        for (usize i = 0u; i < arr->size(); ++i) {
            const auto v = (*arr)[i].value<f64>();
            if (!v.has_value() || !std::isfinite(*v)) {
                return std::unexpected(Str{"color array elements must be finite numbers"});
            }
            rgba[i] = std::clamp(static_cast<f32>(*v), 0.0f, 1.0f);
        }
        return Vec4{rgba[0], rgba[1], rgba[2], rgba[3]};
    }
    return std::unexpected(Str{"color must be a hex string or float array"});
}

[[nodiscard]] Expected<UiElementKind, Str> parse_kind(StrView s) {
    if (s == "container") return UiElementKind::Container;
    if (s == "panel") return UiElementKind::Panel;
    if (s == "text") return UiElementKind::Text;
    if (s == "markdown") return UiElementKind::Markdown;
    if (s == "sprite") return UiElementKind::Sprite;
    if (s == "spacer") return UiElementKind::Spacer;
    return std::unexpected(Str{"unknown UI element kind: "} + Str{s});
}

[[nodiscard]] Expected<FlexDirection, Str> parse_direction(StrView s) {
    if (s == "row") return FlexDirection::Row;
    if (s == "column") return FlexDirection::Column;
    return std::unexpected(Str{"unknown direction: "} + Str{s});
}

[[nodiscard]] Expected<FlexJustify, Str> parse_justify(StrView s) {
    if (s == "start") return FlexJustify::Start;
    if (s == "center") return FlexJustify::Center;
    if (s == "end") return FlexJustify::End;
    if (s == "space_between") return FlexJustify::SpaceBetween;
    return std::unexpected(Str{"unknown justify: "} + Str{s});
}

[[nodiscard]] Expected<FlexAlign, Str> parse_align(StrView s) {
    if (s == "start") return FlexAlign::Start;
    if (s == "center") return FlexAlign::Center;
    if (s == "end") return FlexAlign::End;
    if (s == "stretch") return FlexAlign::Stretch;
    return std::unexpected(Str{"unknown align: "} + Str{s});
}

[[nodiscard]] Expected<UiViewState, Str> parse_view_state(StrView s) {
    if (s == "hidden") return UiViewState::Hidden;
    if (s == "entering") return UiViewState::Entering;
    if (s == "visible") return UiViewState::Visible;
    if (s == "focused") return UiViewState::Focused;
    if (s == "disabled") return UiViewState::Disabled;
    if (s == "exiting") return UiViewState::Exiting;
    return std::unexpected(Str{"unknown initial_state: "} + Str{s});
}

void read_opt_f32(const toml::table& tbl, StrView key, f32& dst) noexcept {
    if (const auto v = tbl[key].value<f64>(); v.has_value() && std::isfinite(*v)) {
        dst = static_cast<f32>(*v);
    }
}

[[nodiscard]] Expected<void, Str> parse_style_fields(const toml::table& tbl, UiStyle& style) {
    if (const auto v = tbl["direction"].value<std::string_view>()) {
        auto parsed = parse_direction(*v);
        if (!parsed) return std::unexpected(parsed.error());
        style.direction = *parsed;
    }
    if (const auto v = tbl["justify"].value<std::string_view>()) {
        auto parsed = parse_justify(*v);
        if (!parsed) return std::unexpected(parsed.error());
        style.justify = *parsed;
    }
    if (const auto v = tbl["align"].value<std::string_view>()) {
        auto parsed = parse_align(*v);
        if (!parsed) return std::unexpected(parsed.error());
        style.align = *parsed;
    }
    read_opt_f32(tbl, "width", style.width);
    read_opt_f32(tbl, "height", style.height);
    read_opt_f32(tbl, "min_width", style.min_width);
    read_opt_f32(tbl, "max_width", style.max_width);
    read_opt_f32(tbl, "min_height", style.min_height);
    read_opt_f32(tbl, "max_height", style.max_height);
    read_opt_f32(tbl, "flex_grow", style.flex_grow);
    read_opt_f32(tbl, "flex_shrink", style.flex_shrink);
    read_opt_f32(tbl, "padding", style.padding);
    read_opt_f32(tbl, "gap", style.gap);
    read_opt_f32(tbl, "aspect_ratio", style.aspect_ratio);
    return {};
}

[[nodiscard]] Expected<UiDocumentNode, Str> parse_doc_node(const toml::table& tbl, usize depth);

[[nodiscard]] Expected<void, Str> parse_doc_children(const toml::table& tbl, usize depth,
                                                     std::vector<UiDocumentNode>& out) {
    const auto* children = tbl["children"].as_array();
    if (children == nullptr) return {};
    out.reserve(children->size());
    for (const toml::node& entry : *children) {
        const auto* child_tbl = entry.as_table();
        if (child_tbl == nullptr) return std::unexpected(Str{"UI child entry must be a table"});
        auto child = parse_doc_node(*child_tbl, depth + 1u);
        if (!child) return std::unexpected(child.error());
        out.push_back(std::move(*child));
    }
    return {};
}

[[nodiscard]] Expected<UiDocumentNode, Str> parse_doc_node(const toml::table& tbl, usize depth) {
    if (depth > kMaxUiTreeDepth) return std::unexpected(Str{"UI document exceeds maximum nesting depth"});

    UiDocumentNode node{};
    if (const auto v = tbl["id"].value<std::string_view>()) node.id = Str{*v};
    if (const auto v = tbl["kind"].value<std::string_view>()) {
        auto k = parse_kind(*v);
        if (!k) return std::unexpected(k.error());
        node.kind = *k;
    }
    if (auto ok = parse_style_fields(tbl, node.style); !ok) return std::unexpected(ok.error());
    if (const auto v = tbl["text"].value<std::string_view>()) node.text = Str{*v};
    if (const auto v = tbl["sprite"].value<std::string_view>()) node.sprite = Str{*v};
    if (const auto v = tbl["visible_if"].value<std::string_view>()) node.visible_if = Str{*v};
    if (const auto* color_node = tbl.get("color")) {
        auto c = parse_color_node(*color_node);
        if (!c) return std::unexpected(c.error());
        node.color = *c;
    }
    if (const auto v = tbl["initial_state"].value<std::string_view>()) {
        auto st = parse_view_state(*v);
        if (!st) return std::unexpected(st.error());
        node.initial_state = *st;
    }
    if (auto ok = parse_doc_children(tbl, depth, node.children); !ok) return std::unexpected(ok.error());
    return node;
}

void build_filtered_tree(const UiDocumentNode& src, const UiDataStore& store, UiNode& out_layout,
                         std::vector<UiBoundElement>& out_elements, std::vector<usize>& out_elem_indices) {
    out_layout.id = StrId{src.id};
    out_layout.style = src.style;
    out_elements.push_back(UiBoundElement{
        .id = src.id,
        .kind = src.kind,
        .rect = {},
        .text = store.interpolate(src.text),
        .sprite = store.interpolate(src.sprite),
        .color = src.color,
        .state = src.initial_state,
    });
    const usize elem_idx = out_elements.size() - 1u;
    out_elem_indices.push_back(elem_idx);
    out_layout.children.reserve(src.children.size());
    for (const UiDocumentNode& child : src.children) {
        if (!child.visible_if.empty() && !store.evaluate_condition(child.visible_if)) continue;
        if (child.initial_state == UiViewState::Hidden) continue;
        out_layout.children.emplace_back();
        build_filtered_tree(child, store, out_layout.children.back(), out_elements, out_elem_indices);
    }
}

void sync_rects(const UiNode& node, std::vector<UiBoundElement>& elements, const std::vector<usize>& elem_indices,
                usize& cursor) {
    if (cursor < elem_indices.size()) {
        elements[elem_indices[cursor++]].rect = node.computed;
    }
    for (const UiNode& child : node.children) {
        sync_rects(child, elements, elem_indices, cursor);
    }
}

} // namespace

// --- UiDataStore ---

bool UiDataStore::set(StrView key, UiDataValue value) {
    if (key.empty()) return false;
    auto it = values_.find(key);
    if (it != values_.end() && it->second == value) return false;
    if (it != values_.end()) {
        it->second = std::move(value);
        ++revision_;
        notify_observers(key, it->second);
        return true;
    }
    auto [inserted, ok] = values_.emplace(Str{key}, std::move(value));
    (void)ok;
    ++revision_;
    notify_observers(key, inserted->second);
    return true;
}

bool UiDataStore::erase(StrView key) {
    if (key.empty()) return false;
    const auto it = values_.find(key);
    if (it == values_.end()) return false;
    values_.erase(it);
    ++revision_;
    const UiDataValue empty{};
    notify_observers(key, empty);
    return true;
}

const UiDataValue* UiDataStore::get(StrView key) const noexcept {
    const auto it = values_.find(key);
    return it == values_.end() ? nullptr : &it->second;
}

Opt<bool> UiDataStore::get_bool(StrView key) const noexcept {
    const UiDataValue* v = get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* b = std::get_if<bool>(v)) return *b;
    return std::nullopt;
}

Opt<i64> UiDataStore::get_int(StrView key) const noexcept {
    const UiDataValue* v = get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* i = std::get_if<i64>(v)) return *i;
    return std::nullopt;
}

Opt<f64> UiDataStore::get_float(StrView key) const noexcept {
    const UiDataValue* v = get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* f = std::get_if<f64>(v)) return *f;
    return std::nullopt;
}

Opt<StrView> UiDataStore::get_string(StrView key) const noexcept {
    const UiDataValue* v = get(key);
    if (v == nullptr) return std::nullopt;
    if (const auto* s = std::get_if<Str>(v)) return StrView{*s};
    return std::nullopt;
}

UiObserverHandle UiDataStore::subscribe(StrView key, UiDataObserver observer) {
    if (!observer) return {};
    const u64 id = next_observer_id_++;
    observers_.push_back(ObserverEntry{.id = id, .key = Str{key}, .fn = std::move(observer)});
    return UiObserverHandle{.id = id};
}

bool UiDataStore::unsubscribe(UiObserverHandle handle) {
    if (!handle.is_valid()) return false;
    const auto it = std::ranges::find_if(observers_, [handle](const ObserverEntry& e) { return e.id == handle.id; });
    if (it == observers_.end()) return false;
    observers_.erase(it);
    return true;
}

void UiDataStore::notify_observers(StrView key, const UiDataValue& value) {
    if (observers_.empty()) return;
    const auto snapshot = observers_;
    for (const ObserverEntry& entry : snapshot) {
        if (entry.fn && (entry.key.empty() || entry.key == key)) {
            entry.fn(key, value);
        }
    }
}

Str UiDataStore::format_value(const UiDataValue& value) {
    if (std::holds_alternative<std::monostate>(value)) return {};
    if (const auto* b = std::get_if<bool>(&value)) return *b ? Str{"true"} : Str{"false"};
    if (const auto* i = std::get_if<i64>(&value)) return std::to_string(*i);
    if (const auto* f = std::get_if<f64>(&value)) return std::to_string(*f);
    if (const auto* s = std::get_if<Str>(&value)) return *s;
    return {};
}

Str UiDataStore::interpolate(StrView text) const {
    Str out;
    out.reserve(text.size());
    usize pos = 0u;
    while (pos < text.size()) {
        if (pos + 2u < text.size() && text[pos] == '$' && text[pos + 1u] == '$' && text[pos + 2u] == '{') {
            out.append("${");
            pos += 3u;
            continue;
        }
        if (pos + 1u < text.size() && text[pos] == '$' && text[pos + 1u] == '{') {
            const usize close = text.find('}', pos + 2u);
            if (close == StrView::npos) {
                out.append(text.substr(pos));
                break;
            }
            const StrView inner = text.substr(pos + 2u, close - (pos + 2u));
            const usize bar = inner.find('|');
            const StrView key = bar == StrView::npos ? inner : inner.substr(0u, bar);
            const StrView fallback = bar == StrView::npos ? StrView{} : inner.substr(bar + 1u);
            if (const UiDataValue* found = get(key);
                found != nullptr && !std::holds_alternative<std::monostate>(*found)) {
                out.append(format_value(*found));
            } else {
                out.append(fallback);
            }
            pos = close + 1u;
            continue;
        }
        out.push_back(text[pos++]);
    }
    return out;
}

bool UiDataStore::evaluate_condition(StrView expr) const {
    expr = trim_ws(expr);
    if (expr.empty()) return false;
    usize pos = 0u;
    while (pos <= expr.size()) {
        const usize next = expr.find("||", pos);
        const StrView part = next == StrView::npos ? expr.substr(pos) : expr.substr(pos, next - pos);
        if (eval_and_clause(*this, part)) return true;
        if (next == StrView::npos) break;
        pos = next + 2u;
    }
    return false;
}

// --- Explicit UiViewState FSM ---

bool can_transition_ui_state(UiViewState from, UiViewState to) noexcept {
    constexpr auto bit = [](UiViewState s) constexpr noexcept -> u8 {
        return static_cast<u8>(1u << static_cast<u8>(s));
    };
    constexpr std::array<u8, 6> kAllowed{
        static_cast<u8>(bit(UiViewState::Entering) | bit(UiViewState::Visible)),                           // Hidden
        static_cast<u8>(bit(UiViewState::Visible) | bit(UiViewState::Exiting) | bit(UiViewState::Hidden)), // Entering
        static_cast<u8>(bit(UiViewState::Focused) | bit(UiViewState::Disabled) | bit(UiViewState::Exiting) |
                        bit(UiViewState::Hidden)), // Visible
        static_cast<u8>(bit(UiViewState::Visible) | bit(UiViewState::Disabled) | bit(UiViewState::Exiting) |
                        bit(UiViewState::Hidden)),                                                         // Focused
        static_cast<u8>(bit(UiViewState::Visible) | bit(UiViewState::Exiting) | bit(UiViewState::Hidden)), // Disabled
        bit(UiViewState::Hidden),                                                                          // Exiting
    };
    const auto f = static_cast<usize>(from);
    if (f >= kAllowed.size()) return false;
    return (kAllowed[f] & bit(to)) != 0u;
}

bool UiViewFsm::transition_to(UiViewState next) noexcept {
    if (!can_transition_ui_state(state_, next)) return false;
    state_ = next;
    ++transition_count_;
    return true;
}

// --- TOML Document Loader & Integration ---

Expected<UiDocument, Str> parse_ui_document_toml(StrView toml_text) {
    toml::table doc_tbl;
    try {
        doc_tbl = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return std::unexpected(Str{"TOML parse error: "} + Str{err.description()});
    }
    const auto schema = doc_tbl["schema"].value<i64>();
    if (!schema.has_value() || *schema != kUiDocumentSchemaVersion) {
        return std::unexpected(Str{"UI document requires schema = 1"});
    }
    const auto* root_tbl = doc_tbl["root"].as_table();
    if (root_tbl == nullptr) return std::unexpected(Str{"UI document missing [root] table"});

    auto root = parse_doc_node(*root_tbl, 0u);
    if (!root) return std::unexpected(root.error());
    return UiDocument{.schema = *schema, .root = std::move(*root)};
}

UiResolvedTree build_ui_tree(const UiDocument& doc, const UiDataStore& store, f32 viewport_w, f32 viewport_h) {
    UiResolvedTree tree{};
    if (!doc.root.visible_if.empty() && !store.evaluate_condition(doc.root.visible_if)) return tree;
    if (doc.root.initial_state == UiViewState::Hidden) return tree;

    std::vector<usize> elem_indices;
    build_filtered_tree(doc.root, store, tree.layout_root, tree.elements, elem_indices);
    compute_flexbox_layout(tree.layout_root, viewport_w, viewport_h);
    usize cursor = 0u;
    sync_rects(tree.layout_root, tree.elements, elem_indices, cursor);
    return tree;
}

usize emit_ui_tree_quads(ArenaUiDrawList& draw_list, const UiResolvedTree& tree, const UiTextureBank& textures,
                         UiMarkdownLayoutCache& md_cache, u32 base_layer) {
    usize emitted = 0u;
    for (const UiBoundElement& el : tree.elements) {
        if (el.state == UiViewState::Hidden || el.rect.w <= 0.0f || el.rect.h <= 0.0f) continue;
        if (el.kind == UiElementKind::Panel) {
            if (draw_list.push_quad(UiDrawQuad{.rect = el.rect, .rgba = el.color, .layer = base_layer})) ++emitted;
        } else if (el.kind == UiElementKind::Sprite) {
            if (const UiSpriteSpec* spec = textures.get_by_name(el.sprite)) {
                emitted += emit_sprite_quads(draw_list, *spec, el.rect, el.color, base_layer + 1u);
            }
        } else if (el.kind == UiElementKind::Markdown && !el.text.empty()) {
            const MarkdownLayout& md = md_cache.get_or_build(el.text, el.rect.w);
            emitted += render_markdown_to_draw_list(draw_list, md, el.rect, base_layer + 2u);
        }
    }
    return emitted;
}

} // namespace engine::client
