#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cstring>

namespace bof3::scene {
namespace {

constexpr i64 kDefaultRyuHp = 40;
constexpr i64 kDefaultRyuAp = 10;
constexpr i64 kDefaultRyuPower = 12;
constexpr i64 kDefaultRyuDefense = 8;
constexpr i64 kDefaultRyuAgility = 10;
constexpr i64 kDefaultRyuIntel = 8;
constexpr u32 kInitialZenny = 100u;
constexpr f64 kDefaultAccuracyPct = 100.0;
constexpr f64 kDefaultEnemyAccuracyPct = 95.0;
constexpr f64 kDefaultCritPct = 6.0;
constexpr usize kHolyResistSlot = 5u;
constexpr u32 kEnemyCounterActionFlag = 1u << 4u;
constexpr u8 kDefaultEnemyReprisalPct = 15u;
constexpr u8 kDefaultPartyReprisalPct = 10u;

void WriteMemberName(CharacterIdentity& id, StrView name) noexcept {
    id.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(id.name.data(), name.data(), n);
}

void PopulateNpcStates(FieldScene& field, const FieldMap& area) {
    field.npc_states.clear();
    field.patrol_npc_indices.clear();
    field.script_npc_indices.clear();
    field.placement_to_npc_state.assign(area.placements.size(), NpcRuntimeState::kInvalidPlacementIndex);
    field.npc_states.reserve(area.placements.size());
    ankerl::unordered_dense::map<u32, u32> first_placement_by_id{};
    first_placement_by_id.reserve(area.placements.size());
    ankerl::unordered_dense::map<u32, u32> first_npc_by_id{};
    for (usize i = 0u; i < area.placements.size(); ++i) {
        if (i >= NpcRuntimeState::kInvalidPlacementIndex) break;
        const auto& p = area.placements[i];
        const u32 first_idx = first_placement_by_id.try_emplace(p.id, static_cast<u32>(i)).first->second;
        if (p.waypoints.size() >= 2u || p.paces || p.kind == PlacementKind::Actor || !p.script_program.empty()) {
            const auto npc_idx = static_cast<u32>(field.npc_states.size());
            NpcRuntimeState st{
                .placement_id = p.id,
                .placement_index = first_idx,
                .prev_position = p.position,
                .position = p.position,
                .waypoint_index = p.waypoints.size() >= 2u ? 1u : 0u,
                .pause_timer = 0.0f,
                .facing_left = p.facing_left,
                .reverse = false,
                .script_state = {},
            };
            st.script_state.actor_id = p.id;
            st.script_state.position = Vec3{p.position.x, 0.0f, p.position.y};
            st.script_state.direction = p.direction;
            st.script_state.script_active = !p.script_program.empty();
            field.npc_states.push_back(st);
            const u32 first_npc = first_npc_by_id.try_emplace(p.id, npc_idx).first->second;
            field.placement_to_npc_state[i] = first_npc;
            const auto& resolved = area.placements[first_idx];
            if (resolved.waypoints.size() >= 2u && resolved.speed > 0.0f) field.patrol_npc_indices.push_back(npc_idx);
            if (!resolved.script_program.empty()) field.script_npc_indices.push_back(npc_idx);
        }
    }
    if (first_npc_by_id.size() < field.npc_states.size() || first_placement_by_id.size() < area.placements.size()) {
        for (usize i = 0u; i < area.placements.size(); ++i) {
            if (field.placement_to_npc_state[i] != NpcRuntimeState::kInvalidPlacementIndex) continue;
            if (const auto it = first_npc_by_id.find(area.placements[i].id); it != first_npc_by_id.end()) {
                field.placement_to_npc_state[i] = it->second;
            }
        }
    }
}

void SyncFieldPartyPositions(FieldScene& field, bool init_both) {
    const auto party = field.controller.Party();
    const usize count = party.size();
    field.curr_party_pos.resize(count);
    if (init_both || field.prev_party_pos.size() != count) {
        field.prev_party_pos.resize(count);
    }
    if (field.party_move_mode.size() > count) {
        field.party_move_mode.resize(count);
    }
    for (usize i = 0u; i < count; ++i) {
        const Vec3 p = party[i].position;
        field.curr_party_pos[i] = p;
        if (init_both) field.prev_party_pos[i] = p;
    }
}

void SpawnBattleEnemyActors(BattleScene& battle, const bof3::core::CatalogView& catalog,
                            const extras::ScalingRuntimeState& scaling, i32 party_avg_level, bool encounter_is_boss) {
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        if (catalog.HasCatalog()) {
            battle.enemy_defs[i] = catalog.OverlayEnemy(battle.enemy_defs[i]);
        }
        const Enemy& def = battle.enemy_defs[i];
        battle::BattleActor actor{};
        actor.combatant = Combatant{
            .slot = static_cast<u32>(i),
            .enemy_id = def.id,
            .is_ally = false,
            .is_boss = encounter_is_boss || def.boss,
        };
        WriteMemberName(actor.identity, def.name);
        actor.stats.max_hp = std::max<i64>(1, def.hp);
        actor.stats.max_ap = static_cast<i64>(def.ap);
        actor.stats.power = def.pwr;
        actor.stats.defense = def.def;
        actor.stats.agility = def.agl;
        actor.stats.intelligence = static_cast<i64>(def.intellect);
        actor.stats.level = static_cast<i64>(std::max<u32>(1u, def.level));
        actor.stats.accuracy = kDefaultEnemyAccuracyPct;
        const bool is_boss = encounter_is_boss || def.boss;
        extras::ScaleEnemyAttributes(scaling, def, party_avg_level, is_boss, actor.stats);
        actor.base.max_hp = actor.stats.max_hp;
        actor.base.max_ap = actor.stats.max_ap;
        actor.base.power = actor.stats.power;
        actor.base.defense = actor.stats.defense;
        actor.base.agility = actor.stats.agility;
        actor.base.intelligence = actor.stats.intelligence;
        actor.base.level = actor.stats.level;
        actor.base.accuracy = actor.stats.accuracy;
        actor.vitals = party::Vitals{.hp = actor.stats.max_hp, .ap = actor.stats.max_ap};

        actor.affinity.resistance.fill(kDefaultElementRank);
        const usize res_count = std::min(def.resistances.size(), ElementalAffinity::kElementCount);
        for (usize r = 0u; r < res_count; ++r) actor.affinity.resistance[r] = def.resistances[r];

        actor.flags.undead = (actor.affinity.resistance[kHolyResistSlot] == 0u);
        if ((def.action_flags & kEnemyCounterActionFlag) != 0u) {
            actor.flags.can_counter = true;
            actor.flags.reprisal_pct = kDefaultEnemyReprisalPct;
        }
        actor.dirty_stats = false;
        battle.enemies.push_back(battle.roster.CreateActor(std::move(actor)));
    }
}

void InitBattleBossOverlay(const story::ProgramRegistry<story::boss::BossEncounter>& bosses, u16 encounter_id,
                           BattleScene& battle) {
    if (encounter_id == 1u) {
        story::boss::GaryMoguBoss::Reset(battle.gary_mogu);
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEvent::BattleReset, 0u, 0u, false,
                                                 0u);
    }
    battle.boss_ctx = {};
    battle.boss_ctx.boss_id = encounter_id;
    battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
    const auto* bprog = bosses.Find(encounter_id);
    if (bprog == nullptr || bprog->on_init == nullptr) return;
    bprog->on_init(*bprog, battle.boss_ctx);
    if (battle.enemies.empty()) return;
    const usize count = std::min<usize>(std::max<usize>(1u, battle.boss_ctx.part_count), story::boss::kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        const BattlerId eid = battle.enemies[std::min(i, battle.enemies.size() - 1u)];
        if (const auto* actor = battle.roster.Find(eid)) {
            battle.boss_ctx.parts[i].max_hp = static_cast<i32>(std::max<i64>(1, actor->stats.max_hp));
            battle.boss_ctx.parts[i].hp = static_cast<i32>(std::max<i64>(0, actor->vitals.hp));
            battle.boss_ctx.parts[i].alive = actor->vitals.Alive();
        }
    }
}

} // namespace

void SceneHost::RegisterAllOverlays() {
    story::RegisterAct1ScenarioPrograms(m_story_audio->scenarios);
    story::RegisterChildhoodScenarios(m_story_audio->scenarios);
    story::RegisterAdultScenarios(m_story_audio->scenarios);

    story::RegisterAct1AreaPrograms(m_story_audio->areas);
    story::RegisterChildhoodAreas(m_story_audio->areas);
    story::RegisterAdultAreas(m_story_audio->areas);

    story::spells::RegisterAllSpells(m_story_audio->bmagic);
    story::boss::RegisterAllBosses(m_story_audio->bosses);
    story::RegisterFieldPartyPresets(m_story_audio->plchars);
}

void SceneHost::EnsureDefaultParty() {
    if (m_roster.ActiveCount() > 0u) return;
    party::Character ryu{};
    ryu.identity.character_id = 0u;
    ryu.identity.joined = true;
    WriteMemberName(ryu.identity, m_hero_name);
    ryu.combatant.is_ally = true;
    ryu.combatant.slot = 0u;

    ryu.base.max_hp = kDefaultRyuHp;
    ryu.base.max_ap = kDefaultRyuAp;
    ryu.base.power = kDefaultRyuPower;
    ryu.base.defense = kDefaultRyuDefense;
    ryu.base.agility = kDefaultRyuAgility;
    ryu.base.intelligence = kDefaultRyuIntel;
    ryu.base.level = 1;
    ryu.base.accuracy = kDefaultAccuracyPct;
    ryu.base.evasion = 0.0;
    ryu.base.crit_rate = kDefaultCritPct;
    if (const auto* row = m_catalog_view.FindGrowthRow("ryu", 1); row != nullptr) {
        if (const i64 v = bof3::core::CatalogView::ReadI64(*row, "hp", 0); v > 0) ryu.base.max_hp = v;
        if (const i64 v = bof3::core::CatalogView::ReadI64(*row, "ap", 0); v > 0) ryu.base.max_ap = v;
        if (const i64 v = bof3::core::CatalogView::ReadI64(*row, "pwr", 0); v > 0) ryu.base.power = v;
        if (const i64 v = bof3::core::CatalogView::ReadI64(*row, "def", 0); v > 0) ryu.base.defense = v;
        if (const i64 v = bof3::core::CatalogView::ReadI64(*row, "agl", 0); v > 0) ryu.base.agility = v;
        if (const i64 v = bof3::core::CatalogView::ReadI64(*row, "int", 0); v > 0) ryu.base.intelligence = v;
    }
    ryu.stats.max_hp = ryu.base.max_hp;
    ryu.stats.max_ap = ryu.base.max_ap;
    ryu.stats.power = ryu.base.power;
    ryu.stats.defense = ryu.base.defense;
    ryu.stats.agility = ryu.base.agility;
    ryu.stats.intelligence = ryu.base.intelligence;
    ryu.stats.level = ryu.base.level;
    ryu.stats.accuracy = kDefaultAccuracyPct;
    ryu.stats.evasion = 0.0;
    ryu.stats.crit_rate = kDefaultCritPct;
    ryu.vitals = party::Vitals{.hp = ryu.base.max_hp, .ap = ryu.base.max_ap};
    ryu.condition.joined = true;
    ryu.dirty_stats = false;

    const CharacterId ryu_id = m_roster.CreateCharacter(std::move(ryu));
    (void)m_roster.AddMember(ryu_id, true);
    m_inventory.currency = kInitialZenny;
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

void SceneHost::PlaySfxCue(u8 cue_id) noexcept {
    constexpr u32 kSfxBasePitch = 0x0C00u;
    constexpr u32 kSfxPitchStep = 0x0120u;
    constexpr i16 kSfxMonoVol = 0x2000;
    constexpr i16 kSfxStereoVol = 0x2400;
    constexpr u16 kSfxDecayAdsr1 = 0x000Fu;
    constexpr u16 kSfxDecayAdsr2 = 0x400Fu;
    constexpr u32 kSfxVoiceChannelCount = 8u;
    ++m_sfx_cue_count;
    m_last_sfx_cue = cue_id;

    if (sdk::SupportsAudio(m_services) && m_services->audio->play_sound != nullptr) {
        const sdk::SoundCue snd{
            .sound_id = static_cast<u64>(cue_id),
            .gain = 0.85f,
            .pitch = 1.0f,
            .pan = 0.0f,
            .position = {0.0f, 0.0f, 0.0f},
            .spatial = false,
        };
        (void)m_services->audio->play_sound(m_services->host, &snd);
        return;
    }

    HydrateDefaultSpuBank();
    audio::VoiceParams vp{};
    vp.start_addr = 0u;
    vp.loop_addr = 0u;
    vp.pitch = static_cast<u16>(kSfxBasePitch + (u32{cue_id} * kSfxPitchStep));
    vp.vol_left = m_mono_sound ? kSfxMonoVol : kSfxStereoVol;
    vp.vol_right = m_mono_sound ? kSfxMonoVol : kSfxStereoVol;
    vp.adsr1 = kSfxDecayAdsr1;
    vp.adsr2 = kSfxDecayAdsr2;
    m_story_audio->spu_synth.KeyOn(static_cast<u32>(cue_id) % kSfxVoiceChannelCount, vp);
}

void SceneHost::SyncAudioMix() noexcept {
    if (!sdk::SupportsAudio(m_services) || m_services->audio->set_volume == nullptr) return;
    (void)m_services->audio->set_volume(m_services->host, 1.0f, 1.0f, 1.0f, m_mono_sound);
}

void SceneHost::PlayTitleMusic() noexcept {
    if (m_content == nullptr || m_content->score_media_ids.empty()) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    const u32 track = m_content->score_media_ids.front();
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, true);
    m_active_music_track = track;
}

void SceneHost::PlayBattleMusic(u16 encounter_id) noexcept {
    if (m_content == nullptr || m_content->battle_media_ids.empty()) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    u32 track = 0u;
    if (encounter_id < m_content->battle_media_ids.size()) {
        track = m_content->battle_media_ids[encounter_id];
        if (track == 0u && encounter_id < m_content->battle_packages.size() &&
            m_content->battle_packages[encounter_id].empty()) {
            return;
        }
    }
    if (track == 0u) {
        for (const u32 cand : m_content->battle_media_ids) {
            if (cand != 0u) {
                track = cand;
                break;
            }
        }
    }
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, true);
    m_active_music_track = track;
}

void SceneHost::PlayVictoryMusic() noexcept {
    if (m_content == nullptr) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    u32 track = 0u;
    for (usize i = 0u; i < m_content->scores.size() && i < m_content->score_media_ids.size(); ++i) {
        if (m_content->scores[i] == "Music  battle / 1" && m_content->score_media_ids[i] != 0u) {
            track = m_content->score_media_ids[i];
            break;
        }
    }
    if (track == 0u && m_content->battle_media_ids.size() >= 2u) {
        track = m_content->battle_media_ids[1];
    }
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, true);
    m_active_music_track = track;
}

void SceneHost::SyncFieldPartyForms(FieldScene& field) const {
    constexpr u32 kAdultScenarioThreshold = 8u;
    constexpr usize kSlotRyu = 0u;
    constexpr usize kSlotNina = 1u;
    constexpr usize kSlotRei = 2u;
    constexpr usize kSlotTeepo = 3u;
    constexpr usize kSlotMomo = 4u;
    constexpr usize kSlotPeco = 5u;
    constexpr usize kSlotGarr = 6u;
    const bool adult_era = (m_active_scenario_id >= kAdultScenarioThreshold);
    const bool whelp_solo = (m_active_scenario_id == story::Id(story::Chapter::DaunaMine) &&
                             m_roster.ActiveCount() <= 1u && field.area_id == kDaunaMineAreaId);
    const bool wyndia_prison_solo = (m_active_scenario_id == story::Id(story::Chapter::Wyndia) &&
                                     !m_flags.Test(story::Id(story::StoryFlag::CastleEscaped)) &&
                                     (field.area_id == story::Id(story::Area::WyndiaCastle) ||
                                      field.area_id == story::Id(story::Area::WyndiaCastleBasement)));
    const bool solo_leader_only =
        whelp_solo || wyndia_prison_solo || m_roster.ActiveCount() <= 1u || m_enhanced.party_limit == 1u;
    ::core::SmallVector<CharacterForm, field::kFieldPartyInlineCap> forms{};
    for (const CharacterId cid : m_roster.active_members) {
        if (solo_leader_only && !forms.empty()) break;
        const usize slot = ResolvePartySpriteSlot(m_roster, cid);
        CharacterForm form = CharacterForm::RyuChild;
        switch (slot) {
        case kSlotRyu:
            if (whelp_solo) {
                form = CharacterForm::Whelp;
            } else if (adult_era) {
                form = CharacterForm::RyuAdult;
            } else {
                form = CharacterForm::RyuChild;
            }
            break;
        case kSlotNina:
            form = adult_era ? CharacterForm::NinaAdult : CharacterForm::NinaChild;
            break;
        case kSlotRei:
            form = CharacterForm::Rei;
            break;
        case kSlotTeepo:
            form = CharacterForm::Teepo;
            break;
        case kSlotMomo:
            form = CharacterForm::Momo;
            break;
        case kSlotPeco:
            form = CharacterForm::Peco;
            break;
        case kSlotGarr:
            form = CharacterForm::Garr;
            break;
        default:
            form = CharacterForm::RyuChild;
            break;
        }
        forms.push_back(form);
    }
    if (forms.empty()) {
        forms.push_back(whelp_solo ? CharacterForm::Whelp : CharacterForm::RyuChild);
    }
    field.controller.SetParty(Span<const CharacterForm>{forms.data(), forms.size()});
}

void SceneHost::EnterTitle(const io::Vfs* vfs) {
    m_runtime.Memory().ResetScene(true);
    (void)ResetSceneStack(MakeTitleSceneNode());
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
    if (area != nullptr) {
        m_current_area = area;
    }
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

void SceneHost::PopulateBattleSceneState(BattleScene& battle, u16 encounter_id, Span<const Enemy> enemies,
                                         bool scripted) {
    EnsureDefaultParty();
    battle = BattleScene{};
    battle.encounter_id = encounter_id;
    battle.scripted = scripted;
    battle.formation = m_battle_formation;
    battle.auto_battle = m_enhanced.auto_battle;
    battle.enemy_defs.assign(enemies.begin(), enemies.end());
    battle.enemy_death_ticks.assign(battle.enemy_defs.size(), 0u);
    constexpr usize kInitialBattleReserve = 16u;
    battle.popups.reserve(kInitialBattleReserve);
    battle.submenu_entries.reserve(kInitialBattleReserve);
    battle.submenu_ids.reserve(kInitialBattleReserve);
    battle.submenu_ap_costs.reserve(kInitialBattleReserve);
    battle.submenu_stack_ids.reserve(kInitialBattleReserve);

    battle.resolver.SetActiveField(m_current_area);
    battle.resolver.SetCatalog(&m_catalog_view);
    const auto synced_allies = battle.roster.SyncFromParty(m_roster);
    battle.allies.assign(synced_allies.begin(), synced_allies.end());
    for (const BattlerId aid : battle.allies) {
        if (auto* actor = battle.roster.Find(aid);
            actor != nullptr && !actor->flags.can_counter && actor->flags.reprisal_pct == 0u) {
            actor->flags.can_counter = true;
            actor->flags.reprisal_pct = kDefaultPartyReprisalPct;
        }
    }
    const i32 party_avg_level = extras::ComputePartyAverageLevel(m_roster);
    const bool encounter_is_boss = m_story_audio->bosses.Find(encounter_id) != nullptr;
    SpawnBattleEnemyActors(battle, m_catalog_view, m_scaling_state, party_avg_level, encounter_is_boss);

    story::battle::BattleInitRequest ini_req{};
    ini_req.scripted = scripted;
    ini_req.formation = battle.formation;
    ini_req.rng_seed = m_game_rand.RawSeed();
    (void)story::battle::BattleSetup::Initialize(battle.roster, battle.allies, ini_req, battle.scheduler, m_battle_rng);
    battle.ring.Reset();
    battle.living_enemy_pool = battle.enemies;
    battle.ring.SetTargetPool(battle.living_enemy_pool);
    InitBattleBossOverlay(m_story_audio->bosses, encounter_id, battle);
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
    m_message_speed = cfg.message_speed;
    m_mono_sound = !cfg.stereo;
    m_cursor_memory = cfg.cursor_memory;
    m_vibration = cfg.vibration;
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
    if (resolved_camp_map == nullptr) {
        resolved_camp_map = m_current_area;
    }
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
    menu_scene.config.message_speed = m_message_speed;
    menu_scene.config.stereo = !m_mono_sound;
    menu_scene.config.cursor_memory = m_cursor_memory;
    menu_scene.config.vibration = m_vibration;
    menu_scene.camp_menu.SetFormation(m_battle_formation);
    menu_scene.camp_menu.Open(tab);
    if (m_cursor_memory) {
        menu_scene.camp_menu.RestoreCursorMemory(m_camp_cursor_memory);
    }
    if (ActiveSceneKind() == SceneKind::Menu) {
        (void)ReplaceScene(MakeMenuSceneNode(std::move(menu_scene)));
    } else {
        (void)PushScene(MakeMenuSceneNode(std::move(menu_scene)));
    }
    m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void SceneHost::EnterInn(const menu::InnOffer& offer) {
    CaptureReturnLocation();
    InnScene inn{};
    inn.controller.Open(offer);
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
    if (resolved != nullptr) {
        fishing.controller.HydrateFromCatalog(*resolved);
    }
    if (!fishing.controller.EnterSpot(spot_index)) {
        return false;
    }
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
    if (resolved != nullptr) {
        village.controller.HydrateFromCatalog(*resolved);
    }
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
    if (active_idx == 0u && !m_roster.active_members.empty()) {
        m_roster.leader = m_roster.active_members.front();
    }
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
