#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/story/areas/area.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3::scene {
namespace {

constexpr usize kStackTextCap = 96u;
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kWorldClearColor{0.10f, 0.14f, 0.22f, 1.0f};
constexpr sdk::ColorRGBA kFishingClearColor{0.06f, 0.14f, 0.24f, 1.0f};
constexpr sdk::ColorRGBA kVillageClearColor{0.10f, 0.16f, 0.12f, 1.0f};
constexpr Vec3 kFishingCamTarget{0.0f, 0.0f, 0.0f};
constexpr Vec3 kVillageCamTarget{12.0f, 0.0f, 12.0f};
constexpr f32 kPercentScale = 100.0f;
constexpr ui::ChromeRect kCampDialogueRect{16.0f, 174.0f, 288.0f, 52.0f};
constexpr ui::ChromeRect kMinigameHudRect{16.0f, 14.0f, 288.0f, 28.0f};
constexpr f32 kHudTextPaddingX = 8.0f;
constexpr f32 kHudTextPaddingY = 8.0f;
constexpr f32 kHudTextHeightPx = 9.0f;
constexpr f32 kCompactHudFontPx = 7.5f;

template <usize N = kStackTextCap> struct StackText {
    std::array<char, N> buf{};
    usize len = 0u;
    [[nodiscard]] StrView View() const noexcept { return StrView{buf.data(), len}; }
};

template <usize N = kStackTextCap, class... Args>
[[nodiscard]] StackText<N> FormatStack(std::format_string<Args...> fmt, Args&&... args) {
    StackText<N> out{};
    const auto res = std::format_to_n(out.buf.data(), static_cast<isize>(N - 1u), fmt, std::forward<Args>(args)...);
    out.len = static_cast<usize>(res.out - out.buf.data());
    out.buf[out.len] = '\0';
    return out;
}

[[nodiscard]] sdk::ColorRGBA SafeColor(Vec4 c) noexcept {
    if (c.r == 0.0f && c.g == 0.0f && c.b == 0.0f) return kWorldClearColor;
    return {c.r, c.g, c.b, 1.0f};
}

[[nodiscard]] StrView FishingPhaseLabel(field::FishingPhase phase) noexcept {
    switch (phase) {
    case field::FishingPhase::SpotSelect:
        return "Spot";
    case field::FishingPhase::TackleSelect:
        return "Tackle";
    case field::FishingPhase::CastRadar:
        return "Cast";
    case field::FishingPhase::UnderwaterWait:
        return "Wait";
    case field::FishingPhase::HookedReel:
        return "Reel";
    case field::FishingPhase::CatchCard:
        return "Catch";
    case field::FishingPhase::ManilloShop:
        return "Manillo";
    }
    return "Fishing";
}

[[nodiscard]] StrView CommuZoneLabel(field::CommuZone zone) noexcept {
    switch (zone) {
    case field::CommuZone::VillageHub:
        return "Hub";
    case field::CommuZone::VillageMenus:
        return "Shops";
    case field::CommuZone::CasinoAndArts:
        return "Casino";
    case field::CommuZone::CopyAndExplore:
        return "Explore";
    case field::CommuZone::ScholarAndGift:
        return "Scholar";
    case field::CommuZone::ExpansionPlaza:
        return "Plaza";
    }
    return "Village";
}

} // namespace

void SceneHost::RenderCampScene(const sdk::HostServiceTable* services, const CampSceneState& camp) const {
    CharacterId leader = m_roster.leader;
    if (!leader.Valid() && !m_roster.active_members.empty()) leader = m_roster.active_members.front();
    const usize leader_slot = ResolvePartySpriteSlot(m_roster, leader);
    const u64 leader_tex = kSpriteTexBaseId + leader_slot;
    if (m_content != nullptr && leader_slot < m_content->sprites.size()) {
        UploadEnemyImageCached(services, m_render_subhost->scratch.uploaded_stamps, leader_tex,
                               m_content->sprites[leader_slot]);
    }
    camp.scene.BuildRenderBatch(m_render_subhost->scratch.camp_batch, leader_tex);
    if (sdk::SupportsRender(services)) {
        if (services->render->set_camera != nullptr) {
            (void)services->render->set_camera(services->host, &m_render_subhost->scratch.camp_batch.camera);
        }
        if (services->render->set_environment != nullptr) {
            (void)services->render->set_environment(services->host, &m_render_subhost->scratch.camp_batch.environment);
        }
        if (!m_render_subhost->scratch.camp_batch.vertices.empty() && services->render->draw_meshes != nullptr) {
            const sdk::MeshDraw mesh{m_render_subhost->scratch.camp_batch.vertices.data(),
                                     m_render_subhost->scratch.camp_batch.vertices.size(),
                                     m_render_subhost->scratch.camp_batch.indices.data(),
                                     m_render_subhost->scratch.camp_batch.indices.size(),
                                     0u,
                                     0u,
                                     1u,
                                     sdk::kBlendAlpha,
                                     true,
                                     true,
                                     false,
                                     false};
            (void)services->render->draw_meshes(services->host, &mesh, 1u);
        }
        m_render_subhost->scratch.sprites.assign(m_render_subhost->scratch.camp_batch.sprites.begin(),
                                                 m_render_subhost->scratch.camp_batch.sprites.end());
    }
    if (!camp.scene.ActiveDialogue().empty() && ui::ShouldRenderNativeUiScreen(1u << 3u)) {
        m_render_subhost->scratch.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        m_render_subhost->ui_presenter.DrawWindow(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                                  kCampDialogueRect, ui::kDefaultWindowLayer);
        (void)m_render_subhost->ui_presenter.DrawText(
            m_render_subhost->scratch.ui_batch, canvas, kCampDialogueRect.x + kHudTextPaddingX,
            kCampDialogueRect.y + kHudTextPaddingY, kHudTextHeightPx, camp.scene.ActiveDialogue(), kWhiteColor,
            ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        MergeUiBatch(m_render_subhost->scratch.ui_batch, m_render_subhost->scratch);
    }
    Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
}

void SceneHost::RenderWorldMapScene(const sdk::HostServiceTable* services, const WorldMapScene& wm) const {
    const u64 atlas_tex_id = kAtlasTexBaseId + wm.world_area_id;
    const FieldMap* fm = wm.controller.ActiveFieldMap();
    if (fm != nullptr && fm->atlas_width > 0u && fm->atlas_height > 0u) {
        UploadRawCached(services, m_render_subhost->scratch.uploaded_stamps, atlas_tex_id, fm->atlas_width,
                        fm->atlas_height, ByteSpan{fm->atlas.data(), fm->atlas.size()});
    }
    const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
    (void)world::RenderWorldMap(wm.controller, m_render_subhost->area_presenter, m_render_subhost->scratch.emitter,
                                {.frame_count = m_tick_count,
                                 .aspect_ratio = aspect,
                                 .allow_widescreen = true,
                                 .atlas_texture_id = atlas_tex_id});
    const sdk::ColorRGBA clear = fm != nullptr ? SafeColor(fm->clear_color) : kWorldClearColor;
    m_render_subhost->scratch.chrome.clear_color = clear;
    ApplyCameraAndEnvironment(services, wm.controller.LeaderPosition(), clear);
    const auto draws = m_render_subhost->area_presenter.LastMeshDraws();
    m_render_subhost->scratch.meshes.assign(draws.begin(), draws.end());
    if (m_render_subhost->scratch.emitter.PrimitiveCount() > 0u) {
        FlushEmitterAndSubmitMeshes(services, m_render_subhost->scratch.emitter, m_render_subhost->scratch);
    } else if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render_subhost->scratch.meshes.data(),
                                            m_render_subhost->scratch.meshes.size());
    }

    // 2D Desert of Death sky stars & water reserve HUD overlay.
    if (wm.controller.IsDesertRegion() && ui::ShouldRenderNativeUiScreen(1u << 7u)) {
        m_render_subhost->scratch.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        const auto& nav = wm.controller.DesertNav();
        const auto sky_phase = story::ClassifyDesertSky(nav.clock);
        const auto compass = story::ComputeDesertCompass(nav);
        constexpr f32 kPsxWidth = 320.0f;
        constexpr f32 kPsxHeight = 240.0f;
        constexpr f32 kStarNormW = 4.0f / kPsxWidth;
        constexpr f32 kStarNormH = 4.0f / kPsxHeight;
        auto draw_star_2d = [&](const story::DesertStarPoint& pt, sdk::ColorRGBA color) {
            if (!pt.visible) return;
            const f32 nx = std::clamp(static_cast<f32>(pt.screen_x) / kPsxWidth, 0.0f, 1.0f - kStarNormW);
            const f32 ny = std::clamp(static_cast<f32>(pt.screen_y) / kPsxHeight, 0.0f, 1.0f - kStarNormH);
            m_render_subhost->scratch.ui_batch.PushQuad({nx, ny, kStarNormW, kStarNormH}, color,
                                                        ui::kDefaultWindowLayer + 3u);
        };
        if (sky_phase != story::DesertSkyPhase::Day) {
            draw_star_2d(compass.north_star, {1.0f, 0.48f, 0.38f, 1.0f});
            draw_star_2d(compass.evening_star, {1.0f, 0.92f, 0.72f, 1.0f});
            draw_star_2d(compass.fake_star, {0.95f, 0.95f, 0.98f, 0.85f});
            draw_star_2d(compass.oasis_glow, {0.42f, 0.65f, 1.0f, 0.95f});
        }
        const StrView phase_label = sky_phase == story::DesertSkyPhase::Night  ? "Night"
                                    : sky_phase == story::DesertSkyPhase::Dawn ? "Dawn"
                                    : sky_phase == story::DesertSkyPhase::Day  ? "Day"
                                                                               : "Dusk";
        m_render_subhost->ui_presenter.DrawWindow(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                                  kMinigameHudRect, ui::kDefaultWindowLayer);
        const auto desert_line = FormatStack("Desert {}  Water:{}/{}  Cell:({},{})  Day:{}", phase_label, nav.water,
                                             story::kDesert.initial_water, nav.cell_x, nav.cell_y, nav.days_elapsed);
        (void)m_render_subhost->ui_presenter.DrawText(
            m_render_subhost->scratch.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
            kMinigameHudRect.y + kHudTextPaddingY, kCompactHudFontPx, desert_line.View(), kWhiteColor,
            ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        MergeUiBatch(m_render_subhost->scratch.ui_batch, m_render_subhost->scratch);
    }
    Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
}

void SceneHost::RenderFishingScene(const sdk::HostServiceTable* services, const FishingScene& fishing) const {
    constexpr u8 kPresentationPhaseFishing = 8u;
    m_render_subhost->scratch.chrome.clear_color = kFishingClearColor;
    ApplyCameraAndEnvironment(services, kFishingCamTarget, kFishingClearColor, kPresentationPhaseFishing);
    m_render_subhost->scratch.emitter.BeginFrame();
    (void)fishing.controller.Render(m_render_subhost->scratch.emitter);
    m_render_subhost->scratch.emitter.FlushToMeshDraws(m_render_subhost->scratch.emitter_verts,
                                                       m_render_subhost->scratch.emitter_indices,
                                                       m_render_subhost->scratch.emitter_draws);
    if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render_subhost->scratch.emitter_draws.data(),
                                            m_render_subhost->scratch.emitter_draws.size());
    }
    m_render_subhost->scratch.ui_batch.Clear();
    if (!ui::ShouldRenderNativeUiScreen(1u << 8u)) {
        Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
        return;
    }
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_render_subhost->ui_presenter.DrawWindow(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                              kMinigameHudRect, ui::kDefaultWindowLayer);
    const field::FishingPhase phase = fishing.controller.Phase();
    const f32 tension = std::clamp(fishing.controller.Tension(), 0.0f, 1.0f);
    const bool line_in_water =
        (phase == field::FishingPhase::CastRadar || phase == field::FishingPhase::UnderwaterWait ||
         phase == field::FishingPhase::HookedReel);
    const auto tension_pct = static_cast<u32>(std::lround(tension * kPercentScale));
    const auto depth_pct =
        static_cast<u32>(std::lround(std::clamp(fishing.controller.LureDepth(), 0.0f, 1.0f) * kPercentScale));
    const auto line = line_in_water
                          ? FormatStack("Spot {} {} R#{} L#{} D:{}% Fish:{} T:{}%",
                                        fishing.controller.ActiveSpot() + 1u, FishingPhaseLabel(phase),
                                        fishing.controller.SelectedRodId(), fishing.controller.SelectedLureId(),
                                        depth_pct, fishing.controller.ActiveFish().size(), tension_pct)
                          : FormatStack("Spot {} {} R#{} L#{} Fish:{}", fishing.controller.ActiveSpot() + 1u,
                                        FishingPhaseLabel(phase), fishing.controller.SelectedRodId(),
                                        fishing.controller.SelectedLureId(), fishing.controller.ActiveFish().size());
    (void)m_render_subhost->ui_presenter.DrawText(m_render_subhost->scratch.ui_batch, canvas,
                                                  kMinigameHudRect.x + kHudTextPaddingX,
                                                  kMinigameHudRect.y + kHudTextPaddingY, kCompactHudFontPx, line.View(),
                                                  kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    StrView fish_prompt = "Select";
    if (phase == field::FishingPhase::CastRadar)
        fish_prompt = "Cast";
    else if (phase == field::FishingPhase::UnderwaterWait)
        fish_prompt = "Tech Rhythm";
    else if (phase == field::FishingPhase::HookedReel)
        fish_prompt = "Reel / Slack";
    else if (phase == field::FishingPhase::CatchCard)
        fish_prompt = "Continue";
    const std::array<ui::RetailUiPresenter::FooterHint, 2> fish_hints{{{"[X]", fish_prompt}, {"[Menu]", "Exit"}}};
    m_render_subhost->ui_presenter.DrawFooterHints(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                                   fish_hints, ui::kDefaultWindowLayer + 2u, m_viewport_w,
                                                   m_viewport_h);
    constexpr ui::ChromeRect kTensionGaugeRect{22.0f, 34.0f, 120.0f, 5.0f};
    constexpr sdk::ColorRGBA kTensionGaugeColor{0.95f, 0.45f, 0.22f, 1.0f};
    constexpr ui::ChromeRect kAnglerRect{24.0f, 140.0f, 44.0f, 56.0f};
    constexpr ui::ChromeRect kLureRect{150.0f, 168.0f, 20.0f, 20.0f};
    constexpr usize kMaxFishIcons = 4u;
    constexpr usize kFishSpriteStride = 4u;
    constexpr f32 kFishStartX = 196.0f;
    constexpr f32 kFishStepX = 26.0f;
    constexpr f32 kFishY = 164.0f;
    constexpr f32 kFishW = 24.0f;
    constexpr f32 kFishH = 16.0f;
    if (phase == field::FishingPhase::HookedReel || tension > 0.0f) {
        ui::RetailUiPresenter::DrawGauge(m_render_subhost->scratch.ui_batch, canvas, kTensionGaugeRect, tension,
                                         kTensionGaugeColor, ui::kDefaultGaugeLayer);
    }
    (void)m_render_subhost->ui_presenter.DrawArtSprite(m_render_subhost->scratch.ui_batch, UIArt::Angler, 0u, canvas,
                                                       kAnglerRect, kWhiteColor, ui::kDefaultWindowLayer + 2u);
    (void)m_render_subhost->ui_presenter.DrawArtSprite(m_render_subhost->scratch.ui_batch, UIArt::Lures, 0u, canvas,
                                                       kLureRect, kWhiteColor, ui::kDefaultWindowLayer + 2u);
    const usize fish_count = std::min<usize>(fishing.controller.ActiveFish().size(), kMaxFishIcons);
    for (usize fi = 0u; fi < fish_count; ++fi) {
        (void)m_render_subhost->ui_presenter.DrawArtSprite(
            m_render_subhost->scratch.ui_batch, UIArt::Fish, fi * kFishSpriteStride, canvas,
            {kFishStartX + static_cast<f32>(fi) * kFishStepX, kFishY, kFishW, kFishH}, kWhiteColor,
            ui::kDefaultWindowLayer + 2u);
    }
    MergeUiBatch(m_render_subhost->scratch.ui_batch, m_render_subhost->scratch);
    Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
}

void SceneHost::RenderFairyVillageScene(const sdk::HostServiceTable* services, const FairyVillageScene& village) const {
    constexpr usize kMaxVisibleFairies = 5u;
    constexpr usize kFairySpriteStride = 6u;
    constexpr f32 kFairyStartX = 32.0f;
    constexpr f32 kFairyStepX = 44.0f;
    constexpr f32 kFairyY = 156.0f;
    constexpr f32 kFairyW = 28.0f;
    constexpr f32 kFairyH = 32.0f;
    constexpr ui::ChromeRect kJobIconRect{264.0f, 158.0f, 28.0f, 28.0f};
    m_render_subhost->scratch.chrome.clear_color = kVillageClearColor;
    ApplyCameraAndEnvironment(services, kVillageCamTarget, kVillageClearColor);
    m_render_subhost->scratch.emitter.BeginFrame();
    (void)village.controller.Render(m_render_subhost->scratch.emitter);
    m_render_subhost->scratch.emitter.FlushToMeshDraws(m_render_subhost->scratch.emitter_verts,
                                                       m_render_subhost->scratch.emitter_indices,
                                                       m_render_subhost->scratch.emitter_draws);
    if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render_subhost->scratch.emitter_draws.data(),
                                            m_render_subhost->scratch.emitter_draws.size());
    }
    m_render_subhost->scratch.ui_batch.Clear();
    if (!ui::ShouldRenderNativeUiScreen(1u << 9u)) {
        Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
        return;
    }
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_render_subhost->ui_presenter.DrawWindow(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                              kMinigameHudRect, ui::kDefaultWindowLayer);
    const auto line =
        FormatStack("Zone:{}  Food:{}  Culture:{}  Fairies:{}", CommuZoneLabel(village.controller.ActiveZone()),
                    village.controller.FoodStock(), village.controller.Culture(), village.controller.FairyCount());
    (void)m_render_subhost->ui_presenter.DrawText(m_render_subhost->scratch.ui_batch, canvas,
                                                  kMinigameHudRect.x + kHudTextPaddingX,
                                                  kMinigameHudRect.y + kHudTextPaddingY, kHudTextHeightPx, line.View(),
                                                  kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    u32 completed_expeditions = 0u;
    for (const auto& exp : village.controller.ActiveExpeditions()) {
        if (exp.completed) ++completed_expeditions;
    }
    if (completed_expeditions > 0u) {
        constexpr ui::ChromeRect kReadyBadgeRect{206.0f, 46.0f, 98.0f, 16.0f};
        constexpr f32 kReadyBadgePadX = 6.0f;
        constexpr f32 kReadyBadgePadY = 4.0f;
        m_render_subhost->ui_presenter.DrawWindow(m_render_subhost->scratch.ui_batch, ActiveWindowSkin(), canvas,
                                                  kReadyBadgeRect, ui::kDefaultWindowLayer + 2u);
        (void)m_render_subhost->ui_presenter.DrawText(
            m_render_subhost->scratch.ui_batch, canvas, kReadyBadgeRect.x + kReadyBadgePadX,
            kReadyBadgeRect.y + kReadyBadgePadY, kCompactHudFontPx,
            FormatStack("EXP READY: {}", completed_expeditions).View(),
            ui::LookupSkinPalette(ActiveWindowSkin()).accent, ui::kDefaultTextLayer + 2u, m_viewport_w, m_viewport_h);
    }
    const usize fairy_vis = std::min<usize>(std::max<usize>(1u, village.controller.FairyCount()), kMaxVisibleFairies);
    for (usize fi = 0u; fi < fairy_vis; ++fi) {
        (void)m_render_subhost->ui_presenter.DrawArtSprite(
            m_render_subhost->scratch.ui_batch, UIArt::Fairies, fi * kFairySpriteStride, canvas,
            {kFairyStartX + static_cast<f32>(fi) * kFairyStepX, kFairyY, kFairyW, kFairyH}, kWhiteColor,
            ui::kDefaultWindowLayer + 2u);
    }
    (void)m_render_subhost->ui_presenter.DrawArtSprite(m_render_subhost->scratch.ui_batch, UIArt::Jobs,
                                                       static_cast<usize>(village.controller.ActiveZone()), canvas,
                                                       kJobIconRect, kWhiteColor, ui::kDefaultWindowLayer + 2u);
    MergeUiBatch(m_render_subhost->scratch.ui_batch, m_render_subhost->scratch);
    Submit2DAndSprites(services, m_render_subhost->scratch, m_fade);
}

void SceneHost::RenderMenuScene(const sdk::HostServiceTable* services, const MenuScene& menu_scene) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    menu::CampMenuConfig cfg = menu_scene.config;
    const menu::CampMenuBindings bindings{
        .roster = const_cast<party::PartyRoster*>(&m_roster),
        .inventory = const_cast<party::Inventory*>(&m_inventory),
        .content = m_content,
        .config = &cfg,
        .in_dungeon = menu_scene.in_dungeon,
        .free_skill_notes = false,
        .allow_dev_room = (CanEnterDevRoom() == DevRoomEntryVerdict::Allowed),
    };
    ui::RenderCampMenu(menu_scene.camp_menu, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch,
                       bindings, static_cast<u32>(m_tick_count), static_cast<u32>(m_play_seconds), m_viewport_w,
                       m_viewport_h);
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

void SceneHost::RenderInnScene(const sdk::HostServiceTable* services, const InnScene& inn) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    ui::RenderInn(inn.controller, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch, m_roster,
                  m_inventory, ActiveWindowSkin(), static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

void SceneHost::RenderShopScene(const sdk::HostServiceTable* services, const ShopScene& shop) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    if (m_content != nullptr) {
        ui::RenderShop(shop.controller, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch, *m_content,
                       m_inventory, ActiveWindowSkin(), static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h,
                       &m_roster);
    }
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

} // namespace bof3::scene
