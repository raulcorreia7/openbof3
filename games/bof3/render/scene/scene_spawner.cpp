#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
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
constexpr i32 kInvulnerableEventActorHp = 65535;

void WriteMemberName(CharacterIdentity& id, StrView name) noexcept {
    id.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(id.name.data(), name.data(), n);
}

void SpawnBattleEnemyActors(BattleScene& battle, const bof3::core::CatalogView& catalog,
                            const extras::ScalingRuntimeState& scaling, i32 party_avg_level, bool encounter_is_boss) {
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const i32 prev_hp = battle.enemy_defs[i].hp;
        if (catalog.HasCatalog()) {
            battle.enemy_defs[i] = catalog.OverlayEnemy(battle.enemy_defs[i]);
            if (prev_hp > 0 && prev_hp < kInvulnerableEventActorHp &&
                battle.enemy_defs[i].hp >= kInvulnerableEventActorHp) {
                battle.enemy_defs[i].hp = prev_hp;
            }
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
    const auto* bprog = bosses.Find(encounter_id);
    if (bprog == nullptr || bprog->on_init == nullptr) return;
    battle.boss_ctx.boss_id = encounter_id;
    battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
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
    if (init_both || field.prev_party_pos.size() != count) field.prev_party_pos.resize(count);
    if (field.party_move_mode.size() > count) field.party_move_mode.resize(count);
    for (usize i = 0u; i < count; ++i) {
        const Vec3 p = party[i].position;
        field.curr_party_pos[i] = p;
        if (init_both) field.prev_party_pos[i] = p;
    }
}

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
            } else {
                form = adult_era ? CharacterForm::RyuAdult : CharacterForm::RyuChild;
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
    if (forms.empty()) forms.push_back(whelp_solo ? CharacterForm::Whelp : CharacterForm::RyuChild);
    field.controller.SetParty(Span<const CharacterForm>{forms.data(), forms.size()});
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
    const auto enemy_cap = bof3::core::EvaluateLuauRule(&m_runtime.Rules(), ::core::StrID{"bof3.battle_enemy_limit"},
                                                        static_cast<f64>(battle.enemy_defs.size()));
    if (!enemy_cap.cancelled && enemy_cap.value >= 1.0) {
        const auto limit = static_cast<usize>(enemy_cap.value);
        if (limit < battle.enemy_defs.size()) battle.enemy_defs.resize(limit);
    }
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
    const std::array<std::pair<StrView, f64>, 1u> world_tier_param{
        {{"world_tier", static_cast<f64>(m_scaling_state.dragon_tier)}}};
    for (const BattlerId eid : battle.enemies) {
        auto* actor = battle.roster.Find(eid);
        if (actor == nullptr) continue;
        const auto scale_stat = [&](i64& value, StrView tag) {
            const auto res = bof3::core::EvaluateLuauRule(&m_runtime.Rules(), ::core::StrID{"battle.enemy_stat"},
                                                          static_cast<f64>(value), tag, world_tier_param);
            if (!res.cancelled) value = std::max<i64>(1, static_cast<i64>(std::llround(res.value)));
        };
        scale_stat(actor->stats.max_hp, "hp");
        actor->vitals.hp = actor->stats.max_hp;
        scale_stat(actor->stats.power, "power");
        scale_stat(actor->stats.defense, "defense");
        scale_stat(actor->stats.agility, "agility");
        scale_stat(actor->stats.intelligence, "intelligence");
        actor->base.max_hp = actor->stats.max_hp;
        actor->base.power = actor->stats.power;
        actor->base.defense = actor->stats.defense;
        actor->base.agility = actor->stats.agility;
        actor->base.intelligence = actor->stats.intelligence;
    }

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

} // namespace bof3::scene
