#include <bof3/assets/schema/map_geometry.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace bof3::scene {

void PopulateNpcStates(FieldScene& field, const FieldMap& area);
void SyncFieldPartyPositions(FieldScene& field, bool init_both);
void SyncFieldStoryState(SceneHost& host, FieldStory& story, const FieldScene& field, const FieldMap& area);

namespace {

constexpr u8 kWaterCellCodeMask = 0xF0u;
constexpr u8 kWaterCellCodeValue = 0x40u;
constexpr u32 kMinOpenPocketCells = 4u;
constexpr usize kMaxPocketBfsCells = 12u;
constexpr f32 kFillerDominanceRatio = 0.65f;
constexpr usize kMinNonFillerWalkableCells = 16u;
constexpr f32 kActorClearanceSq = 0.4225f;
constexpr f32 kDaunaPitMinX = 96.0f;
constexpr f32 kDaunaPitMaxX = 102.5f;
constexpr f32 kDaunaPitMinZ = 10.0f;
constexpr f32 kDaunaPitMaxZ = 16.5f;
constexpr Vec2 kDaunaRetailSpawn{99.5f, 17.5f};
constexpr u8 kDaunaRetailFacing = 3u;
constexpr u16 kCampAreaDefault = 90u;
constexpr u16 kCampAreaAdult = 187u;
constexpr u16 kCampAreaKombinat = 153u;
constexpr u16 kCampAreaDesert = 191u;
constexpr u16 kCampAreaDragnier = 154u;
constexpr u16 kWorldAreaOuterSea = 121u;
constexpr u16 kWorldAreaKombinat = 151u;
constexpr u16 kWorldAreaDesertA = 152u;
constexpr u16 kWorldAreaDesertB = 189u;
constexpr u16 kDragnierAreaMin = 154u;
constexpr u16 kDragnierAreaMax = 174u;
constexpr u16 kFishingAreaEarly = 30u;
constexpr u16 kFishingAreaMid = 89u;
constexpr u16 kFishingAreaLate = 129u;
constexpr u32 kFishingMidSpotMin = 6u;
constexpr u32 kFishingLateSpotMin = 12u;
constexpr u16 kFairyVillageAreaBase = 175u;
constexpr u16 kFairyVillageAreaMax = 180u;

[[nodiscard]] bool IsRawWalkableCell(const FieldMap& area, u32 x, u32 z, u16 filler_grid = 0u) noexcept {
    if (x >= area.width || z >= area.height) return false;
    const usize idx = usize{z} * area.width + x;
    if (idx < area.grid.size()) {
        const u16 g = area.grid[idx];
        if (g == 0u || (filler_grid != 0u && g == filler_grid)) return false;
    }
    if (idx < area.cell_flags.size()) {
        const CellFlags f = area.cell_flags[idx];
        if (HasFlag(f, CellFlags::Blocked) || HasFlag(f, CellFlags::Hazard)) return false;
    }
    if (idx < area.cell_codes.size()) {
        const u8 code = area.cell_codes[idx];
        if (CellCodeIsBlocked(code) || (code & kWaterCellCodeMask) == kWaterCellCodeValue) return false;
    }
    return true;
}

[[nodiscard]] u16 DetectDominantFillerGrid(const FieldMap& area) {
    if (area.grid.empty()) return 0u;
    ankerl::unordered_dense::map<u16, u32> counts{};
    u32 non_zero = 0u;
    u16 top_grid = 0u;
    u32 top_count = 0u;
    for (const u16 g : area.grid) {
        if (g == 0u) continue;
        ++non_zero;
        const u32 c = ++counts[g];
        if (c > top_count) {
            top_count = c;
            top_grid = g;
        }
    }
    if (non_zero == 0u || static_cast<f32>(top_count) <= static_cast<f32>(non_zero) * kFillerDominanceRatio) {
        return 0u;
    }
    usize remaining_walkable = 0u;
    for (u32 z = 0u; z < area.height; ++z) {
        for (u32 x = 0u; x < area.width; ++x) {
            if (IsRawWalkableCell(area, x, z, top_grid)) {
                ++remaining_walkable;
                if (remaining_walkable >= kMinNonFillerWalkableCells) return top_grid;
            }
        }
    }
    return 0u;
}

[[nodiscard]] bool IsCellInOpenComponent(const FieldMap& area, u32 start_x, u32 start_z, u16 filler_grid) {
    if (!IsRawWalkableCell(area, start_x, start_z, filler_grid)) return false;
    std::array<UVec2, kMaxPocketBfsCells> queue{};
    usize head = 0u;
    usize tail = 0u;
    queue[tail++] = {start_x, start_z};
    constexpr std::array<std::pair<i32, i32>, 4u> kDirs{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
    while (head < tail && tail < kMaxPocketBfsCells) {
        const UVec2 cur = queue[head++];
        for (const auto& [dx, dz] : kDirs) {
            const i32 nx = static_cast<i32>(cur.x) + dx;
            const i32 nz = static_cast<i32>(cur.y) + dz;
            if (nx < 0 || nz < 0) continue;
            const auto ux = static_cast<u32>(nx);
            const auto uz = static_cast<u32>(nz);
            if (!IsRawWalkableCell(area, ux, uz, filler_grid)) continue;
            bool seen = false;
            for (usize i = 0u; i < tail; ++i) {
                if (queue[i].x == ux && queue[i].y == uz) {
                    seen = true;
                    break;
                }
            }
            if (!seen && tail < kMaxPocketBfsCells) queue[tail++] = {ux, uz};
        }
    }
    return tail >= kMinOpenPocketCells;
}

[[nodiscard]] bool OverlapsActiveBlocker(const FieldMap& area, const FieldStory& story, Vec2 pos) noexcept {
    for (const auto& p : area.placements) {
        if (!p.Active(story, area)) continue;
        const bool is_blocker =
            p.blocks_walk || (p.kind == PlacementKind::Actor && (p.image.width > 0u || p.model_index.has_value()));
        if (!is_blocker) continue;
        const f32 dx = p.position.x - pos.x;
        const f32 dz = p.position.y - pos.y;
        if (dx * dx + dz * dz < kActorClearanceSq) return true;
    }
    return false;
}

[[nodiscard]] bool OverlapsActiveWarp(const FieldMap& area, const FieldStory& story, Vec2 pos) noexcept {
    for (const auto& p : area.placements) {
        if (p.kind != PlacementKind::Warp || p.blocks_walk || !p.Active(story, area)) continue;
        if (field::FieldController::IsPointInWarpTrigger(pos, p)) return true;
    }
    return false;
}

[[nodiscard]] u32 CountWalkableNeighbors(const FieldMap& area, u32 x, u32 z, u16 filler_grid) noexcept {
    u32 count = 0u;
    if (x > 0u && IsRawWalkableCell(area, x - 1u, z, filler_grid)) ++count;
    if (x + 1u < area.width && IsRawWalkableCell(area, x + 1u, z, filler_grid)) ++count;
    if (z > 0u && IsRawWalkableCell(area, x, z - 1u, filler_grid)) ++count;
    if (z + 1u < area.height && IsRawWalkableCell(area, x, z + 1u, filler_grid)) ++count;
    return count;
}

[[nodiscard]] bool IsDaunaCrystalPit(u16 area_id, Vec3 pos) noexcept {
    return area_id == kDaunaMineAreaId && pos.x >= kDaunaPitMinX && pos.x <= kDaunaPitMaxX && pos.z >= kDaunaPitMinZ &&
           pos.z <= kDaunaPitMaxZ;
}

struct SafeSpawnResult {
    Vec3 position{0.0f};
    u8 facing = 0u;
    bool adjusted = false;
};

[[nodiscard]] SafeSpawnResult ResolveSafeFieldSpawn(const FieldMap& area, u16 area_id, const FieldStory& story,
                                                    Vec3 current_pos, u8 current_facing, bool has_explicit_spawn) {
    if (IsDevRoomArea(area_id) || area.width == 0u || area.height == 0u) {
        return {current_pos, current_facing, false};
    }

    const bool in_dauna_pit = IsDaunaCrystalPit(area_id, current_pos);
    if (has_explicit_spawn && !in_dauna_pit && area.grid.empty()) {
        return {current_pos, current_facing, false};
    }
    const u16 filler_grid = DetectDominantFillerGrid(area);
    const u16 active_filler = (!has_explicit_spawn || in_dauna_pit) ? filler_grid : 0u;

    const i32 cur_ix = ::core::math::FloorI32(current_pos.x);
    const i32 cur_iz = ::core::math::FloorI32(current_pos.z);
    const bool cur_in_bounds =
        cur_ix >= 0 && cur_iz >= 0 && std::cmp_less(cur_ix, area.width) && std::cmp_less(cur_iz, area.height);
    if (!in_dauna_pit && cur_in_bounds &&
        IsCellInOpenComponent(area, static_cast<u32>(cur_ix), static_cast<u32>(cur_iz), active_filler) &&
        !OverlapsActiveBlocker(area, story, {current_pos.x, current_pos.z}) &&
        (has_explicit_spawn || !OverlapsActiveWarp(area, story, {current_pos.x, current_pos.z}))) {
        return {current_pos, current_facing, false};
    }

    std::vector<Vec2> seeds{};
    u8 preferred_facing = current_facing;
    if (in_dauna_pit) {
        seeds.push_back(kDaunaRetailSpawn);
        preferred_facing = kDaunaRetailFacing;
    }
    if (has_explicit_spawn && !in_dauna_pit) {
        seeds.push_back({current_pos.x, current_pos.z});
    }
    for (const auto& p : area.placements) {
        if (p.kind == PlacementKind::Entrance && p.Active(story, area)) seeds.push_back(p.position);
    }
    for (const auto& p : area.placements) {
        if ((p.kind == PlacementKind::Actor || p.kind == PlacementKind::Chest) && p.Active(story, area)) {
            seeds.push_back(p.position);
        }
    }
    for (const auto& p : area.placements) {
        if (p.kind == PlacementKind::Warp && p.Active(story, area)) seeds.push_back(p.position);
    }

    f64 sum_x = 0.0;
    f64 sum_z = 0.0;
    usize open_count = 0u;
    std::vector<UVec2> open_cells{};
    std::vector<UVec2> raw_cells{};
    for (u32 z = 0u; z < area.height; ++z) {
        for (u32 x = 0u; x < area.width; ++x) {
            if (!IsRawWalkableCell(area, x, z, active_filler)) continue;
            raw_cells.push_back({x, z});
            if (IsCellInOpenComponent(area, x, z, active_filler)) {
                open_cells.push_back({x, z});
                sum_x += static_cast<f64>(x) + 0.5;
                sum_z += static_cast<f64>(z) + 0.5;
                ++open_count;
            }
        }
    }
    if (open_cells.empty() && active_filler != 0u) {
        for (u32 z = 0u; z < area.height; ++z) {
            for (u32 x = 0u; x < area.width; ++x) {
                if (!IsRawWalkableCell(area, x, z, 0u)) continue;
                raw_cells.push_back({x, z});
                if (IsCellInOpenComponent(area, x, z, 0u)) {
                    open_cells.push_back({x, z});
                    sum_x += static_cast<f64>(x) + 0.5;
                    sum_z += static_cast<f64>(z) + 0.5;
                    ++open_count;
                }
            }
        }
    }

    const auto& candidates = !open_cells.empty() ? open_cells : raw_cells;
    if (candidates.empty()) {
        return {current_pos, current_facing, false};
    }

    if (seeds.empty()) {
        if (open_count > 0u) {
            seeds.push_back({static_cast<f32>(sum_x / static_cast<f64>(open_count)),
                             static_cast<f32>(sum_z / static_cast<f64>(open_count))});
        } else {
            seeds.push_back({current_pos.x, current_pos.z});
        }
    }

    const u16 search_filler = (!open_cells.empty() && active_filler != 0u) ? active_filler : 0u;
    const auto pick_nearest = [&](Vec2 target, bool require_no_blocker, bool require_no_warp,
                                  u32 min_neighbors) -> Opt<Vec2> {
        f32 best_d2 = std::numeric_limits<f32>::max();
        Opt<Vec2> best{};
        for (const UVec2 c : candidates) {
            if (min_neighbors > 0u && CountWalkableNeighbors(area, c.x, c.y, search_filler) < min_neighbors) continue;
            const Vec2 center{static_cast<f32>(c.x) + 0.5f, static_cast<f32>(c.y) + 0.5f};
            if (require_no_blocker && OverlapsActiveBlocker(area, story, center)) continue;
            if (require_no_warp && OverlapsActiveWarp(area, story, center)) continue;
            const f32 dx = center.x - target.x;
            const f32 dz = center.y - target.y;
            const f32 d2 = dx * dx + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = center;
            }
        }
        return best;
    };

    Opt<Vec2> chosen{};
    const u32 preferred_neighbors = has_explicit_spawn ? 0u : 2u;
    for (const Vec2 seed : seeds) {
        chosen = pick_nearest(seed, true, true, preferred_neighbors);
        if (chosen.has_value()) break;
    }
    if (!chosen.has_value()) {
        for (const Vec2 seed : seeds) {
            chosen = pick_nearest(seed, true, true, 0u);
            if (chosen.has_value()) break;
        }
    }
    if (!chosen.has_value()) chosen = pick_nearest(seeds.front(), true, false, 0u);
    if (!chosen.has_value()) chosen = pick_nearest(seeds.front(), false, false, 0u);
    if (!chosen.has_value()) return {current_pos, current_facing, false};

    const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, *chosen);
    return {Vec3{chosen->x, y, chosen->y}, preferred_facing, true};
}

} // namespace

[[nodiscard]] u16 ResolveCampAreaId(u16 return_area_id) noexcept {
    if (return_area_id == kWorldAreaOuterSea) return kCampAreaAdult;
    if (return_area_id == kWorldAreaKombinat) return kCampAreaKombinat;
    if (return_area_id == kWorldAreaDesertA || return_area_id == kWorldAreaDesertB) return kCampAreaDesert;
    if (return_area_id >= kDragnierAreaMin && return_area_id <= kDragnierAreaMax) return kCampAreaDragnier;
    return kCampAreaDefault;
}

[[nodiscard]] u16 ResolveFishingAreaId(u32 spot_index) noexcept {
    if (spot_index >= kFishingLateSpotMin) return kFishingAreaLate;
    if (spot_index >= kFishingMidSpotMin) return kFishingAreaMid;
    return kFishingAreaEarly;
}

[[nodiscard]] u16 ResolveFairyVillageAreaId(field::CommuZone zone) noexcept {
    const auto offset = static_cast<u16>(zone);
    const u16 candidate = static_cast<u16>(kFairyVillageAreaBase + offset);
    return candidate <= kFairyVillageAreaMax ? candidate : kFairyVillageAreaBase;
}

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
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    SyncFieldStoryState(*this, m_story, field, area);
    const auto safe_spawn = ResolveSafeFieldSpawn(area, field.area_id, m_story, field.controller.Leader().position,
                                                  field.controller.Leader().facing, explicit_spawn.has_value());
    if (safe_spawn.adjusted) {
        field.controller.LoadArea(area, safe_spawn.position, safe_spawn.facing);
        PlayAreaMusic(area, {safe_spawn.position.x, safe_spawn.position.z});
        ApplyZoneEncounterRate(field, area, {safe_spawn.position.x, safe_spawn.position.z});
    }
    SyncFieldPartyForms(field);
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
    const u16 camp_area_id = ResolveCampAreaId(return_area_id);
    const FieldMap* resolved_camp_map = camp_map;
    if (resolved_camp_map == nullptr && m_content != nullptr) {
        resolved_camp_map = m_area_cache.GetOrLoad(*m_content, camp_area_id);
        if (resolved_camp_map == nullptr && camp_area_id != kCampAreaDefault) {
            resolved_camp_map = m_area_cache.GetOrLoad(*m_content, kCampAreaDefault);
        }
        if (resolved_camp_map == nullptr) {
            resolved_camp_map = m_area_cache.GetOrLoad(*m_content, return_area_id);
        }
    }
    if (resolved_camp_map == nullptr) resolved_camp_map = m_current_area;

    std::vector<menu::MasterDollEntry> default_dolls{};
    Span<const menu::MasterDollEntry> dolls = unlocked_masters;
    if (dolls.empty()) {
        const CharacterId leader = !m_roster.active_members.empty() ? m_roster.active_members.front() : m_roster.leader;
        const auto cur_master = party::MasterRoster::CurrentMaster(m_roster, leader);
        const auto all_masters = m_story_audio->masters.All();
        default_dolls.reserve(std::min(all_masters.size(), menu::kMaxMasterDolls));
        for (const auto& rec : all_masters) {
            if (default_dolls.size() >= menu::kMaxMasterDolls) break;
            const auto id_u32 = static_cast<u32>(rec.id);
            const bool apprenticed = cur_master.has_value() && *cur_master == rec.id;
            default_dolls.push_back(menu::MasterDollEntry{
                .master_id = id_u32,
                .name = rec.name.empty() ? Str{rec.slug} : rec.name,
                .texture_id = menu::kDefaultMasterDollTexBaseId + id_u32,
                .apprenticed = apprenticed,
            });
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
    if (m_content != nullptr) {
        const u16 fishing_area = ResolveFishingAreaId(spot_index);
        if (m_area_cache.GetOrLoad(*m_content, fishing_area) == nullptr && fishing_area != kFishingAreaEarly) {
            (void)m_area_cache.GetOrLoad(*m_content, kFishingAreaEarly);
        }
    }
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
    if (m_content != nullptr) {
        const u16 village_area = ResolveFairyVillageAreaId(zone);
        if (m_area_cache.GetOrLoad(*m_content, village_area) == nullptr && village_area != kFairyVillageAreaBase) {
            (void)m_area_cache.GetOrLoad(*m_content, kFairyVillageAreaBase);
        }
    }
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
