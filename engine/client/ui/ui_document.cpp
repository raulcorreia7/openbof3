#include <engine/client/ui_document.hpp>

#include <array>

namespace client {

namespace {

void BuildFilteredTree(const UIDocumentNode& src, const UIDataStore& store, UINode& out_layout,
                       std::vector<UIBoundElement>& out_elements, std::vector<usize>& out_elem_indices) {
    out_layout.id = StrID{src.id};
    out_layout.style = src.style;
    out_elements.push_back(UIBoundElement{
        .id = src.id,
        .kind = src.kind,
        .rect = {},
        .text = store.Interpolate(src.text),
        .sprite = store.Interpolate(src.sprite),
        .color = src.color,
        .state = src.initial_state,
    });
    const usize elem_idx = out_elements.size() - 1u;
    out_elem_indices.push_back(elem_idx);
    out_layout.children.reserve(src.children.size());
    for (const UIDocumentNode& child : src.children) {
        if (!child.visible_if.empty() && !store.EvaluateCondition(child.visible_if)) continue;
        if (child.initial_state == UIViewState::Hidden) continue;
        out_layout.children.emplace_back();
        BuildFilteredTree(child, store, out_layout.children.back(), out_elements, out_elem_indices);
    }
}

void SyncRects(const UINode& node, std::vector<UIBoundElement>& elements, const std::vector<usize>& elem_indices,
               usize& cursor) {
    if (cursor < elem_indices.size()) {
        elements[elem_indices[cursor++]].rect = node.computed;
    }
    for (const UINode& child : node.children) {
        SyncRects(child, elements, elem_indices, cursor);
    }
}

} // namespace

bool CanTransitionUiState(UIViewState from, UIViewState to) noexcept {
    constexpr auto kBit = [](UIViewState s) constexpr noexcept -> u8 {
        return static_cast<u8>(1u << static_cast<u8>(s));
    };
    constexpr std::array<u8, 6> kAllowed{
        static_cast<u8>(kBit(UIViewState::Entering) | kBit(UIViewState::Visible)), // Hidden
        static_cast<u8>(kBit(UIViewState::Visible) | kBit(UIViewState::Exiting) |
                        kBit(UIViewState::Hidden)), // Entering
        static_cast<u8>(kBit(UIViewState::Focused) | kBit(UIViewState::Disabled) | kBit(UIViewState::Exiting) |
                        kBit(UIViewState::Hidden)), // Visible
        static_cast<u8>(kBit(UIViewState::Visible) | kBit(UIViewState::Disabled) | kBit(UIViewState::Exiting) |
                        kBit(UIViewState::Hidden)), // Focused
        static_cast<u8>(kBit(UIViewState::Visible) | kBit(UIViewState::Exiting) |
                        kBit(UIViewState::Hidden)), // Disabled
        kBit(UIViewState::Hidden),                  // Exiting
    };
    const auto f = static_cast<usize>(from);
    if (f >= kAllowed.size()) return false;
    return (kAllowed[f] & kBit(to)) != 0u;
}

bool UIViewFSM::TransitionTo(UIViewState next) noexcept {
    if (!CanTransitionUiState(m_state, next)) return false;
    m_state = next;
    ++m_transition_count;
    return true;
}

UIResolvedTree BuildUiTree(const UIDocument& doc, const UIDataStore& store, f32 viewport_w, f32 viewport_h) {
    UIResolvedTree tree{};
    if (!doc.root.visible_if.empty() && !store.EvaluateCondition(doc.root.visible_if)) return tree;
    if (doc.root.initial_state == UIViewState::Hidden) return tree;

    std::vector<usize> elem_indices;
    BuildFilteredTree(doc.root, store, tree.layout_root, tree.elements, elem_indices);
    ComputeFlexboxLayout(tree.layout_root, viewport_w, viewport_h);
    usize cursor = 0u;
    SyncRects(tree.layout_root, tree.elements, elem_indices, cursor);
    return tree;
}

usize EmitUiTreeQuads(ArenaUIDrawList& draw_list, const UIResolvedTree& tree, const UITextureBank& textures,
                      UIMarkdownLayoutCache& md_cache, u32 base_layer) {
    usize emitted = 0u;
    for (const UIBoundElement& el : tree.elements) {
        if (el.state == UIViewState::Hidden || el.rect.w <= 0.0f || el.rect.h <= 0.0f) continue;
        if (el.kind == UIElementKind::Panel) {
            if (draw_list.PushQuad(UIDrawQuad{.rect = el.rect, .rgba = el.color, .layer = base_layer})) ++emitted;
        } else if (el.kind == UIElementKind::Sprite) {
            if (const UISpriteSpec* spec = textures.GetByName(el.sprite)) {
                emitted += EmitSpriteQuads(draw_list, *spec, el.rect, el.color, base_layer + 1u);
            }
        } else if (el.kind == UIElementKind::Text && !el.text.empty()) {
            const StrView copied = draw_list.CopyText(el.text);
            if (!copied.empty() && draw_list.PushLabel(UIDrawLabel{
                                       .rect = el.rect, .rgba = el.color, .layer = base_layer + 2u, .text = copied})) {
                ++emitted;
            }
        } else if (el.kind == UIElementKind::Markdown && !el.text.empty()) {
            const MarkdownLayout& md = md_cache.GetOrBuild(el.text, el.rect.w);
            emitted += RenderMarkdownToDrawList(draw_list, md, el.rect, base_layer + 2u);
        }
    }
    return emitted;
}

} // namespace client
