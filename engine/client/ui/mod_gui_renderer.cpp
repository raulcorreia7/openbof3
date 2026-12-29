#include <engine/client/ui/mod_gui_renderer.hpp>
#include <engine/core/hash.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <ranges>
#include <utility>

namespace client::ui {
namespace {

constexpr core::f32 kRootPadding = 8.0f, kRootGap = 6.0f, kContainerPadding = 6.0f, kContainerGap = 4.0f;
constexpr core::f32 kDefaultLeafHeight = 28.0f, kLabelPaddingX = 6.0f, kSliderThumbWidth = 8.0f, kScrollBarWidth = 6.0f;
constexpr core::u32 kLayerStepPerDepth = 2u, kMaxLayoutDepth = 64u;
constexpr Vec4 kPanelBg{0.10f, 0.12f, 0.16f, 0.88f}, kTableBg{0.08f, 0.10f, 0.14f, 0.92f};
constexpr Vec4 kScrollTrack{0.18f, 0.21f, 0.27f, 0.75f}, kButtonBg{0.20f, 0.30f, 0.45f, 0.95f};
constexpr Vec4 kButtonFocus{0.32f, 0.48f, 0.70f, 1.0f}, kFocusRing{1.0f, 0.88f, 0.40f, 1.0f};
constexpr Vec4 kButtonDisabled{0.16f, 0.18f, 0.21f, 0.65f}, kTrackBg{0.15f, 0.17f, 0.22f, 0.95f};
constexpr Vec4 kSliderFill{0.30f, 0.60f, 0.90f, 1.0f}, kProgressFill{0.28f, 0.72f, 0.45f, 1.0f};
constexpr Vec4 kThumbColor{0.92f, 0.94f, 0.98f, 1.0f};
constexpr Vec4 kTextColor{0.94f, 0.95f, 0.98f, 1.0f}, kTextDisabled{0.58f, 0.60f, 0.64f, 0.85f};

struct WidgetLookupKey {
    core::StrView owner_pack{}, id{};
    [[nodiscard]] bool operator==(const WidgetLookupKey&) const noexcept = default;
};

struct WidgetLookupKeyHash {
    [[nodiscard]] core::usize operator()(const WidgetLookupKey& k) const noexcept {
        return static_cast<core::usize>(core::Fnv1a64MixU64(core::HashStr64(k.owner_pack), core::HashStr64(k.id)));
    }
};

[[nodiscard]] constexpr bool IsContainerKind(ModWidgetKind k) noexcept {
    return k == ModWidgetKind::Frame || k == ModWidgetKind::Flow || k == ModWidgetKind::Table ||
           k == ModWidgetKind::ScrollPane;
}

[[nodiscard]] constexpr bool IsInteractiveKind(ModWidgetKind k) noexcept {
    return k == ModWidgetKind::Button || k == ModWidgetKind::Slider;
}

[[nodiscard]] constexpr bool PointInRect(const UIRect& r, core::f32 x, core::f32 y) noexcept {
    return x >= r.x && y >= r.y && x <= r.x + r.w && y <= r.y + r.h;
}

[[nodiscard]] core::f64 ClampFiniteValue(core::f64 v, core::f64 lo, core::f64 hi) noexcept {
    if (!std::isfinite(lo)) lo = 0.0;
    if (!std::isfinite(hi) || hi < lo) hi = lo;
    return std::isfinite(v) ? std::clamp(v, lo, hi) : lo;
}

[[nodiscard]] core::f32 NormalizedRatio(core::f64 v, core::f64 lo, core::f64 hi) noexcept {
    if (!std::isfinite(lo) || !std::isfinite(hi) || hi <= lo) return 0.0f;
    return std::clamp(static_cast<core::f32>((ClampFiniteValue(v, lo, hi) - lo) / (hi - lo)), 0.0f, 1.0f);
}

[[nodiscard]] UIStyle StyleForWidget(const ModWidgetNode& n) noexcept {
    UIStyle s{};
    s.width = n.width > 0.0f ? n.width : 0.0f;
    s.height = n.height > 0.0f ? n.height : 0.0f;
    if (IsContainerKind(n.kind)) {
        s.direction = n.kind == ModWidgetKind::Flow ? FlexDirection::Row : FlexDirection::Column;
        s.padding = kContainerPadding;
        s.gap = kContainerGap;
        if (s.height <= 0.0f) s.flex_grow = 1.0f;
    } else if (s.height <= 0.0f) {
        s.height = kDefaultLeafHeight;
    }
    return s;
}

void BuildChildLists(core::Span<const ModWidgetNode> accepted, std::vector<std::vector<core::usize>>& children_of,
                     std::vector<core::usize>& top_level) {
    children_of.assign(accepted.size(), {});
    top_level.clear();
    ankerl::unordered_dense::map<WidgetLookupKey, core::usize, WidgetLookupKeyHash> by_key;
    by_key.reserve(accepted.size());
    for (core::usize i = 0u; i < accepted.size(); ++i) {
        if (!accepted[i].id.empty()) by_key.emplace(WidgetLookupKey{accepted[i].owner_pack, accepted[i].id}, i);
    }
    for (core::usize i = 0u; i < accepted.size(); ++i) {
        const auto& n = accepted[i];
        const auto it = n.parent_id.empty() ? by_key.end() : by_key.find(WidgetLookupKey{n.owner_pack, n.parent_id});
        if (it == by_key.end() || it->second == i || !IsContainerKind(accepted[it->second].kind)) {
            top_level.push_back(i);
        } else {
            children_of[it->second].push_back(i);
        }
    }
}

[[nodiscard]] UINode BuildUINode(core::usize idx, core::Span<const ModWidgetNode> accepted,
                                 const std::vector<std::vector<core::usize>>& children_of,
                                 std::vector<core::u8>& visiting, core::u32 depth) {
    UINode ui{.id = core::StrID{accepted[idx].id}, .style = StyleForWidget(accepted[idx]), .children = {}};
    if (depth >= kMaxLayoutDepth || visiting[idx] != 0u) return ui;
    visiting[idx] = 1u;
    for (const core::usize c : children_of[idx]) {
        if (visiting[c] == 0u) ui.children.push_back(BuildUINode(c, accepted, children_of, visiting, depth + 1u));
    }
    visiting[idx] = 0u;
    return ui;
}

void PushQuad(ArenaUIDrawList& dl, const UIRect& r, const Vec4& rgba, core::u32 layer) {
    (void)dl.PushQuad(UIDrawQuad{.rect = r, .rgba = rgba, .layer = layer});
}

void PushLabel(ArenaUIDrawList& dl, const UIRect& r, core::StrView text, const Vec4& color, core::u32 layer) {
    if (text.empty()) return;
    const core::StrView copied = dl.CopyText(text);
    if (copied.empty()) return;
    const UIRect tr{r.x + kLabelPaddingX, r.y, std::max(0.0f, r.w - 2.0f * kLabelPaddingX), r.h};
    (void)dl.PushLabel(UIDrawLabel{.rect = tr, .rgba = color, .layer = layer, .font_scale = 1.0f, .text = copied});
}

void EmitStyledBox(ArenaUIDrawList& dl, const UIRect& r, const Vec4& bg, core::StrView caption, const Vec4& fg,
                   core::u32 layer, bool focus_ring = false) {
    PushQuad(dl, r, bg, layer);
    if (focus_ring && r.w > 0.0f && r.h > 0.0f) {
        constexpr core::f32 kRing = 1.0f;
        PushQuad(dl, UIRect{r.x, r.y, r.w, kRing}, kFocusRing, layer + 1u);
        PushQuad(dl, UIRect{r.x, r.y + r.h - kRing, r.w, kRing}, kFocusRing, layer + 1u);
        PushQuad(dl, UIRect{r.x, r.y, kRing, r.h}, kFocusRing, layer + 1u);
        PushQuad(dl, UIRect{r.x + r.w - kRing, r.y, kRing, r.h}, kFocusRing, layer + 1u);
    }
    PushLabel(dl, r, caption, fg, layer + 1u);
}

void DrawBarWidget(const ModWidgetNode& n, const UIRect& r, core::u32 layer, bool with_thumb, bool focused,
                   ArenaUIDrawList& dl) {
    const UIRect fill{r.x, r.y, r.w * NormalizedRatio(n.value, n.min_value, n.max_value), r.h};
    EmitStyledBox(dl, r, kTrackBg, {}, kTextColor, layer, with_thumb && focused && n.enabled);
    if (fill.w > 0.0f) PushQuad(dl, fill, with_thumb ? kSliderFill : kProgressFill, layer + 1u);
    if (with_thumb) {
        const core::f32 tx =
            std::clamp(r.x + fill.w - (kSliderThumbWidth * 0.5f), r.x, std::max(r.x, r.x + r.w - kSliderThumbWidth));
        PushQuad(dl, UIRect{tx, r.y, std::min(kSliderThumbWidth, r.w), r.h}, kThumbColor, layer + 1u);
    }
    PushLabel(dl, r, n.caption, n.enabled ? kTextColor : kTextDisabled, layer + 1u);
}

template <class W> [[nodiscard]] ModWidgetEvent MakeEvent(const W& w, ModWidgetEventKind kind) {
    return {.kind = kind,
            .widget_id = w.id,
            .owner_pack = w.owner_pack,
            .generation = w.generation,
            .numeric_value = w.value};
}

void ClearTarget(core::Str& id, core::Str& owner, core::u64& gen) noexcept {
    id.clear();
    owner.clear();
    gen = kBuiltinOverlayGeneration;
}

template <class W> void AssignTarget(core::Str& id, core::Str& owner, core::u64& gen, const W& w) {
    id = w.id;
    owner = w.owner_pack;
    gen = w.generation;
}

} // namespace

core::u64 ModGuiRenderer::ActiveGeneration(core::StrView owner_pack) const noexcept {
    const auto it = std::ranges::find(m_owner_generations, core::StrID{owner_pack}, &OwnerGeneration::pack_key);
    return it == m_owner_generations.end() ? kBuiltinOverlayGeneration : it->generation;
}

void ModGuiRenderer::RecordGeneration(core::StrView owner_pack, core::u64 generation) {
    const core::StrID key{owner_pack};
    if (const auto it = std::ranges::find(m_owner_generations, key, &OwnerGeneration::pack_key);
        it != m_owner_generations.end()) {
        it->generation = std::max(it->generation, generation);
        return;
    }
    m_owner_generations.push_back(OwnerGeneration{key, generation});
}

bool ModGuiRenderer::IsOwnerCurrent(core::StrView owner_pack, core::u64 generation) const noexcept {
    return generation >= ActiveGeneration(owner_pack);
}

bool ModGuiRenderer::IsEventCurrent(const ModWidgetEvent& event) const noexcept {
    return IsOwnerCurrent(event.owner_pack, event.generation);
}

void ModGuiRenderer::SyncOverlays(core::Span<const ModWidgetNode> accepted, OverlayStack& overlays) {
    std::vector<SyncedOverlay> next;
    core::i32 suborder = 0;
    for (const ModWidgetNode& n : accepted) {
        if (std::ranges::find(next, n.owner_pack, &SyncedOverlay::owner_pack) != next.end()) continue;
        const core::u32 pack_id = OwnerPackIdFromName(n.owner_pack);
        core::Str oid{"mod_gui:"};
        oid.append(n.owner_pack.empty() ? core::StrView{"builtin"} : core::StrView{n.owner_pack});
        (void)overlays.PushOverlay(OverlayEntry{
            .id = oid,
            .band = OverlayBand::ModWidgets,
            .owner_pack_id = pack_id,
            .generation = n.generation,
            .suborder = suborder++,
            .visible = true,
            .blocks_lower_input = false,
        });
        next.push_back(SyncedOverlay{std::move(oid), n.owner_pack, pack_id, n.generation});
    }
    for (const SyncedOverlay& prev : m_synced_overlays) {
        if (std::ranges::find(next, prev.overlay_id, &SyncedOverlay::overlay_id) == next.end()) {
            (void)overlays.RemoveOverlay(prev.overlay_id);
        }
    }
    m_synced_overlays = std::move(next);
}

void ModGuiRenderer::EmitSingleWidget(const ModWidgetNode& node, const UIRect& rect, core::u32 layer, bool focused,
                                      ArenaUIDrawList& draw_list) {
    const Vec4 fg = node.enabled ? kTextColor : kTextDisabled;
    switch (node.kind) {
    case ModWidgetKind::Frame:
    case ModWidgetKind::Flow:
        EmitStyledBox(draw_list, rect, kPanelBg, node.caption, kTextColor, layer);
        return;
    case ModWidgetKind::Table:
        EmitStyledBox(draw_list, rect, kTableBg, node.caption, kTextColor, layer);
        return;
    case ModWidgetKind::ScrollPane:
        PushQuad(draw_list, rect, kPanelBg, layer);
        if (const core::f32 bw = std::min(kScrollBarWidth, rect.w); bw > 0.0f) {
            PushQuad(draw_list, UIRect{rect.x + rect.w - bw, rect.y, bw, rect.h}, kScrollTrack, layer + 1u);
        }
        return;
    case ModWidgetKind::Label:
        PushLabel(draw_list, rect, node.caption, fg, layer);
        return;
    case ModWidgetKind::Button: {
        Vec4 bg = kButtonBg;
        if (!node.enabled) {
            bg = kButtonDisabled;
        } else if (focused) {
            bg = kButtonFocus;
        }
        EmitStyledBox(draw_list, rect, bg, node.caption, fg, layer, focused && node.enabled);
        return;
    }
    case ModWidgetKind::Slider:
        DrawBarWidget(node, rect, layer, true, focused, draw_list);
        return;
    case ModWidgetKind::ProgressBar:
        DrawBarWidget(node, rect, layer, false, false, draw_list);
        return;
    }
}

void ModGuiRenderer::EmitDrawCommands(const UINode& root, core::Span<const ModWidgetNode> accepted,
                                      const std::vector<std::vector<core::usize>>& children_of,
                                      const std::vector<core::usize>& top_level, ArenaUIDrawList& draw_list) {
    const core::u32 base_layer = OverlayBandBaseLayer(OverlayBand::ModWidgets);
    const auto emit = [&](auto&& self, const UINode& ui, core::usize idx, core::u32 depth) -> void {
        const ModWidgetNode& n = accepted[idx];
        const bool focused = !m_focused_id.empty() && m_focused_id == n.id && m_focused_owner == n.owner_pack &&
                             m_focused_gen == n.generation;
        EmitSingleWidget(n, ui.computed, base_layer + (depth * kLayerStepPerDepth), focused, draw_list);
        m_widgets.push_back(RenderedWidget{n.id, n.owner_pack, n.generation, n.kind, ui.computed,
                                           ClampFiniteValue(n.value, n.min_value, n.max_value), n.min_value,
                                           std::max(n.min_value, n.max_value), n.visible, n.enabled});
        const core::usize cc = std::min(ui.children.size(), children_of[idx].size());
        for (core::usize i = 0u; i < cc; ++i) self(self, ui.children[i], children_of[idx][i], depth + 1u);
    };
    const core::usize rc = std::min(root.children.size(), top_level.size());
    for (core::usize i = 0u; i < rc; ++i) emit(emit, root.children[i], top_level[i], 0u);
}

void ModGuiRenderer::LayoutAndRender(core::Span<const ModWidgetNode> widgets, core::f32 viewport_w,
                                     core::f32 viewport_h, OverlayStack& overlays, ArenaUIDrawList& draw_list) {
    for (const ModWidgetNode& n : widgets) {
        if (n.visible) RecordGeneration(n.owner_pack, n.generation);
    }
    std::vector<ModWidgetNode> accepted;
    accepted.reserve(widgets.size());
    for (const ModWidgetNode& n : widgets) {
        if (n.visible && IsOwnerCurrent(n.owner_pack, n.generation)) accepted.push_back(n);
    }
    SyncOverlays(accepted, overlays);
    m_input_allowed = overlays.CanReceiveInput(OverlayBand::ModWidgets);
    m_widgets.clear();
    m_widgets.reserve(accepted.size());
    if (accepted.empty()) {
        m_focused_id.clear();
        m_drag_id.clear();
        return;
    }

    std::vector<std::vector<core::usize>> children_of;
    std::vector<core::usize> top_level;
    BuildChildLists(accepted, children_of, top_level);

    UINode root{};
    root.style.direction = FlexDirection::Column;
    root.style.padding = kRootPadding;
    root.style.gap = kRootGap;
    std::vector<core::u8> visiting(accepted.size(), 0u);
    root.children.reserve(top_level.size());
    for (const core::usize idx : top_level)
        root.children.push_back(BuildUINode(idx, accepted, children_of, visiting, 0u));

    ComputeFlexboxLayout(root, std::max(0.0f, viewport_w), std::max(0.0f, viewport_h));
    EmitDrawCommands(root, accepted, children_of, top_level, draw_list);

    if (!m_focused_id.empty() && !FindFocusableIndex(m_focused_id).has_value()) {
        ClearTarget(m_focused_id, m_focused_owner, m_focused_gen);
    }
    if (!m_drag_id.empty() && FindWidgetMutable(m_drag_id) == nullptr) HandlePointerUp();
}

void ModGuiRenderer::InvalidateOwner(core::StrView owner_pack, core::u64 new_generation, OverlayStack* overlays) {
    RecordGeneration(owner_pack, new_generation);
    const core::u64 active = ActiveGeneration(owner_pack);
    std::erase_if(m_widgets, [owner_pack, active](const RenderedWidget& w) noexcept {
        return w.owner_pack == owner_pack && w.generation < active;
    });
    if (m_focused_owner == owner_pack && m_focused_gen < active)
        ClearTarget(m_focused_id, m_focused_owner, m_focused_gen);
    if (m_drag_owner == owner_pack && m_drag_gen < active) HandlePointerUp();
    if (overlays != nullptr) {
        std::erase_if(m_synced_overlays, [owner_pack, active, overlays](const SyncedOverlay& e) {
            if (e.owner_pack != owner_pack || e.generation >= active) return false;
            (void)overlays->RemoveByOwner(e.owner_pack_id, e.generation);
            return true;
        });
    }
}

const ModGuiRenderer::RenderedWidget* ModGuiRenderer::FindWidgetMutable(core::StrView widget_id) const noexcept {
    const auto it = std::ranges::find(m_widgets, widget_id, &RenderedWidget::id);
    return it == m_widgets.end() ? nullptr : &*it;
}

ModGuiRenderer::RenderedWidget* ModGuiRenderer::FindWidgetMutable(core::StrView widget_id) noexcept {
    const auto it = std::ranges::find(m_widgets, widget_id, &RenderedWidget::id);
    return it == m_widgets.end() ? nullptr : &*it;
}

core::Opt<core::usize> ModGuiRenderer::FindFocusableIndex(core::StrView widget_id) const noexcept {
    for (core::usize i = 0u; i < m_widgets.size(); ++i) {
        const RenderedWidget& w = m_widgets[i];
        if (w.id == widget_id && w.visible && w.enabled && IsInteractiveKind(w.kind) &&
            IsOwnerCurrent(w.owner_pack, w.generation)) {
            return i;
        }
    }
    return std::nullopt;
}

core::Opt<ModWidgetEvent> ModGuiRenderer::UpdateSliderFromPointer(RenderedWidget& w, core::f32 x) noexcept {
    if (w.rect.w <= 0.0f) return std::nullopt;
    const core::f64 ratio = std::clamp(static_cast<core::f64>((x - w.rect.x) / w.rect.w), 0.0, 1.0);
    w.value = ClampFiniteValue(w.min_value + ratio * (w.max_value - w.min_value), w.min_value, w.max_value);
    return MakeEvent(w, ModWidgetEventKind::ValueChanged);
}

core::Opt<ModWidgetEvent> ModGuiRenderer::HandlePointerDown(core::f32 x, core::f32 y) {
    if (!m_input_allowed) return std::nullopt;
    for (RenderedWidget& w : std::ranges::reverse_view(m_widgets)) {
        if (!w.visible || !w.enabled || !IsInteractiveKind(w.kind) || !IsOwnerCurrent(w.owner_pack, w.generation) ||
            !PointInRect(w.rect, x, y)) {
            continue;
        }
        AssignTarget(m_focused_id, m_focused_owner, m_focused_gen, w);
        if (w.kind == ModWidgetKind::Button) {
            HandlePointerUp();
            return MakeEvent(w, ModWidgetEventKind::Click);
        }
        AssignTarget(m_drag_id, m_drag_owner, m_drag_gen, w);
        return UpdateSliderFromPointer(w, x);
    }
    HandlePointerUp();
    return std::nullopt;
}

core::Opt<ModWidgetEvent> ModGuiRenderer::HandlePointerMove(core::f32 x, core::f32 /*y*/) {
    if (!m_input_allowed || m_drag_id.empty()) return std::nullopt;
    if (IsOwnerCurrent(m_drag_owner, m_drag_gen)) {
        for (RenderedWidget& w : m_widgets) {
            if (w.id == m_drag_id && w.owner_pack == m_drag_owner && w.generation == m_drag_gen) {
                if (!w.visible || !w.enabled || w.kind != ModWidgetKind::Slider) break;
                return UpdateSliderFromPointer(w, x);
            }
        }
    }
    HandlePointerUp();
    return std::nullopt;
}

void ModGuiRenderer::HandlePointerUp() noexcept {
    ClearTarget(m_drag_id, m_drag_owner, m_drag_gen);
}

void ModGuiRenderer::HandleFocusNext(bool reverse) noexcept {
    std::vector<core::usize> focusable;
    for (core::usize i = 0u; i < m_widgets.size(); ++i) {
        const RenderedWidget& w = m_widgets[i];
        if (w.visible && w.enabled && IsInteractiveKind(w.kind) && IsOwnerCurrent(w.owner_pack, w.generation)) {
            focusable.push_back(i);
        }
    }
    if (focusable.empty()) {
        ClearTarget(m_focused_id, m_focused_owner, m_focused_gen);
        return;
    }
    core::usize pos = 0u;
    if (const core::Opt<core::usize> cur = FindFocusableIndex(m_focused_id)) {
        if (const auto it = std::ranges::find(focusable, *cur); it != focusable.end()) {
            const core::usize i = static_cast<core::usize>(it - focusable.begin());
            if (reverse) {
                pos = (i == 0u) ? (focusable.size() - 1u) : (i - 1u);
            } else {
                pos = (i + 1u) % focusable.size();
            }
        }
    }
    AssignTarget(m_focused_id, m_focused_owner, m_focused_gen, m_widgets[focusable[pos]]);
}

bool ModGuiRenderer::SetFocus(core::StrView widget_id) noexcept {
    const core::Opt<core::usize> idx = FindFocusableIndex(widget_id);
    if (!idx.has_value()) return false;
    AssignTarget(m_focused_id, m_focused_owner, m_focused_gen, m_widgets[*idx]);
    return true;
}

core::Opt<ModWidgetEvent> ModGuiRenderer::HandleConfirm() {
    if (!m_input_allowed || m_focused_id.empty()) return std::nullopt;
    if (!IsOwnerCurrent(m_focused_owner, m_focused_gen)) {
        ClearTarget(m_focused_id, m_focused_owner, m_focused_gen);
        return std::nullopt;
    }
    const core::Opt<core::usize> idx = FindFocusableIndex(m_focused_id);
    if (!idx.has_value() || m_widgets[*idx].kind != ModWidgetKind::Button) return std::nullopt;
    return MakeEvent(m_widgets[*idx], ModWidgetEventKind::Click);
}

void ModGuiRenderer::Clear(OverlayStack* overlays) {
    if (overlays != nullptr) {
        for (const SyncedOverlay& e : m_synced_overlays) (void)overlays->RemoveOverlay(e.overlay_id);
    }
    m_widgets.clear();
    m_synced_overlays.clear();
    ClearTarget(m_focused_id, m_focused_owner, m_focused_gen);
    HandlePointerUp();
}

core::Opt<UIRect> ModGuiRenderer::FindWidgetRect(core::StrView widget_id) const noexcept {
    const RenderedWidget* w = FindWidgetMutable(widget_id);
    return w == nullptr ? std::nullopt : core::Opt<UIRect>{w->rect};
}

core::Opt<core::f64> ModGuiRenderer::WidgetValue(core::StrView widget_id) const noexcept {
    const RenderedWidget* w = FindWidgetMutable(widget_id);
    return w == nullptr ? std::nullopt : core::Opt<core::f64>{w->value};
}

core::StrView ModGuiRenderer::FocusedWidgetId() const noexcept {
    return m_focused_id;
}

} // namespace client::ui
