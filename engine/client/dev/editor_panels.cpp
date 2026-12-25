#include <engine/core/memory/memory_context.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/reflection.hpp>

#include "dev_inspector_internal.hpp"
#include "editor_internal.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

namespace client::detail {
namespace {

constexpr usize kBufBytes = 128u;
constexpr f32 kBtnY = 0.007f;
constexpr f32 kBtnH = 0.034f;
constexpr f32 kBtnGap = 0.004f;
constexpr f32 kBadgeW = 0.060f;
constexpr f32 kTransportBtnW = 0.052f;
constexpr f32 kScaleBtnW = 0.050f;
constexpr f32 kGizmoBtnW = 0.056f;
constexpr f32 kReloadBtnW = 0.058f;
constexpr f32 kFpsReadoutX = 0.855f;
constexpr f32 kSectionGapY = 0.008f;
constexpr f32 kEnvRowH = 0.025f;
constexpr f32 kEnvRowStep = 0.029f;
constexpr usize kMaxCountersShown = 5u;
constexpr usize kMaxLogLinesShown = 6u;
constexpr usize kMaxSchemasShown = 4u;
constexpr f32 kBarMaxMs = 33.3f;
constexpr f32 kBarWarnMs = 16.67f;
constexpr f32 kBarErrMs = 25.0f;
constexpr f32 kRadToDeg = 57.2957795f;
constexpr f32 kBarPlotX = 0.012f;
constexpr f32 kBarPlotY = 0.818f;
constexpr f32 kBarPlotW = 0.56f;
constexpr f32 kBarPlotH = 0.145f;
constexpr f32 kMemPanelX = 0.60f;
constexpr f32 kMemBarW = 0.36f;
constexpr f32 kMemBarH = 0.018f;
constexpr f32 kTabBtnW = 0.17f;
constexpr f32 kTabBtnProjectExtraW = 0.02f;
constexpr f32 kTabBtnProfilerExtraW = 0.01f;
constexpr f32 kTabBtnPadY = 0.003f;
constexpr f32 kTabBtnInsetH = 0.006f;
constexpr f32 kTabGap = 0.005f;
constexpr f32 kRightPanelPadX = 0.008f;
constexpr f32 kFreeCamBtnExtraW = 0.014f;
constexpr f32 kRowHighlightYOff = 0.002f;
constexpr f32 kRowTextIndentScale = 1.4f;
constexpr f32 kCmdPromptBottomPad = 0.008f;
constexpr f32 kCmdPromptPadY = 0.004f;
constexpr f32 kMemRowGapY = 0.008f;
constexpr f32 kMemBarTopGap = 0.003f;
constexpr usize kEllipsisLen = 3u;
constexpr usize kMaxBannerChars = 26u;
constexpr usize kMaxDynFieldsShown = 3u;
constexpr usize kMaxDynLineChars = 30u;
constexpr usize kMaxCounterChars = 28u;
constexpr usize kMaxPathChars = 96u;
constexpr usize kMaxWatchedChars = 108u;

constexpr Vec4 kBarGoodColor{0.26f, 0.78f, 0.44f, 0.92f};
constexpr Vec4 kBarWarnColor{0.92f, 0.74f, 0.24f, 0.92f};
constexpr Vec4 kBarBadColor{0.95f, 0.36f, 0.32f, 0.92f};
constexpr Vec4 kBarTrackColor{0.12f, 0.14f, 0.18f, 0.95f};
constexpr Vec4 kMemFillColor{0.34f, 0.68f, 0.96f, 0.92f};

[[nodiscard]] Str Truncate(StrView text, usize max_chars) {
    if (text.size() <= max_chars) return Str{text};
    if (max_chars <= kEllipsisLen) return Str{text.substr(0u, max_chars)};
    return Str{text.substr(0u, max_chars - kEllipsisLen)} + "...";
}

[[nodiscard]] Vec4 FrameBarColor(f64 ms) noexcept {
    if (ms >= kBarErrMs) return kBarBadColor;
    if (ms >= kBarWarnMs) return kBarWarnColor;
    return kBarGoodColor;
}

[[nodiscard]] Vec4 ModeBadgeColor(EditorPlayMode mode) noexcept {
    switch (mode) {
    case EditorPlayMode::Playing:
        return kEditorBgPlayActive;
    case EditorPlayMode::Paused:
    case EditorPlayMode::Stepping:
        return kEditorBgPauseActive;
    case EditorPlayMode::Edit:
        return kEditorBgButton;
    }
    return kEditorBgButton;
}

void DrawPanelFrame(sim::RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Str title) {
    PushQuad(frame, x, y, w, h, kEditorBgPanel, kEditorBackdropLayer);
    PushQuad(frame, x, y, w, kPanelHeaderH, kEditorBgHeader, kEditorPanelLayer);
    PushQuad(frame, x, y + kPanelHeaderH - kDockBorderT, w, kDockBorderT, kEditorBorder, kEditorBorderLayer);
    PushQuad(frame, x, y, w, kDockBorderT, kEditorBorder, kEditorBorderLayer);
    PushQuad(frame, x, y + h - kDockBorderT, w, kDockBorderT, kEditorBorder, kEditorBorderLayer);
    PushQuad(frame, x, y, kDockBorderT, h, kEditorBorder, kEditorBorderLayer);
    PushQuad(frame, x + w - kDockBorderT, y, kDockBorderT, h, kEditorBorder, kEditorBorderLayer);
    PushLabel(frame, x + kTextPadX, y + kHeaderTextYOff, kHeaderTextH, std::move(title), kEditorTextPrimary,
              kEditorLabelLayer);
}

void DrawTopToolbar(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx, std::vector<EditorHitRect>& hits) {
    PushQuad(frame, 0.0f, 0.0f, 1.0f, kToolbarH, kEditorBgToolbar, kEditorBackdropLayer);
    PushQuad(frame, 0.0f, kToolbarH - kDockBorderT, 1.0f, kDockBorderT, kEditorBorder, kEditorBorderLayer);

    f32 x = kTextPadX;
    const EditorPlayMode mode = ctx.workspace.PlayMode();
    PushQuad(frame, x, kBtnY, kBadgeW, kBtnH, ModeBadgeColor(mode), kEditorPanelLayer);
    PushLabel(frame, x + kTextPadX, kBtnY + kHeaderTextYOff, kHeaderTextH, Str{EditorPlayModeName(mode)},
              kEditorTextPrimary, kEditorLabelLayer);
    x += kBadgeW + kBtnGap * 2.0f;

    PushEditorButton(frame, hits, x, kBtnY, kTransportBtnW, kBtnH, "Play",
                     mode == EditorPlayMode::Playing ? kEditorBgPlayActive : kEditorBgButton, EditorActionId::Play);
    x += kTransportBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kTransportBtnW, kBtnH, "Pause",
                     mode == EditorPlayMode::Paused ? kEditorBgPauseActive : kEditorBgButton, EditorActionId::Pause);
    x += kTransportBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kTransportBtnW, kBtnH, "Stop", kEditorBgButton, EditorActionId::Stop);
    x += kTransportBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kTransportBtnW, kBtnH, "Step", kEditorBgButton, EditorActionId::Step);
    x += kTransportBtnW + kBtnGap;

    char scale_buf[kBufBytes]{};
    std::snprintf(scale_buf, sizeof(scale_buf), "%.2gx", static_cast<f64>(ctx.workspace.TimeScale()));
    PushEditorButton(frame, hits, x, kBtnY, kScaleBtnW, kBtnH, Str{scale_buf}, kEditorBgButton,
                     EditorActionId::CycleTimeScale);
    x += kScaleBtnW + kBtnGap * 2.0f;

    const auto& gz = ctx.workspace.Gizmos();
    PushEditorButton(frame, hits, x, kBtnY, kGizmoBtnW, kBtnH, "Grid",
                     gz.show_grid ? kEditorBgButtonActive : kEditorBgButton, EditorActionId::ToggleGrid);
    x += kGizmoBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kGizmoBtnW, kBtnH, "Bounds",
                     gz.show_bounds ? kEditorBgButtonActive : kEditorBgButton, EditorActionId::ToggleBounds);
    x += kGizmoBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kGizmoBtnW, kBtnH, "Cam",
                     gz.show_camera_reticle ? kEditorBgButtonActive : kEditorBgButton,
                     EditorActionId::ToggleCameraReticle);
    x += kGizmoBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kGizmoBtnW + kFreeCamBtnExtraW, kBtnH, "FreeCam",
                     ctx.workspace.FreeCam().enabled ? kEditorBgButtonActive : kEditorBgButton,
                     EditorActionId::ToggleFreeCam);
    x += kGizmoBtnW + kFreeCamBtnExtraW + kBtnGap * 2.0f;

    PushEditorButton(frame, hits, x, kBtnY, kReloadBtnW, kBtnH, "Game", kEditorBgButton, EditorActionId::ReloadGame);
    x += kReloadBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kReloadBtnW, kBtnH, "Mods", kEditorBgButton, EditorActionId::ReloadMods);
    x += kReloadBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kReloadBtnW, kBtnH, "Assets", kEditorBgButton,
                     EditorActionId::ReloadAssets);
    x += kReloadBtnW + kBtnGap;
    PushEditorButton(frame, hits, x, kBtnY, kReloadBtnW, kBtnH, "Shaders", kEditorBgButton,
                     EditorActionId::ReloadShaders);

    char fps_buf[kBufBytes]{};
    std::snprintf(fps_buf, sizeof(fps_buf), "%.1f fps %.1fms", ctx.stats.fps, ctx.stats.last_ms);
    PushLabel(frame, kFpsReadoutX, kBtnY + kHeaderTextYOff, kHeaderTextH, Str{fps_buf}, kEditorTextMuted,
              kEditorLabelLayer);
}

void DrawHierarchySceneActors(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                              std::vector<EditorHitRect>& hits, f32& y, f32 y_limit) {
    char count_buf[kBufBytes]{};
    std::snprintf(count_buf, sizeof(count_buf), "Scene Actors (%llu)",
                  static_cast<unsigned long long>(frame.world_sprites.size()));
    PushLabel(frame, kTextPadX, y, kTextRowH, Str{count_buf}, kEditorAccent, kEditorLabelLayer);
    y += kTextRowStep;

    const usize scroll = std::min(ctx.workspace.EntityScroll(), frame.world_sprites.size());
    for (usize i = scroll; i < frame.world_sprites.size() && y + kTextRowH <= y_limit; ++i) {
        const auto actor_idx = static_cast<u32>(i);
        const bool selected = actor_idx == ctx.workspace.SelectedEntity();
        if (selected) {
            PushQuad(frame, kDockBorderT, y - kRowHighlightYOff, kLeftDockW - 2.0f * kDockBorderT, kTextRowStep,
                     kEditorBgRowSelected, kEditorPanelLayer);
        }
        const auto& sp = frame.world_sprites[i];
        char row_buf[kBufBytes]{};
        std::snprintf(row_buf, sizeof(row_buf), "Actor #%u (%.1f, %.1f)", actor_idx, static_cast<f64>(sp.position.x),
                      static_cast<f64>(sp.position.z));
        PushLabel(frame, kTextPadX * kRowTextIndentScale, y, kTextRowH, Str{row_buf},
                  selected ? kEditorTextPrimary : kEditorTextMuted, kEditorLabelLayer);
        hits.push_back(EditorHitRect{kDockBorderT, y - kRowHighlightYOff, kLeftDockW - 2.0f * kDockBorderT,
                                     kTextRowStep, EditorActionId::SelectEntity, actor_idx});
        y += kTextRowStep;
    }
}

void DrawHierarchyEntities(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                           std::vector<EditorHitRect>& hits, f32& y, f32 y_limit) {
    if (!ctx.snapshot.world) {
        if (!frame.world_sprites.empty()) {
            DrawHierarchySceneActors(frame, ctx, hits, y, y_limit);
            return;
        }
        PushLabel(frame, kTextPadX, y, kTextRowH, "No SimWorld", kEditorTextMuted, kEditorLabelLayer);
        return;
    }
    const auto& reg = ctx.snapshot.world->Registry();
    std::vector<entt::entity> entities;
    for (const entt::entity e : reg.view<entt::entity>()) {
        entities.push_back(e);
    }
    if (entities.empty() && !frame.world_sprites.empty()) {
        DrawHierarchySceneActors(frame, ctx, hits, y, y_limit);
        return;
    }
    std::ranges::sort(entities, [](entt::entity a, entt::entity b) {
        return static_cast<u64>(entt::to_integral(a)) < static_cast<u64>(entt::to_integral(b));
    });

    char count_buf[kBufBytes]{};
    std::snprintf(count_buf, sizeof(count_buf), "Entities (%llu)", static_cast<unsigned long long>(entities.size()));
    PushLabel(frame, kTextPadX, y, kTextRowH, Str{count_buf}, kEditorAccent, kEditorLabelLayer);
    y += kTextRowStep;

    const usize scroll = std::min(ctx.workspace.EntityScroll(), entities.size());
    for (usize i = scroll; i < entities.size() && y + kTextRowH <= y_limit; ++i) {
        const u32 eid = static_cast<u32>(entt::to_integral(entities[i]));
        const bool selected = eid == ctx.workspace.SelectedEntity();
        if (selected) {
            PushQuad(frame, kDockBorderT, y - kRowHighlightYOff, kLeftDockW - 2.0f * kDockBorderT, kTextRowStep,
                     kEditorBgRowSelected, kEditorPanelLayer);
        }
        Str label = "#" + std::to_string(eid);
        if (const auto* name = reg.try_get<sim::Name>(entities[i]); name && !name->id.empty()) {
            label += " [Named]";
        } else if (reg.all_of<sim::Transform>(entities[i])) {
            label += " [Transform]";
        }
        PushLabel(frame, kTextPadX * kRowTextIndentScale, y, kTextRowH, std::move(label),
                  selected ? kEditorTextPrimary : kEditorTextMuted, kEditorLabelLayer);
        hits.push_back(EditorHitRect{kDockBorderT, y - kRowHighlightYOff, kLeftDockW - 2.0f * kDockBorderT,
                                     kTextRowStep, EditorActionId::SelectEntity, eid});
        y += kTextRowStep;
    }
}

void DrawLeftHierarchyDock(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                           std::vector<EditorHitRect>& hits) {
    DrawPanelFrame(frame, 0.0f, kToolbarH, kLeftDockW, kCenterDockH, "HIERARCHY");
    f32 y = kToolbarH + kPanelHeaderH + kSectionGapY;
    const f32 y_limit = kBottomDockY - kSectionGapY;

    const Str loc = frame.location.empty() ? Str{"-"} : Truncate(frame.location, 22u);
    PushLabel(frame, kTextPadX, y, kTextRowH, "Area: " + loc, kEditorTextPrimary, kEditorLabelLayer);
    y += kTextRowStep;
    const Str mode = frame.active_mode.empty() ? Str{"-"} : Truncate(frame.active_mode, 22u);
    PushLabel(frame, kTextPadX, y, kTextRowH, "Mode: " + mode, kEditorTextMuted, kEditorLabelLayer);
    y += kTextRowStep;
    if (!frame.status_banner.empty()) {
        PushLabel(frame, kTextPadX, y, kTextRowH, Truncate(frame.status_banner, kMaxBannerChars), kEditorTextMuted,
                  kEditorLabelLayer);
        y += kTextRowStep;
    }

    char scene_buf[kBufBytes]{};
    std::snprintf(scene_buf, sizeof(scene_buf), "M:%llu S:%llu Cam:%s",
                  static_cast<unsigned long long>(frame.world_meshes.size()),
                  static_cast<unsigned long long>(frame.world_sprites.size()), frame.camera.active ? "ON" : "OFF");
    PushLabel(frame, kTextPadX, y, kTextRowH, Str{scene_buf}, kEditorTextMuted, kEditorLabelLayer);
    y += kTextRowStep + kSectionGapY;

    DrawHierarchyEntities(frame, ctx, hits, y, y_limit);
}

void DrawViewportFrame(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx) {
    // Header strip only; leave center viewport body completely open for live 3D scene rendering.
    PushQuad(frame, kViewportX, kToolbarH, kViewportW, kViewportHeaderH, kEditorBgHeader, kEditorPanelLayer);
    PushQuad(frame, kViewportX, kViewportBodyY - kDockBorderT, kViewportW, kDockBorderT, kEditorBorder,
             kEditorBorderLayer);
    PushQuad(frame, kViewportX, kViewportBodyY, kDockBorderT, kViewportBodyH, kEditorAccent, kEditorAccentLayer);
    PushQuad(frame, kRightDockX - kDockBorderT, kViewportBodyY, kDockBorderT, kViewportBodyH, kEditorAccent,
             kEditorAccentLayer);
    PushQuad(frame, kViewportX, kBottomDockY - kDockBorderT, kViewportW, kDockBorderT, kEditorAccent,
             kEditorAccentLayer);

    char hdr_buf[kBufBytes]{};
    std::snprintf(hdr_buf, sizeof(hdr_buf), "Scene | Cam yaw=%.1f pitch=%.1f dist=%.1f | %s",
                  static_cast<f64>(frame.camera.angles.z * kRadToDeg),
                  static_cast<f64>(frame.camera.angles.x * kRadToDeg), static_cast<f64>(frame.camera.distance),
                  ctx.workspace.FreeCam().enabled ? "FreeCam (RMB orbit, wheel zoom)" : "GameCam");
    PushLabel(frame, kViewportX + kTextPadX, kToolbarH + kHeaderTextYOff, kHeaderTextH, Str{hdr_buf},
              kEditorTextPrimary, kEditorLabelLayer);
}

void DrawInspectorSceneActor(sim::RenderFrameOutput& frame, u32 actor_idx, f32 x, f32& y) {
    const auto& sp = frame.world_sprites[actor_idx];
    PushLabel(frame, x, y, kTextRowH, "Scene Actor #" + std::to_string(actor_idx), kEditorAccent, kEditorLabelLayer);
    y += kTextRowStep;
    char buf[kBufBytes]{};
    std::snprintf(buf, sizeof(buf), "Pos (%.2f, %.2f, %.2f)", static_cast<f64>(sp.position.x),
                  static_cast<f64>(sp.position.y), static_cast<f64>(sp.position.z));
    PushLabel(frame, x, y, kTextRowH, Str{buf}, kEditorTextPrimary, kEditorLabelLayer);
    y += kTextRowStep;
    std::snprintf(buf, sizeof(buf), "Size (%.2f, %.2f) L:%u", static_cast<f64>(sp.size.x), static_cast<f64>(sp.size.y),
                  sp.layer);
    PushLabel(frame, x, y, kTextRowH, Str{buf}, kEditorTextMuted, kEditorLabelLayer);
    y += kTextRowStep;
    std::snprintf(buf, sizeof(buf), "Tex:%llu Mirror:%s", static_cast<unsigned long long>(sp.texture_id),
                  sp.mirror ? "Y" : "N");
    PushLabel(frame, x, y, kTextRowH, Str{buf}, kEditorTextMuted, kEditorLabelLayer);
    y += kTextRowStep;
}

void DrawInspectorEntity(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx, f32& y) {
    const f32 x = kRightDockX + kRightPanelPadX;
    const u32 eid = ctx.workspace.SelectedEntity();
    const bool has_valid_entity =
        ctx.snapshot.world != nullptr && ctx.snapshot.world->Registry().valid(static_cast<entt::entity>(eid));
    if (!has_valid_entity) {
        if (eid < frame.world_sprites.size()) {
            DrawInspectorSceneActor(frame, eid, x, y);
            return;
        }
        if (ctx.snapshot.world != nullptr) {
            PushLabel(frame, x, y, kTextRowH, "Selected: none", kEditorTextMuted, kEditorLabelLayer);
            y += kTextRowStep;
        }
        return;
    }
    const auto& world = *ctx.snapshot.world;
    const auto ent = static_cast<entt::entity>(eid);
    PushLabel(frame, x, y, kTextRowH, "Entity #" + std::to_string(eid), kEditorAccent, kEditorLabelLayer);
    y += kTextRowStep;
    if (const auto* tx = world.Registry().try_get<sim::Transform>(ent)) {
        char buf[kBufBytes]{};
        std::snprintf(buf, sizeof(buf), "Pos (%.2f, %.2f, %.2f)", static_cast<f64>(tx->position.x),
                      static_cast<f64>(tx->position.y), static_cast<f64>(tx->position.z));
        PushLabel(frame, x, y, kTextRowH, Str{buf}, kEditorTextPrimary, kEditorLabelLayer);
        y += kTextRowStep;
    }
    const auto& dyn = world.DynamicStorage();
    usize shown = 0u;
    for (const core::StrID id : dyn.ComponentIds()) {
        if (!dyn.Has(id, ent) || shown >= kMaxDynFieldsShown) continue;
        const auto* schema = dyn.FindSchema(id);
        const void* ptr = dyn.get(id, ent);
        if (!schema || !ptr) continue;
        Str line = schema->name + "=" + sim::ReflectionCatalog::SerializeJson(*schema, ptr);
        PushLabel(frame, x, y, kTextRowH, Truncate(line, kMaxDynLineChars), kEditorTextMuted, kEditorLabelLayer);
        y += kTextRowStep;
        ++shown;
    }
}

void DrawInspectorEnvironment(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                              std::vector<EditorHitRect>& hits, f32& y, f32 y_limit) {
    const f32 x = kRightDockX + kRightPanelPadX;
    const f32 bw = kRightDockW - 2.0f * kRightPanelPadX;
    PushLabel(frame, x, y, kTextRowH, "Environment & PostFX", kEditorAccent, kEditorLabelLayer);
    y += kTextRowStep;

    const auto& env = frame.environment;
    char tod_buf[kBufBytes]{};
    std::snprintf(tod_buf, sizeof(tod_buf), "Time of Day: %.1fh", static_cast<f64>(env.time_of_day));
    char wi_buf[kBufBytes]{};
    std::snprintf(wi_buf, sizeof(wi_buf), "Weather Int: %.2f", static_cast<f64>(env.weather_intensity));

    struct EnvRow {
        Str label;
        EditorActionId action;
        bool active;
    };
    const std::array<EnvRow, 6u> rows{{
        {Str{tod_buf}, EditorActionId::CycleTimeOfDay, ctx.workspace.Environment().active},
        {"Weather Kind: " + std::to_string(env.weather_kind), EditorActionId::CycleWeatherKind, env.weather_kind != 0u},
        {Str{wi_buf}, EditorActionId::CycleWeatherIntensity, env.weather_intensity > 0.0f},
        {"Tonemap: " + std::to_string(env.tonemap), EditorActionId::CycleTonemap, env.tonemap != 0u},
        {Str{"Widescreen: "} + (frame.camera.allow_widescreen ? "ON" : "OFF"), EditorActionId::ToggleWidescreen,
         frame.camera.allow_widescreen},
        {Str{"HD Lighting: "} + (env.hd_lighting ? "ON" : "OFF"), EditorActionId::ToggleHdLighting, env.hd_lighting},
    }};
    for (const auto& row : rows) {
        if (y + kEnvRowH > y_limit) break;
        PushEditorButton(frame, hits, x, y, bw, kEnvRowH, row.label,
                         row.active ? kEditorBgButtonActive : kEditorBgButton, row.action);
        y += kEnvRowStep;
    }
}

void DrawRightInspectorDock(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                            std::vector<EditorHitRect>& hits) {
    DrawPanelFrame(frame, kRightDockX, kToolbarH, kRightDockW, kCenterDockH, "INSPECTOR");
    const f32 x = kRightDockX + kRightPanelPadX;
    f32 y = kToolbarH + kPanelHeaderH + kSectionGapY;
    const f32 y_limit = kBottomDockY - kSectionGapY;

    DrawInspectorEntity(frame, ctx, y);
    y += kSectionGapY;

    if (!frame.counters.empty() && y + kTextRowStep < y_limit) {
        PushLabel(frame, x, y, kTextRowH, "Telemetry", kEditorAccent, kEditorLabelLayer);
        y += kTextRowStep;
        const usize count = std::min(frame.counters.size(), kMaxCountersShown);
        for (usize i = 0u; i < count && y + kTextRowStep < y_limit; ++i) {
            const auto& [k, v] = frame.counters[i];
            PushLabel(frame, x, y, kTextRowH, Truncate(k + ": " + std::to_string(v), kMaxCounterChars),
                      kEditorTextMuted, kEditorLabelLayer);
            y += kTextRowStep;
        }
        y += kSectionGapY;
    }

    DrawInspectorEnvironment(frame, ctx, hits, y, y_limit);
}

void DrawConsoleTab(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx, f32 body_y) {
    f32 y = body_y + kSectionGapY;
    const auto logs = ctx.snapshot.log_lines;
    const usize start = logs.size() > kMaxLogLinesShown ? (logs.size() - kMaxLogLinesShown) : 0u;
    for (usize i = start; i < logs.size(); ++i) {
        const Str line = Truncate(logs[i], 115u);
        const bool is_err = line.contains("FAIL") || line.contains("error") || line.contains("ERROR");
        PushLabel(frame, kTextPadX, y, kTextRowH, line, is_err ? kEditorTextError : kEditorTextMuted,
                  kEditorLabelLayer);
        y += kTextRowStep;
    }
    const f32 cmd_y = 1.0f - kTextRowStep - kCmdPromptBottomPad;
    PushQuad(frame, kTextPadX, cmd_y - kCmdPromptPadY, 1.0f - 2.0f * kTextPadX, kTextRowStep + kCmdPromptPadY,
             kEditorBgHeader, kEditorPanelLayer);
    const Str prompt =
        "> " + Str{ctx.snapshot.console_input} +
        (ctx.snapshot.last_command_output.empty() ? Str{}
                                                  : ("   | " + Truncate(ctx.snapshot.last_command_output, 80u)));
    PushLabel(frame, kTextPadX * kRowTextIndentScale, cmd_y, kTextRowH, prompt, kEditorTextPrimary, kEditorLabelLayer);
}

void DrawProjectTab(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx, f32 body_y) {
    f32 y = body_y + kSectionGapY;
    char mod_buf[kBufBytes]{};
    std::snprintf(mod_buf, sizeof(mod_buf), "Module gen=%llu  reloads: game=%llu mods=%llu assets=%llu shaders=%llu",
                  static_cast<unsigned long long>(ctx.snapshot.game_generation),
                  static_cast<unsigned long long>(ctx.snapshot.game_reloads),
                  static_cast<unsigned long long>(ctx.snapshot.mod_reloads),
                  static_cast<unsigned long long>(ctx.snapshot.asset_reloads),
                  static_cast<unsigned long long>(ctx.snapshot.shader_reloads));
    PushLabel(frame, kTextPadX, y, kTextRowH, Str{mod_buf}, kEditorTextPrimary, kEditorLabelLayer);
    y += kTextRowStep;

    if (!ctx.snapshot.game_path.empty()) {
        PushLabel(frame, kTextPadX, y, kTextRowH, "Path: " + Truncate(ctx.snapshot.game_path, kMaxPathChars),
                  kEditorTextMuted, kEditorLabelLayer);
        y += kTextRowStep;
    }
    Str dirs = "Watched: assets=" + std::to_string(ctx.snapshot.asset_dirs.size()) +
               " mods=" + std::to_string(ctx.snapshot.mod_dirs.size()) +
               " shader=" + (ctx.snapshot.shader_dir.empty() ? Str{"<builtin>"} : Str{ctx.snapshot.shader_dir});
    PushLabel(frame, kTextPadX, y, kTextRowH, Truncate(dirs, kMaxWatchedChars), kEditorTextMuted, kEditorLabelLayer);
    y += kTextRowStep;

    if (!ctx.snapshot.world) return;
    const auto schemas = ctx.snapshot.world->Reflection().AllSchemas();
    const auto dyn_ids = ctx.snapshot.world->DynamicStorage().ComponentIds();
    Str cat = "Reflection schemas=" + std::to_string(schemas.size()) + "  dyn_pools=" + std::to_string(dyn_ids.size());
    PushLabel(frame, kTextPadX, y, kTextRowH, std::move(cat), kEditorAccent, kEditorLabelLayer);
    y += kTextRowStep;
    const usize shown = std::min(schemas.size(), kMaxSchemasShown);
    for (usize i = 0u; i < shown; ++i) {
        if (!schemas[i]) continue;
        Str row = "  schema: " + schemas[i]->name + " fields=" + std::to_string(schemas[i]->fields.size());
        PushLabel(frame, kTextPadX, y, kTextRowH, std::move(row), kEditorTextMuted, kEditorLabelLayer);
        y += kTextRowStep;
    }
}

void DrawMemBar(sim::RenderFrameOutput& frame, f32 y, Str label, usize used, usize capacity) {
    PushLabel(frame, kMemPanelX, y, kTextRowH, std::move(label), kEditorTextMuted, kEditorLabelLayer);
    const f32 by = y + kTextRowH + kMemBarTopGap;
    PushQuad(frame, kMemPanelX, by, kMemBarW, kMemBarH, kBarTrackColor, kEditorPanelLayer);
    const f32 ratio =
        capacity > 0u ? std::clamp(static_cast<f32>(used) / static_cast<f32>(capacity), 0.0f, 1.0f) : 0.0f;
    if (ratio > 0.0f) {
        PushQuad(frame, kMemPanelX, by, kMemBarW * ratio, kMemBarH, kMemFillColor, kEditorAccentLayer);
    }
}

void DrawProfilerTab(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx, f32 body_y) {
    char stat_buf[kBufBytes]{};
    std::snprintf(stat_buf, sizeof(stat_buf),
                  "Frame (%llu): min=%.2f avg=%.2f p95=%.2f max=%.2f ms | q=%llu t=%llu m=%llu s=%llu",
                  static_cast<unsigned long long>(ctx.stats.sample_count), ctx.stats.min_ms, ctx.stats.avg_ms,
                  ctx.stats.p95_ms, ctx.stats.max_ms, static_cast<unsigned long long>(ctx.stats.quads),
                  static_cast<unsigned long long>(ctx.stats.tris),
                  static_cast<unsigned long long>(ctx.stats.world_meshes),
                  static_cast<unsigned long long>(ctx.stats.world_sprites));
    PushLabel(frame, kTextPadX, body_y + kSectionGapY, kTextRowH, Str{stat_buf}, kEditorTextPrimary, kEditorLabelLayer);

    PushQuad(frame, kBarPlotX, kBarPlotY, kBarPlotW, kBarPlotH, kBarTrackColor, kEditorPanelLayer);
    const usize count = ctx.stats.sample_count;
    const f32 slot_w = kBarPlotW / static_cast<f32>(EditorWorkspace::kFrameHistoryCapacity);
    const f32 bar_w = std::max(0.001f, slot_w * 0.8f);
    for (usize i = 0u; i < count; ++i) {
        const f64 ms = ctx.workspace.FrameHistorySampleMs(i);
        const f32 h_frac = std::clamp(static_cast<f32>(ms / kBarMaxMs), 0.02f, 1.0f);
        const f32 bh = kBarPlotH * h_frac;
        const Vec4 col = FrameBarColor(ms);
        PushQuad(frame, kBarPlotX + static_cast<f32>(i) * slot_w, kBarPlotY + kBarPlotH - bh, bar_w, bh, col,
                 kEditorAccentLayer);
    }

    if (!ctx.snapshot.world) return;
    const core::MemoryTelemetry mem = ctx.snapshot.world->Memory().Telemetry();
    f32 my = body_y + kSectionGapY + kTextRowStep;
    DrawMemBar(frame, my, "Frame Arena " + FormatBytes(mem.frame_used) + "/" + FormatBytes(mem.frame_committed),
               mem.frame_used, mem.frame_committed);
    my += kTextRowStep + kMemBarH + kMemRowGapY;
    DrawMemBar(frame, my, "Scene Arena " + FormatBytes(mem.scene_used) + "/" + FormatBytes(mem.scene_committed),
               mem.scene_used, mem.scene_committed);
    my += kTextRowStep + kMemBarH + kMemRowGapY;
    DrawMemBar(frame, my, "TLSF Pool " + FormatBytes(mem.tlsf_used) + "/" + FormatBytes(mem.tlsf_capacity),
               mem.tlsf_used, mem.tlsf_capacity);
}

void DrawBottomDock(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx, std::vector<EditorHitRect>& hits) {
    PushQuad(frame, 0.0f, kBottomDockY, 1.0f, kBottomDockH, kEditorBgPanel, kEditorBackdropLayer);
    PushQuad(frame, 0.0f, kBottomDockY, 1.0f, kTabBarH, kEditorBgHeader, kEditorPanelLayer);
    PushQuad(frame, 0.0f, kBottomDockY + kTabBarH - kDockBorderT, 1.0f, kDockBorderT, kEditorBorder,
             kEditorBorderLayer);

    const EditorBottomTab tab = ctx.workspace.BottomTab();
    f32 tx = kTextPadX;
    PushEditorButton(frame, hits, tx, kBottomDockY + kTabBtnPadY, kTabBtnW, kTabBarH - kTabBtnInsetH, "Console & Luau",
                     tab == EditorBottomTab::Console ? kEditorBgButtonActive : kEditorBgButton,
                     EditorActionId::SelectTabConsole);
    tx += kTabBtnW + kTabGap;
    PushEditorButton(frame, hits, tx, kBottomDockY + kTabBtnPadY, kTabBtnW + kTabBtnProjectExtraW,
                     kTabBarH - kTabBtnInsetH, "Project & Prototypes",
                     tab == EditorBottomTab::Project ? kEditorBgButtonActive : kEditorBgButton,
                     EditorActionId::SelectTabProject);
    tx += kTabBtnW + kTabBtnProjectExtraW + kTabGap;
    PushEditorButton(frame, hits, tx, kBottomDockY + kTabBtnPadY, kTabBtnW + kTabBtnProfilerExtraW,
                     kTabBarH - kTabBtnInsetH, "Profiler & Memory",
                     tab == EditorBottomTab::Profiler ? kEditorBgButtonActive : kEditorBgButton,
                     EditorActionId::SelectTabProfiler);

    const f32 body_y = kBottomDockY + kTabBarH;
    switch (tab) {
    case EditorBottomTab::Console:
        DrawConsoleTab(frame, ctx, body_y);
        break;
    case EditorBottomTab::Project:
        DrawProjectTab(frame, ctx, body_y);
        break;
    case EditorBottomTab::Profiler:
        DrawProfilerTab(frame, ctx, body_y);
        break;
    }
}

} // namespace

void DrawEditorPanels(sim::RenderFrameOutput& frame, const EditorPanelContext& ctx,
                      std::vector<EditorHitRect>& hit_rects) {
    DrawTopToolbar(frame, ctx, hit_rects);
    DrawLeftHierarchyDock(frame, ctx, hit_rects);
    DrawViewportFrame(frame, ctx);
    DrawRightInspectorDock(frame, ctx, hit_rects);
    DrawBottomDock(frame, ctx, hit_rects);
}

} // namespace client::detail
