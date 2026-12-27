#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/render/ui/ui_widgets_render.hpp>

#include "scene_host_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3::scene {
namespace {

constexpr usize kStackTextCap = 96u;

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

constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kHurtFlashColor{1.0f, 0.30f, 0.25f, 1.0f};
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

[[nodiscard]] StackText<kStackTextCap> ResolveBattleDropName(const GameContent* content, u32 item_id) {
    if (content != nullptr) {
        for (const Item& item : content->items) {
            if (item.id == item_id && !item.name.empty()) return FormatStack<kStackTextCap>("{}", item.name);
        }
    }
    return FormatStack<kStackTextCap>("Item #{}", item_id);
}

[[nodiscard]] StackText<kStackTextCap> ResolveBattleSkillName(const GameContent* content, u32 skill_id) {
    if (content != nullptr) {
        for (const Ability& ab : content->abilities) {
            if (ab.id == skill_id && !ab.name.empty()) return FormatStack<kStackTextCap>("{}", ab.name);
        }
        if (skill_id < content->abilities.size() && !content->abilities[skill_id].name.empty()) {
            return FormatStack<kStackTextCap>("{}", content->abilities[skill_id].name);
        }
    }
    return FormatStack<kStackTextCap>("Skill #{}", skill_id);
}

void RenderBattleVictoryWindow(const BattleScene& battle, const GameContent* content,
                               const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                               const ViewportCanvas& canvas, const ui::SkinPalette& pal, u32 viewport_w,
                               u32 viewport_h) {
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kBodyFontPx = 9.0f;
    constexpr f32 kTitleFontPx = 10.0f;
    constexpr u32 kOverlayLayerOffset = 3u;
    constexpr ui::ChromeRect kVicRect{44.0f, 60.0f, 232.0f, 102.0f};
    constexpr f32 kVicTextX = 56.0f;
    constexpr f32 kVicTitleY = 70.0f;
    constexpr f32 kVicBodyY = 92.0f;
    constexpr f32 kVicDropStartY = 108.0f;
    constexpr f32 kVicDropStepY = 12.0f;
    constexpr usize kMaxDropLines = 2u;
    constexpr f32 kVicLevelStartY = 90.0f;
    constexpr f32 kVicLevelStepY = 22.0f;
    constexpr f32 kVicGainOffsetY = 10.0f;
    constexpr f32 kVicSkillY = 144.0f;
    constexpr usize kMaxLevelUpLines = 2u;
    const u32 text_layer = ui::kDefaultTextLayer + kOverlayLayerOffset;

    presenter.DrawWindow(out, skin, canvas, kVicRect, ui::kDefaultWindowLayer + kOverlayLayerOffset);
    if (battle.end_state.step == story::battle::BatlEndStep::ExpSplit) {
        (void)presenter.DrawText(out, canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Victory!", pal.accent, text_layer,
                                 viewport_w, viewport_h);
        (void)presenter.DrawText(out, canvas, kVicTextX, kVicBodyY, kBodyFontPx,
                                 FormatStack("EXP Gained: {}", battle.end_state.rewards.total_xp).View(), pal.text,
                                 text_layer, viewport_w, viewport_h);
        return;
    }
    if (battle.end_state.step == story::battle::BatlEndStep::LevelUp) {
        (void)presenter.DrawText(out, canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Level Up!", pal.accent, text_layer,
                                 viewport_w, viewport_h);
        StackText<kStackTextCap> learned_skill{};
        for (usize i = 0u; i < std::min<usize>(battle.level_ups.size(), kMaxLevelUpLines); ++i) {
            const auto& lu = battle.level_ups[i];
            const f32 base_y = kVicLevelStartY + static_cast<f32>(i) * kVicLevelStepY;
            (void)presenter.DrawText(out, canvas, kVicTextX, base_y, kBodyFontPx,
                                     FormatStack("{} LV {} -> {}", lu.name, lu.previous_level, lu.new_level).View(),
                                     pal.accent, text_layer, viewport_w, viewport_h);
            const auto gains = FormatStack("HP+{} AP+{} P+{} D+{} A+{} I+{}", lu.hp_gain, lu.ap_gain, lu.pwr_gain,
                                           lu.def_gain, lu.agl_gain, lu.int_gain);
            (void)presenter.DrawText(out, canvas, kVicTextX, base_y + kVicGainOffsetY, kSmallFontPx, gains.View(),
                                     pal.text, text_layer, viewport_w, viewport_h);
            if (learned_skill.len == 0u && !lu.unlocked_skills.empty()) {
                const auto skill_name = ResolveBattleSkillName(content, lu.unlocked_skills[0]);
                learned_skill = FormatStack("Learned {}!", skill_name.View());
            }
        }
        if (learned_skill.len > 0u) {
            (void)presenter.DrawText(out, canvas, kVicTextX, kVicSkillY, kSmallFontPx, learned_skill.View(), pal.accent,
                                     text_layer, viewport_w, viewport_h);
        }
        return;
    }
    (void)presenter.DrawText(out, canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Spoils of Battle", pal.accent,
                             text_layer, viewport_w, viewport_h);
    (void)presenter.DrawText(out, canvas, kVicTextX, kVicBodyY, kBodyFontPx,
                             FormatStack("Zenny: +{} Z", battle.end_state.rewards.total_zenny).View(), pal.text,
                             text_layer, viewport_w, viewport_h);
    const auto& drops = battle.end_state.rewards.drops;
    for (usize i = 0u; i < std::min<usize>(drops.size(), kMaxDropLines); ++i) {
        const f32 dy = kVicDropStartY + static_cast<f32>(i) * kVicDropStepY;
        const auto drop_name = ResolveBattleDropName(content, drops[i].first);
        (void)presenter.DrawText(out, canvas, kVicTextX, dy, kSmallFontPx,
                                 FormatStack("Found: {}!", drop_name.View()).View(), pal.accent, text_layer, viewport_w,
                                 viewport_h);
    }
}

} // namespace

void RenderBattleOverlayWindows(const BattleScene& battle, const GameContent* content,
                                const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                                u32 viewport_w, u32 viewport_h) {
    constexpr ui::ChromeRect kExamineRect{20.0f, 44.0f, 280.0f, 24.0f};
    constexpr f32 kExamineTextX = 28.0f;
    constexpr f32 kExamineTextY = 51.0f;
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kGameOverFontPx = 11.0f;
    constexpr u32 kOverlayLayerOffset = 3u;
    constexpr ui::ChromeRect kDefRect{64.0f, 84.0f, 192.0f, 56.0f};
    constexpr f32 kDefTitleX = 114.0f;
    constexpr f32 kDefTitleY = 98.0f;
    constexpr f32 kDefPromptX = 84.0f;
    constexpr f32 kDefPromptY = 118.0f;

    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto pal = ui::LookupSkinPalette(skin);
    if (battle.examine_ticks > 0u && !battle.examine_report.empty()) {
        presenter.DrawWindow(out, skin, canvas, kExamineRect, ui::kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, canvas, kExamineTextX, kExamineTextY, kSmallFontPx, battle.examine_report,
                                 pal.accent, ui::kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
    if (battle.phase == BattlePhase::Victory) {
        RenderBattleVictoryWindow(battle, content, presenter, out, skin, canvas, pal, viewport_w, viewport_h);
    } else if (battle.phase == BattlePhase::Defeat) {
        presenter.DrawWindow(out, skin, canvas, kDefRect, ui::kDefaultWindowLayer + kOverlayLayerOffset);
        (void)presenter.DrawText(out, canvas, kDefTitleX, kDefTitleY, kGameOverFontPx, "Game Over", kHurtFlashColor,
                                 ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
        (void)presenter.DrawText(out, canvas, kDefPromptX, kDefPromptY, kSmallFontPx, "Press Confirm to Return",
                                 pal.text, ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
    }
}

void ShellHost::RenderCampScene(const sdk::HostServiceTable* services, const CampSceneState& camp) const {
    sim::Entity leader = m_roster.leader;
    if (leader == sim::kNullEntity && !m_roster.active_members.empty()) {
        leader = m_roster.active_members.front();
    }
    const usize leader_slot = ResolvePartySpriteSlot(m_world.Registry(), leader);
    const u64 leader_tex = kSpriteTexBaseId + leader_slot;
    if (m_content != nullptr && leader_slot < m_content->sprites.size()) {
        UploadEnemyImageCached(services, m_render.uploaded_stamps, leader_tex, m_content->sprites[leader_slot]);
    }
    camp.scene.BuildRenderBatch(m_render.camp_batch, leader_tex);
    if (sdk::SupportsRender(services)) {
        if (services->render->set_camera != nullptr) {
            (void)services->render->set_camera(services->host, &m_render.camp_batch.camera);
        }
        if (services->render->set_environment != nullptr) {
            (void)services->render->set_environment(services->host, &m_render.camp_batch.environment);
        }
        if (!m_render.camp_batch.vertices.empty() && services->render->draw_meshes != nullptr) {
            const sdk::MeshDraw mesh{m_render.camp_batch.vertices.data(),
                                     m_render.camp_batch.vertices.size(),
                                     m_render.camp_batch.indices.data(),
                                     m_render.camp_batch.indices.size(),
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
        m_render.sprites.assign(m_render.camp_batch.sprites.begin(), m_render.camp_batch.sprites.end());
    }
    if (!camp.scene.ActiveDialogue().empty()) {
        m_render.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kCampDialogueRect,
                                  ui::kDefaultWindowLayer);
        (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kCampDialogueRect.x + kHudTextPaddingX,
                                      kCampDialogueRect.y + kHudTextPaddingY, kHudTextHeightPx,
                                      camp.scene.ActiveDialogue(), kWhiteColor, ui::kDefaultTextLayer, m_viewport_w,
                                      m_viewport_h);
        MergeUiBatch(m_render.ui_batch, m_render);
    }
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderWorldMapScene(const sdk::HostServiceTable* services, const WorldMapScene& wm) const {
    const u64 atlas_tex_id = kAtlasTexBaseId + wm.world_area_id;
    const FieldMap* fm = wm.controller.ActiveFieldMap();
    if (fm != nullptr && fm->atlas_width > 0u && fm->atlas_height > 0u) {
        UploadRawCached(services, m_render.uploaded_stamps, atlas_tex_id, fm->atlas_width, fm->atlas_height,
                        ByteSpan{fm->atlas.data(), fm->atlas.size()});
    }
    const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
    (void)world::RenderWorldMap(wm.controller, m_area_presenter, m_render.emitter,
                                {.frame_count = m_tick_count,
                                 .aspect_ratio = aspect,
                                 .allow_widescreen = true,
                                 .atlas_texture_id = atlas_tex_id});
    const sdk::ColorRGBA clear = fm != nullptr ? SafeColor(fm->clear_color) : kWorldClearColor;
    m_render.chrome.clear_color = clear;
    ApplyCameraAndEnvironment(services, wm.controller.LeaderPosition(), clear);
    const auto draws = m_area_presenter.LastMeshDraws();
    m_render.meshes.assign(draws.begin(), draws.end());
    if (m_render.emitter.PrimitiveCount() > 0u) {
        FlushEmitterAndSubmitMeshes(services, m_render.emitter, m_render);
    } else if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.meshes.data(), m_render.meshes.size());
    }
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderFishingScene(const sdk::HostServiceTable* services, const FishingScene& fishing) const {
    m_render.chrome.clear_color = kFishingClearColor;
    ApplyCameraAndEnvironment(services, kFishingCamTarget, kFishingClearColor);
    m_render.emitter.BeginFrame();
    (void)fishing.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    m_render.ui_batch.Clear();
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect, ui::kDefaultWindowLayer);
    const f32 tension = std::clamp(fishing.controller.Tension(), 0.0f, 1.0f);
    const auto tension_pct = static_cast<u32>(std::lround(tension * kPercentScale));
    const auto line =
        FormatStack("Spot {}  {}  Fish:{}  Tension:{}%", fishing.controller.ActiveSpot() + 1u,
                    FishingPhaseLabel(fishing.controller.Phase()), fishing.controller.ActiveFish().size(), tension_pct);
    (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
                                  kMinigameHudRect.y + kHudTextPaddingY, kHudTextHeightPx, line.View(), kWhiteColor,
                                  ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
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
    ui::RetailUiPresenter::DrawGauge(m_render.ui_batch, canvas, kTensionGaugeRect, tension, kTensionGaugeColor,
                                     ui::kDefaultGaugeLayer);
    (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Angler, 0u, canvas, kAnglerRect, kWhiteColor,
                                       ui::kDefaultWindowLayer + 2u);
    (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Lures, 0u, canvas, kLureRect, kWhiteColor,
                                       ui::kDefaultWindowLayer + 2u);
    const usize fish_count = std::min<usize>(fishing.controller.ActiveFish().size(), kMaxFishIcons);
    for (usize fi = 0u; fi < fish_count; ++fi) {
        (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Fish, fi * kFishSpriteStride, canvas,
                                           {kFishStartX + static_cast<f32>(fi) * kFishStepX, kFishY, kFishW, kFishH},
                                           kWhiteColor, ui::kDefaultWindowLayer + 2u);
    }
    MergeUiBatch(m_render.ui_batch, m_render);
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderFairyVillageScene(const sdk::HostServiceTable* services, const FairyVillageScene& village) const {
    constexpr usize kMaxVisibleFairies = 5u;
    constexpr usize kFairySpriteStride = 6u;
    constexpr f32 kFairyStartX = 32.0f;
    constexpr f32 kFairyStepX = 44.0f;
    constexpr f32 kFairyY = 156.0f;
    constexpr f32 kFairyW = 28.0f;
    constexpr f32 kFairyH = 32.0f;
    constexpr ui::ChromeRect kJobIconRect{264.0f, 158.0f, 28.0f, 28.0f};
    m_render.chrome.clear_color = kVillageClearColor;
    ApplyCameraAndEnvironment(services, kVillageCamTarget, kVillageClearColor);
    m_render.emitter.BeginFrame();
    (void)village.controller.Render(m_render.emitter);
    m_render.emitter.FlushToMeshDraws(m_render.emitter_verts, m_render.emitter_indices, m_render.emitter_draws);
    if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
        (void)services->render->draw_meshes(services->host, m_render.emitter_draws.data(),
                                            m_render.emitter_draws.size());
    }
    m_render.ui_batch.Clear();
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_ui_presenter.DrawWindow(m_render.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect, ui::kDefaultWindowLayer);
    const auto line =
        FormatStack("Zone:{}  Food:{}  Culture:{}  Fairies:{}", CommuZoneLabel(village.controller.ActiveZone()),
                    village.controller.FoodStock(), village.controller.Culture(), village.controller.FairyCount());
    (void)m_ui_presenter.DrawText(m_render.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
                                  kMinigameHudRect.y + kHudTextPaddingY, kHudTextHeightPx, line.View(), kWhiteColor,
                                  ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    const usize fairy_vis = std::min<usize>(std::max<usize>(1u, village.controller.FairyCount()), kMaxVisibleFairies);
    for (usize fi = 0u; fi < fairy_vis; ++fi) {
        (void)m_ui_presenter.DrawArtSprite(
            m_render.ui_batch, UIArt::Fairies, fi * kFairySpriteStride, canvas,
            {kFairyStartX + static_cast<f32>(fi) * kFairyStepX, kFairyY, kFairyW, kFairyH}, kWhiteColor,
            ui::kDefaultWindowLayer + 2u);
    }
    (void)m_ui_presenter.DrawArtSprite(m_render.ui_batch, UIArt::Jobs,
                                       static_cast<usize>(village.controller.ActiveZone()), canvas, kJobIconRect,
                                       kWhiteColor, ui::kDefaultWindowLayer + 2u);
    MergeUiBatch(m_render.ui_batch, m_render);
    Submit2DAndSprites(services, m_render, m_fade);
}

void ShellHost::RenderMenuScene(const sdk::HostServiceTable* services, const MenuScene& menu_scene) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    menu::CampMenuConfig cfg = menu_scene.config;
    const menu::CampMenuBindings bindings{
        .registry = const_cast<sim::EntityStore*>(&m_world.Registry()),
        .roster = const_cast<party::PartyRoster*>(&m_roster),
        .inventory = const_cast<party::Inventory*>(&m_inventory),
        .content = m_content,
        .config = &cfg,
        .in_dungeon = menu_scene.in_dungeon,
        .free_skill_notes = false,
        .allow_dev_room = (CanEnterDevRoom() == DevRoomEntryVerdict::Allowed),
    };
    ui::RenderCampMenu(menu_scene.camp_menu, m_ui_presenter, m_render.ui_batch, bindings,
                       static_cast<u32>(m_tick_count), static_cast<u32>(m_play_seconds), m_viewport_w, m_viewport_h);
    AppendScenePhaseHudOverlays(m_render.ui_batch);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
}

void ShellHost::RenderInnScene(const sdk::HostServiceTable* services, const InnScene& inn) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    ui::RenderInn(inn.controller, m_ui_presenter, m_render.ui_batch, m_roster, m_inventory, ActiveWindowSkin(),
                  static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    AppendScenePhaseHudOverlays(m_render.ui_batch);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
}

void ShellHost::RenderShopScene(const sdk::HostServiceTable* services, const ShopScene& shop) const {
    ClearWorldDrawState(services);
    m_render.ui_batch.Clear();
    if (m_content != nullptr) {
        ui::RenderShop(shop.controller, m_ui_presenter, m_render.ui_batch, *m_content, m_inventory, ActiveWindowSkin(),
                       static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h, &m_world.Registry(), &m_roster);
    }
    AppendScenePhaseHudOverlays(m_render.ui_batch);
    SubmitUiBatchWithFade(services, m_render.ui_batch, m_fade, m_render);
}

namespace {

void AppendBossHpBarOverlay(const ShellHost& host, const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& batch,
                            const ViewportCanvas& canvas, ui::WindowSkin skin, u32 viewport_w, u32 viewport_h) {
    const auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    if (battle == nullptr || battle->enemies.empty()) return;
    const bool is_boss = host.Bosses().Find(battle->encounter_id) != nullptr ||
                         (!battle->enemy_defs.empty() && battle->enemy_defs.front().boss);
    if (!is_boss) return;
    const sim::Entity boss_e = battle->enemies.front();
    const auto& reg = host.Registry();
    const auto* vit = reg.valid(boss_e) ? reg.try_get<party::Vitals>(boss_e) : nullptr;
    const auto* res = reg.valid(boss_e) ? reg.try_get<party::ResolvedAttributes>(boss_e) : nullptr;
    if (vit == nullptr || res == nullptr || res->max_hp <= 0 || vit->hp <= 0) return;

    constexpr u32 kOverlayWinLayer = ui::kDefaultWindowLayer + 6u;
    constexpr u32 kOverlayTextLayer = ui::kDefaultTextLayer + 6u;
    constexpr f32 kSmallPx = 7.5f;
    constexpr ui::ChromeRect kBossRect{70.0f, 24.0f, 180.0f, 20.0f};
    constexpr ui::ChromeRect kBossBar{76.0f, 36.0f, 168.0f, 4.0f};
    presenter.DrawWindow(batch, skin, canvas, kBossRect, kOverlayWinLayer);
    const f32 ratio = std::clamp(static_cast<f32>(vit->hp) / static_cast<f32>(res->max_hp), 0.0f, 1.0f);
    ui::RetailUiPresenter::DrawGauge(batch, canvas, kBossBar, ratio, kHurtFlashColor, kOverlayWinLayer + 1u);
    const StrView boss_name = (!battle->enemy_defs.empty() && !battle->enemy_defs.front().name.empty())
                                  ? StrView{battle->enemy_defs.front().name}
                                  : StrView{"Boss"};
    const auto hp_line = FormatStack("{} {}/{}", boss_name, vit->hp, res->max_hp);
    constexpr f32 kBossTextPadX = 6.0f;
    constexpr f32 kBossTextPadY = 3.0f;
    (void)presenter.DrawText(batch, canvas, kBossRect.x + kBossTextPadX, kBossRect.y + kBossTextPadY, kSmallPx,
                             hp_line.View(), kWhiteColor, kOverlayTextLayer, viewport_w, viewport_h);
}

} // namespace

void ShellHost::AppendScenePhaseHudOverlays(ui::UiDrawBatch& batch) const {
    const OverlayFramePlan plan = BuildCurrentOverlayPlan(false);
    if (!plan.allow_gameplay_hud && !plan.allow_gameplay_notices && !plan.allow_dragon_tier_badge) return;

    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    const ui::WindowSkin skin = ActiveWindowSkin();
    constexpr u32 kOverlayWinLayer = ui::kDefaultWindowLayer + 6u;
    constexpr u32 kOverlayTextLayer = ui::kDefaultTextLayer + 6u;
    constexpr f32 kSmallPx = 7.5f;

    constexpr f32 kBadgePadX = 6.0f;
    constexpr f32 kBadgePadY = 4.0f;
    if (plan.allow_dragon_tier_badge && m_enhanced.show_dragon_tier_badge &&
        (m_scaling_state.dragon_tier > 0 || m_scaling_state.active_curve != sim::scaling::ScaleCurve::Off)) {
        constexpr ui::ChromeRect kDtRect{258.0f, 6.0f, 56.0f, 16.0f};
        m_ui_presenter.DrawWindow(batch, skin, canvas, kDtRect, kOverlayWinLayer);
        const auto dt_label = FormatStack("DT {}", m_scaling_state.dragon_tier);
        (void)m_ui_presenter.DrawText(batch, canvas, kDtRect.x + kBadgePadX, kDtRect.y + kBadgePadY, kSmallPx,
                                      dt_label.View(), kWhiteColor, kOverlayTextLayer, m_viewport_w, m_viewport_h);
    }

    if (plan.allow_gameplay_notices && m_toast.Active()) {
        constexpr ui::ChromeRect kToastRect{76.0f, 6.0f, 168.0f, 16.0f};
        m_ui_presenter.DrawWindow(batch, skin, canvas, kToastRect, kOverlayWinLayer);
        (void)m_ui_presenter.DrawText(batch, canvas, kToastRect.x + kBadgePadX, kToastRect.y + kBadgePadY, kSmallPx,
                                      m_toast.View(), kWhiteColor, kOverlayTextLayer, m_viewport_w, m_viewport_h);
    }

    if (plan.allow_gameplay_hud && m_enhanced.show_boss_hp_bar) {
        AppendBossHpBarOverlay(*this, m_ui_presenter, batch, canvas, skin, m_viewport_w, m_viewport_h);
    }
}

} // namespace bof3::scene
