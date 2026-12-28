#pragma once

// Declarative mod widget layout, rendering into ArenaUIDrawList on OverlayBand::ModWidgets,
// hit-tested pointer and keyboard/gamepad interaction, and generation-scoped invalidation.

#include <engine/client/ui/overlay_stack.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client::ui {

enum class ModWidgetKind : core::u8 {
    Frame = 0u,
    Flow,
    Label,
    Button,
    Slider,
    ProgressBar,
    Table,
    ScrollPane,
};

struct ModWidgetNode {
    core::Str id{};
    core::Str parent_id{};
    core::Str owner_pack{};
    core::u64 generation = kBuiltinOverlayGeneration;
    ModWidgetKind kind = ModWidgetKind::Frame;
    core::Str caption{};
    core::f64 value = 0.0;
    core::f64 min_value = 0.0;
    core::f64 max_value = 1.0;
    core::f32 width = 0.0f;
    core::f32 height = 0.0f;
    bool visible = true;
    bool enabled = true;
};

enum class ModWidgetEventKind : core::u8 {
    Click = 0u,
    ValueChanged,
};

struct ModWidgetEvent {
    ModWidgetEventKind kind = ModWidgetEventKind::Click;
    core::Str widget_id{};
    core::Str owner_pack{};
    core::u64 generation = kBuiltinOverlayGeneration;
    core::f64 numeric_value = 0.0;
};

[[nodiscard]] constexpr core::u32 OwnerPackIdFromName(core::StrView owner_pack) noexcept {
    if (owner_pack.empty()) return kBuiltinOverlayOwnerPackId;
    const core::u32 hash = static_cast<core::u32>(core::HashStr64(owner_pack) & 0xFFFF'FFFFULL);
    return hash == kBuiltinOverlayOwnerPackId ? 1u : hash;
}

class ModGuiRenderer {
public:
    void LayoutAndRender(core::Span<const ModWidgetNode> widgets, core::f32 viewport_w, core::f32 viewport_h,
                         OverlayStack& overlays, ArenaUIDrawList& draw_list);

    void InvalidateOwner(core::StrView owner_pack, core::u64 new_generation, OverlayStack* overlays = nullptr);

    [[nodiscard]] bool IsOwnerCurrent(core::StrView owner_pack, core::u64 generation) const noexcept;
    [[nodiscard]] bool IsEventCurrent(const ModWidgetEvent& event) const noexcept;

    [[nodiscard]] core::Opt<ModWidgetEvent> HandlePointerDown(core::f32 x, core::f32 y);
    [[nodiscard]] core::Opt<ModWidgetEvent> HandlePointerMove(core::f32 x, core::f32 y);
    void HandlePointerUp() noexcept;

    void HandleFocusNext(bool reverse = false) noexcept;
    bool SetFocus(core::StrView widget_id) noexcept;
    [[nodiscard]] core::Opt<ModWidgetEvent> HandleConfirm();

    void Clear(OverlayStack* overlays = nullptr);

    [[nodiscard]] core::Opt<UIRect> FindWidgetRect(core::StrView widget_id) const noexcept;
    [[nodiscard]] core::Opt<core::f64> WidgetValue(core::StrView widget_id) const noexcept;
    [[nodiscard]] core::StrView FocusedWidgetId() const noexcept;
    [[nodiscard]] core::usize WidgetCount() const noexcept { return m_widgets.size(); }
    [[nodiscard]] bool InputAllowed() const noexcept { return m_input_allowed; }

private:
    struct RenderedWidget {
        core::Str id{};
        core::Str owner_pack{};
        core::u64 generation = kBuiltinOverlayGeneration;
        ModWidgetKind kind = ModWidgetKind::Frame;
        UIRect rect{};
        core::f64 value = 0.0;
        core::f64 min_value = 0.0;
        core::f64 max_value = 1.0;
        bool visible = true;
        bool enabled = true;
    };

    struct OwnerGeneration {
        core::StrID pack_key{};
        core::u64 generation = kBuiltinOverlayGeneration;
    };

    struct SyncedOverlay {
        core::Str overlay_id{};
        core::Str owner_pack{};
        core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId;
        core::u64 generation = kBuiltinOverlayGeneration;
    };

    [[nodiscard]] core::u64 ActiveGeneration(core::StrView owner_pack) const noexcept;
    void RecordGeneration(core::StrView owner_pack, core::u64 generation);
    void SyncOverlays(core::Span<const ModWidgetNode> accepted, OverlayStack& overlays);
    [[nodiscard]] const RenderedWidget* FindWidgetMutable(core::StrView widget_id) const noexcept;
    [[nodiscard]] RenderedWidget* FindWidgetMutable(core::StrView widget_id) noexcept;
    [[nodiscard]] core::Opt<core::usize> FindFocusableIndex(core::StrView widget_id) const noexcept;
    [[nodiscard]] core::Opt<ModWidgetEvent> UpdateSliderFromPointer(RenderedWidget& widget, core::f32 x) noexcept;
    void EmitDrawCommands(const UINode& root, core::Span<const ModWidgetNode> accepted,
                          const std::vector<std::vector<core::usize>>& children_of,
                          const std::vector<core::usize>& top_level, ArenaUIDrawList& draw_list);
    void EmitSingleWidget(const ModWidgetNode& node, const UIRect& rect, core::u32 layer, bool focused,
                          ArenaUIDrawList& draw_list) const;

    std::vector<RenderedWidget> m_widgets{};
    std::vector<OwnerGeneration> m_owner_generations{};
    std::vector<SyncedOverlay> m_synced_overlays{};
    core::Str m_focused_id{};
    core::Str m_focused_owner{};
    core::u64 m_focused_gen = kBuiltinOverlayGeneration;
    core::Str m_drag_id{};
    core::Str m_drag_owner{};
    core::u64 m_drag_gen = kBuiltinOverlayGeneration;
    bool m_input_allowed = true;
};

} // namespace client::ui
