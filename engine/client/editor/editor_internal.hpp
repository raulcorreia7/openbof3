#pragma once

#include <engine/client/editor_workspace.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/world.hpp>

#include "overlay_draw.hpp"

#include <vector>

namespace client::detail {

// Shared 4-dock normalized layout bounds matching visual chrome and hit-testing.
inline constexpr core::f32 kToolbarH = 0.048f;
inline constexpr core::f32 kLeftDockW = 0.21f;
inline constexpr core::f32 kRightDockX = 0.77f;
inline constexpr core::f32 kRightDockW = 1.0f - kRightDockX;
inline constexpr core::f32 kBottomDockY = 0.73f;
inline constexpr core::f32 kBottomDockH = 1.0f - kBottomDockY;
inline constexpr core::f32 kCenterDockH = kBottomDockY - kToolbarH;
inline constexpr core::f32 kViewportX = kLeftDockW;
inline constexpr core::f32 kViewportW = kRightDockX - kLeftDockW;
inline constexpr core::f32 kViewportHeaderH = 0.032f;
inline constexpr core::f32 kViewportBodyY = kToolbarH + kViewportHeaderH;
inline constexpr core::f32 kViewportBodyH = kBottomDockY - kViewportBodyY;
inline constexpr core::f32 kDockBorderT = 0.0018f;
inline constexpr core::f32 kTabBarH = 0.038f;
inline constexpr core::f32 kPanelHeaderH = 0.032f;

inline constexpr core::f32 kTextPadX = 0.007f;
inline constexpr core::f32 kButtonTextPadScale = 0.7f;
inline constexpr core::f32 kTextRowH = 0.020f;
inline constexpr core::f32 kTextRowStep = 0.026f;
inline constexpr core::f32 kHeaderTextH = 0.019f;
inline constexpr core::f32 kHeaderTextYOff = 0.007f;

inline constexpr core::Vec4 kEditorBgPanel{0.08f, 0.095f, 0.12f, 0.94f};
inline constexpr core::Vec4 kEditorBgHeader{0.11f, 0.13f, 0.165f, 0.98f};
inline constexpr core::Vec4 kEditorBgToolbar{0.095f, 0.11f, 0.14f, 0.98f};
inline constexpr core::Vec4 kEditorBgButton{0.15f, 0.18f, 0.23f, 0.98f};
inline constexpr core::Vec4 kEditorBgButtonActive{0.18f, 0.42f, 0.68f, 0.98f};
inline constexpr core::Vec4 kEditorBgPlayActive{0.16f, 0.56f, 0.34f, 0.98f};
inline constexpr core::Vec4 kEditorBgPauseActive{0.72f, 0.52f, 0.14f, 0.98f};
inline constexpr core::Vec4 kEditorBgRowSelected{0.18f, 0.34f, 0.56f, 0.94f};
inline constexpr core::Vec4 kEditorBorder{0.24f, 0.30f, 0.38f, 0.95f};
inline constexpr core::Vec4 kEditorAccent{0.34f, 0.68f, 0.96f, 1.0f};
inline constexpr core::Vec4 kEditorTextPrimary{0.93f, 0.96f, 0.99f, 1.0f};
inline constexpr core::Vec4 kEditorTextMuted{0.66f, 0.74f, 0.84f, 1.0f};
inline constexpr core::Vec4 kEditorTextWarn{1.0f, 0.80f, 0.36f, 1.0f};
inline constexpr core::Vec4 kEditorTextError{1.0f, 0.46f, 0.42f, 1.0f};
inline constexpr core::Vec4 kEditorTextOk{0.42f, 0.90f, 0.56f, 1.0f};

struct EditorPanelContext {
    const EditorWorkspace& workspace;
    const EditorSnapshot& snapshot;
    const EditorFrameStats& stats;
    core::u32 width = 0u;
    core::u32 height = 0u;
};

void DrawEditorPanels(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                      std::vector<EditorHitRect>& hit_rects);

void DrawEditorGizmos(sim::RenderFrameOutput& frame, const EditorGizmoFlags& flags, core::u32 selected_entity,
                      const sim::SimWorld* world, core::u32 width, core::u32 height);

[[nodiscard]] bool PointInRect(core::Vec2 pt, core::f32 x, core::f32 y, core::f32 w, core::f32 h) noexcept;

inline void PushEditorButton(sim::RenderFrameOutput& frame, std::vector<EditorHitRect>& hits, core::f32 x, core::f32 y,
                             core::f32 w, core::f32 h, core::Str label, core::Vec4 bg, EditorActionId action,
                             core::u32 payload = 0u) {
    PushQuad(frame, x, y, w, h, bg, kEditorPanelLayer);
    PushQuad(frame, x, y + h - kDockBorderT, w, kDockBorderT, kEditorBorder, kEditorBorderLayer);
    PushLabel(frame, x + kTextPadX * kButtonTextPadScale, y + (h - kHeaderTextH) * 0.5f, kHeaderTextH, std::move(label),
              kEditorTextPrimary, kEditorLabelLayer);
    hits.push_back(EditorHitRect{x, y, w, h, action, payload});
}

} // namespace client::detail
