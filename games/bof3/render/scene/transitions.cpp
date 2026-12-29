#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <utility>

namespace bof3::scene {

void PopulateNpcStates(FieldScene& field, const FieldMap& area);
void SyncFieldPartyPositions(FieldScene& field, bool init_both);

void SceneHost::CaptureReturnLocation() noexcept {
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        m_return_location.area_id = field->area_id;
        m_return_location.area_slug = field->area_slug;
        m_return_location.position = field->controller.Leader().position;
        m_return_location.facing = field->controller.Leader().facing;
        m_return_location.valid = true;
    }
}

void SceneHost::ReturnToField() {
    if (m_scene_stack.Depth() >= 2u) {
        const IScene* below = m_scene_stack.At(m_scene_stack.Depth() - 2u);
        const Opt<SceneKind> below_kind = below != nullptr ? below->BuiltinKind() : Opt<SceneKind>{};
        if (below_kind == SceneKind::Field || below_kind == SceneKind::Camp || below_kind == SceneKind::WorldMap) {
            (void)PopScene();
            return;
        }
    }
    if (m_return_location.valid) {
        EnterField(m_return_location.area_id, m_return_location.area_slug, m_return_location.position);
        if (auto* field = std::get_if<FieldScene>(&m_scene)) {
            field->controller.SetLeaderFacing(m_return_location.facing);
        }
    } else {
        EnterField(kDaunaMineAreaId, "area024");
    }
}

void SceneHost::BeginFieldWarpFade(u16 target_area, StrView target_slug, Opt<Vec3> target_pos, bool to_world_map) {
    m_fade.active = true;
    m_fade.fading_out = true;
    m_fade.fade_only = false;
    m_fade.alpha = 0.0f;
    m_fade.target_area = target_area;
    m_fade.target_slug = Str{target_slug};
    m_fade.target_pos = target_pos;
    m_fade.to_world_map = to_world_map;
    m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
}

void SceneHost::EnterTitle(const io::Vfs* vfs) {
    m_runtime.Memory().ResetScene(true);
    (void)ResetSceneStack(MakeTitleSceneNode(m_services));
    if (auto* title = std::get_if<TitleScene>(&m_scene)) {
        title->overlay.Reset(m_hero_name, vfs, &m_story_audio->spu_synth);
        title->config.window_style = m_window_style;
        title->config.window_clut = m_window_clut;
        title->config.message_speed = m_message_speed;
        title->config.mono_sound = m_mono_sound;
        title->config.autorun = m_autorun;
        title->config.controller_preset = m_controller_preset;
        for (usize p = 0u; p < save::kPs1MemCardPortCount; ++p) {
            if (m_memcards[p].size() == save::kPs1MemCardSize) {
                const auto port = p == 0u ? save::MemoryCardPort::Port1 : save::MemoryCardPort::Port2;
                [[maybe_unused]] const auto loaded = title->overlay.MemoryCards().LoadCard(port, m_memcards[p]);
            }
        }
    }
    PlayTitleMusic();
    m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
}

void SceneHost::PrepareRestoredFieldScene(FieldScene& field, Opt<Vec3> explicit_spawn) {
    LoadFieldAreaData(field, explicit_spawn);
    SyncFieldPartyForms(field);
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    PopulateNpcStates(field, area);
    SyncFieldPartyPositions(field, true);
    if (!field.curr_party_pos.empty()) {
        if (const MusicZone* mz = area.Zone({field.curr_party_pos[0].x, field.curr_party_pos[0].z}); mz != nullptr) {
            field.active_music_zone_track = mz->Track(m_story, m_chapter);
        }
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void SceneHost::RestoreSuspendedFieldArea(const FieldMap* area, u32 area_index) noexcept {
    if (area != nullptr) m_current_area = area;
    m_current_area_index = area_index;
}

void SceneHost::OnFieldResumed(FieldScene& field) {
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
    if (m_current_area != nullptr) {
        const Vec3 lp = field.controller.Leader().position;
        PlayAreaMusic(*m_current_area, {lp.x, lp.z});
    }
}

void SceneHost::EnterField(u16 area_id, StrView area_slug, Opt<Vec3> explicit_spawn) {
    m_runtime.Memory().ResetScene(true);
    FieldScene field{};
    field.area_id = area_id;
    field.area_slug = Str(area_slug);
    PrepareRestoredFieldScene(field, explicit_spawn);
    (void)ResetSceneStack(MakeFieldSceneNode(std::move(field), m_current_area, m_current_area_index));
    if (m_enhanced.auto_save_enabled && !IsDevRoomArea(area_id) && m_tick_count > 0u) {
        if (SaveToSlot(extras::kAutoSaveSlot)) ShowToast("Auto-Saved");
    }
}

void SceneHost::EnterBattle(u16 encounter_id, Span<const Enemy> enemies, bool scripted) {
    CaptureReturnLocation();
    BattleScene battle{};
    PopulateBattleSceneState(battle, encounter_id, enemies, scripted);
    PlayBattleMusic(encounter_id);
    if (ActiveSceneKind() == SceneKind::Battle) {
        (void)ReplaceScene(MakeBattleSceneNode(std::move(battle)));
    } else {
        (void)PushScene(MakeBattleSceneNode(std::move(battle)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void SceneHost::ApplyMenuConfig(const menu::CampMenuConfig& cfg, battle::FormationId formation) noexcept {
    m_window_style = cfg.window_skin;
    m_window_clut = cfg.window_clut;
    m_message_speed = cfg.message_speed;
    m_mono_sound = !cfg.stereo;
    m_cursor_memory = cfg.cursor_memory;
    m_vibration = cfg.vibration;
    m_autorun = cfg.auto_run;
    m_controller_preset = cfg.controller_preset;
    m_battle_formation = formation;
    SyncAudioMix();
}

void SceneHost::EnterCamp(u16 return_area_id, const FieldMap* camp_map,
                          Span<const menu::MasterDollEntry> unlocked_masters) {
    CaptureReturnLocation();
    const FieldMap* resolved_camp_map = camp_map;
    if (resolved_camp_map == nullptr && m_content != nullptr) {
        resolved_camp_map = m_area_cache.GetOrLoad(*m_content, return_area_id);
    }
    if (resolved_camp_map == nullptr) resolved_camp_map = m_current_area;

    std::vector<menu::MasterDollEntry> default_dolls{};
    Span<const menu::MasterDollEntry> dolls = unlocked_masters;
    if (dolls.empty()) {
        constexpr usize kDefaultStarterDolls = 3u;
        const CharacterId leader = !m_roster.active_members.empty() ? m_roster.active_members.front() : m_roster.leader;
        const auto cur_master = party::MasterRoster::CurrentMaster(m_roster, leader);
        for (const auto& rec : m_story_audio->masters.All()) {
            const auto id_u32 = static_cast<u32>(rec.id);
            const bool apprenticed = cur_master.has_value() && *cur_master == rec.id;
            if (id_u32 < kDefaultStarterDolls || apprenticed) {
                default_dolls.push_back(menu::MasterDollEntry{
                    .master_id = id_u32,
                    .name = rec.name.empty() ? Str{rec.slug} : rec.name,
                    .texture_id = menu::kDefaultMasterDollTexBaseId + id_u32,
                    .apprenticed = apprenticed,
                });
            }
        }
        dolls = default_dolls;
    }
    CampSceneState camp{};
    camp.return_area_id = return_area_id;
    camp.scene.Enter(return_area_id, resolved_camp_map, m_roster, dolls);
    if (ActiveSceneKind() == SceneKind::Camp) {
        (void)ReplaceScene(MakeCampSceneNode(std::move(camp)));
    } else {
        (void)PushScene(MakeCampSceneNode(std::move(camp)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void SceneHost::EnterMenu(menu::CampMenuTab tab, bool in_dungeon) {
    CaptureReturnLocation();
    MenuScene menu_scene{};
    menu_scene.in_dungeon = in_dungeon;
    menu_scene.config.window_skin = m_window_style;
    menu_scene.config.window_clut = m_window_clut;
    menu_scene.config.message_speed = m_message_speed;
    menu_scene.config.stereo = !m_mono_sound;
    menu_scene.config.cursor_memory = m_cursor_memory;
    menu_scene.config.vibration = m_vibration;
    menu_scene.config.auto_run = m_autorun;
    menu_scene.config.controller_preset = m_controller_preset;
    menu_scene.camp_menu.SetFormation(m_battle_formation);
    menu_scene.camp_menu.Open(tab);
    if (m_cursor_memory) menu_scene.camp_menu.RestoreCursorMemory(m_camp_cursor_memory);
    if (ActiveSceneKind() == SceneKind::Menu) {
        (void)ReplaceScene(MakeMenuSceneNode(std::move(menu_scene)));
    } else {
        (void)PushScene(MakeMenuSceneNode(std::move(menu_scene)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void SceneHost::EnterInn(const menu::InnOffer& offer) {
    CaptureReturnLocation();
    menu::InnOffer resolved = offer;
    resolved.offer_save = true;
    InnScene inn{};
    inn.controller.Open(resolved);
    if (ActiveSceneKind() == SceneKind::Inn) {
        (void)ReplaceScene(MakeInnSceneNode(std::move(inn)));
    } else {
        (void)PushScene(MakeInnSceneNode(std::move(inn)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void SceneHost::EnterShop(u32 store_index, const GameContent& content, const menu::ShopConfig& cfg) {
    CaptureReturnLocation();
    ShopScene shop{};
    shop.controller.Open(store_index, content, cfg, nullptr, &m_catalog_view);
    if (ActiveSceneKind() == SceneKind::Shop) {
        (void)ReplaceScene(MakeShopSceneNode(std::move(shop)));
    } else {
        (void)PushScene(MakeShopSceneNode(std::move(shop)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

bool SceneHost::EnterWorldMap(u16 world_area_id, const FieldMap* field_map, const WorldMapContent* content,
                              u16 return_from_area) {
    CaptureReturnLocation();
    m_runtime.Memory().ResetScene(true);
    WorldMapScene wm{};
    wm.world_area_id = world_area_id;
    const WorldMapContent* resolved_content = content;
    if (resolved_content == nullptr && m_content != nullptr) {
        resolved_content = &m_content->world_map;
    }
    const FieldMap* resolved_map = field_map;
    if (resolved_map == nullptr && m_content != nullptr) {
        resolved_map = m_area_cache.GetOrLoad(*m_content, world_area_id);
    }
    if (!wm.controller.EnterRegion(world_area_id, resolved_map, resolved_content, return_from_area, &Bus())) {
        return false;
    }
    (void)ResetSceneStack(MakeWorldMapSceneNode(std::move(wm)));
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
    return true;
}

bool SceneHost::EnterFishing(u32 spot_index, const bof3::core::CatalogView* catalog) {
    CaptureReturnLocation();
    FishingScene fishing{};
    fishing.spot_index = spot_index;
    const bof3::core::CatalogView* resolved = catalog;
    if (resolved == nullptr && m_catalog_view.HasCatalog()) {
        resolved = &m_catalog_view;
    }
    if (resolved != nullptr) fishing.controller.HydrateFromCatalog(*resolved);
    if (!fishing.controller.EnterSpot(spot_index)) return false;
    if (ActiveSceneKind() == SceneKind::Fishing) {
        (void)ReplaceScene(MakeFishingSceneNode(std::move(fishing)));
    } else {
        (void)PushScene(MakeFishingSceneNode(std::move(fishing)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
    return true;
}

void SceneHost::EnterFairyVillage(field::CommuZone zone, const bof3::core::CatalogView* catalog) {
    CaptureReturnLocation();
    FairyVillageScene village{};
    village.zone = zone;
    const bof3::core::CatalogView* resolved = catalog;
    if (resolved == nullptr && m_catalog_view.HasCatalog()) {
        resolved = &m_catalog_view;
    }
    if (resolved != nullptr) village.controller.HydrateFromCatalog(*resolved);
    village.controller.SetActiveZone(zone);
    if (ActiveSceneKind() == SceneKind::FairyVillage) {
        (void)ReplaceScene(MakeFairyVillageSceneNode(std::move(village)));
    } else {
        (void)PushScene(MakeFairyVillageSceneNode(std::move(village)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

bool SceneHost::QuickSave() {
    if (!CanSaveToMemoryCard()) return false;
    if (!SaveToSlot(extras::kQuickSaveSlot)) return false;
    ShowToast("Quick-Saved");
    PlaySfxCue(sfx::kConfirm);
    return true;
}

bool SceneHost::QuickLoad() {
    if (!LoadFromSlot(extras::kQuickSaveSlot)) return false;
    ShowToast("Quick-Loaded");
    PlaySfxCue(sfx::kConfirm);
    return true;
}

bool SceneHost::SwapPartyMember(usize active_idx, usize reserve_idx) {
    if (active_idx >= m_roster.active_members.size() || reserve_idx >= m_roster.reserve_members.size()) return false;
    std::swap(m_roster.active_members[active_idx], m_roster.reserve_members[reserve_idx]);
    if (active_idx == 0u && !m_roster.active_members.empty()) m_roster.leader = m_roster.active_members.front();
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        SyncFieldPartyForms(*field);
        SyncFieldPartyPositions(*field, true);
    }
    ShowToast("Party Swapped");
    return true;
}

void SceneHost::SetPartyLimit(u32 limit) {
    m_enhanced.party_limit = limit;
    if (limit > 0u) {
        while (m_roster.active_members.size() > limit) {
            const CharacterId moved = m_roster.active_members.back();
            m_roster.active_members.pop_back();
            m_roster.reserve_members.push_back(moved);
        }
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        SyncFieldPartyForms(*field);
        SyncFieldPartyPositions(*field, true);
    }
    extras::OnPartyStateAchievements(m_achievements, m_roster.active_members.size(), 1, m_tick_count);
}

void SceneHost::ApplyEnhancedVanillaCaps(bool vanilla) noexcept {
    m_enhanced.vanilla_caps = vanilla;
    m_scaling_state.vanilla_caps = vanilla;
}

} // namespace bof3::scene
