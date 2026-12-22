#include <engine/client/ui_document.hpp>

#include <array>

namespace client {

namespace {

void build_filtered_tree(const UIDocumentNode& src, const UIDataStore& store, UINode& out_layout,
                         std::vector<UIBoundElement>& out_elements, std::vector<usize>& out_elem_indices) {
    out_layout.id = StrID{src.id};
    out_layout.style = src.style;
    out_elements.push_back(UIBoundElement{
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
    for (const UIDocumentNode& child : src.children) {
        if (!child.visible_if.empty() && !store.evaluate_condition(child.visible_if)) continue;
        if (child.initial_state == UIViewState::Hidden) continue;
        out_layout.children.emplace_back();
        build_filtered_tree(child, store, out_layout.children.back(), out_elements, out_elem_indices);
    }
}

void sync_rects(const UINode& node, std::vector<UIBoundElement>& elements, const std::vector<usize>& elem_indices,
                usize& cursor) {
    if (cursor < elem_indices.size()) {
        elements[elem_indices[cursor++]].rect = node.computed;
    }
    for (const UINode& child : node.children) {
        sync_rects(child, elements, elem_indices, cursor);
    }
}

} // namespace

bool can_transition_ui_state(UIViewState from, UIViewState to) noexcept {
    constexpr auto bit = [](UIViewState s) constexpr noexcept -> u8 {
        return static_cast<u8>(1u << static_cast<u8>(s));
    };
    constexpr std::array<u8, 6> kAllowed{
        static_cast<u8>(bit(UIViewState::Entering) | bit(UIViewState::Visible)),                           // Hidden
        static_cast<u8>(bit(UIViewState::Visible) | bit(UIViewState::Exiting) | bit(UIViewState::Hidden)), // Entering
        static_cast<u8>(bit(UIViewState::Focused) | bit(UIViewState::Disabled) | bit(UIViewState::Exiting) |
                        bit(UIViewState::Hidden)), // Visible
        static_cast<u8>(bit(UIViewState::Visible) | bit(UIViewState::Disabled) | bit(UIViewState::Exiting) |
                        bit(UIViewState::Hidden)),                                                         // Focused
        static_cast<u8>(bit(UIViewState::Visible) | bit(UIViewState::Exiting) | bit(UIViewState::Hidden)), // Disabled
        bit(UIViewState::Hidden),                                                                          // Exiting
    };
    const auto f = static_cast<usize>(from);
    if (f >= kAllowed.size()) return false;
    return (kAllowed[f] & bit(to)) != 0u;
}

bool UIViewFSM::transition_to(UIViewState next) noexcept {
    if (!can_transition_ui_state(state_, next)) return false;
    state_ = next;
    ++transition_count_;
    return true;
}

UIResolvedTree build_ui_tree(const UIDocument& doc, const UIDataStore& store, f32 viewport_w, f32 viewport_h) {
    UIResolvedTree tree{};
    if (!doc.root.visible_if.empty() && !store.evaluate_condition(doc.root.visible_if)) return tree;
    if (doc.root.initial_state == UIViewState::Hidden) return tree;

    std::vector<usize> elem_indices;
    build_filtered_tree(doc.root, store, tree.layout_root, tree.elements, elem_indices);
    compute_flexbox_layout(tree.layout_root, viewport_w, viewport_h);
    usize cursor = 0u;
    sync_rects(tree.layout_root, tree.elements, elem_indices, cursor);
    return tree;
}

usize emit_ui_tree_quads(ArenaUIDrawList& draw_list, const UIResolvedTree& tree, const UITextureBank& textures,
                         UIMarkdownLayoutCache& md_cache, u32 base_layer) {
    usize emitted = 0u;
    for (const UIBoundElement& el : tree.elements) {
        if (el.state == UIViewState::Hidden || el.rect.w <= 0.0f || el.rect.h <= 0.0f) continue;
        if (el.kind == UIElementKind::Panel) {
            if (draw_list.push_quad(UIDrawQuad{.rect = el.rect, .rgba = el.color, .layer = base_layer})) ++emitted;
        } else if (el.kind == UIElementKind::Sprite) {
            if (const UISpriteSpec* spec = textures.get_by_name(el.sprite)) {
                emitted += emit_sprite_quads(draw_list, *spec, el.rect, el.color, base_layer + 1u);
            }
        } else if (el.kind == UIElementKind::Markdown && !el.text.empty()) {
            const MarkdownLayout& md = md_cache.get_or_build(el.text, el.rect.w);
            emitted += render_markdown_to_draw_list(draw_list, md, el.rect, base_layer + 2u);
        }
    }
    return emitted;
}

} // namespace client
