#pragma once

// Battle scene state structs owned by SceneHost / BattleSceneNode.

#include <bof3/story/encounters/battle_flow.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <engine/sim/scaling/director.hpp>

#include "scene_types.hpp"

#include <array>
#include <utility>
#include <vector>

namespace bof3::scene {

struct BattlePopupAnim {
    battle::BattleDamagePopup popup{};
    BattlerId target = kInvalidBattlerId;
    u32 age_ticks = 0u;
    u32 remaining_ticks = 0u;
};

struct BattleScene {
    u16 encounter_id = 0u;
    bool scripted = false;
    u8 escape_attempts = 0u;
    BattlePhase phase = BattlePhase::Command;
    u32 anim_tick = 0u;
    u32 action_ticks = 0u;
    u32 execute_elapsed_ticks = 0u;
    bool execute_effects_triggered = false;
    bool round_initialized = false;
    bool auto_battle = false;
    bool targeting_allies = false;
    usize active_actor_index = 0u;
    BattlerId exec_actor = kInvalidBattlerId;
    BattlerId exec_target = kInvalidBattlerId;
    ActionKind exec_kind = ActionKind::Attack;
    u32 exec_turn_ticks = 0u;
    BattlerId hurt_flash_entity = kInvalidBattlerId;
    u32 hurt_flash_ticks = 0u;
    battle::FormationId formation = battle::FormationId::Normal;
    battle::BattleRoster roster{};
    battle::TurnScheduler scheduler{};
    battle::CommandRing ring{};
    battle::CombatResolver resolver{};
    story::boss::GaryMoguEncounterState gary_mogu{};
    story::boss::BossState boss_ctx{};
    BossEndingDecision ending_decision{};
    story::spells::ChildhoodSpellState active_magic{};
    story::spells::SpellState bmagic_ctx{};
    const story::spells::SpellProgram* active_bmagic_prog = nullptr;
    mutable story::PsxPrimEmitter vfx_emitter{};
    story::battle::VictoryState end_state{};
    std::vector<BattlerId> allies{};
    std::vector<BattlerId> enemies{};
    std::vector<BattlerId> living_enemy_pool{};
    std::vector<Enemy> enemy_defs{};
    std::vector<u8> enemy_death_ticks{};
    std::vector<std::pair<BattlerId, CommandChoice>> committed{};
    std::vector<BattlePopupAnim> popups{};
    std::vector<BattleLevelUpEntry> level_ups{};
    std::vector<i64> round_prev_enemy_hp{};
    std::vector<i64> round_prev_party_hp{};
    std::vector<sim::scaling::DragonApTurnState> dragon_ap_turns{};
    std::array<party::GeneId, party::kDragonMaxGenes> selected_genes{
        party::GeneId::Empty,
        party::GeneId::Empty,
        party::GeneId::Empty,
    };
    usize selected_gene_count = 0u;
    bool submenu_open = false;
    bool submenu_is_item = false;
    BattleSubmenuKind submenu_kind = BattleSubmenuKind::None;
    StrView submenu_title{};
    std::vector<Str> submenu_labels{};
    std::vector<StrView> submenu_entries{};
    std::vector<u32> submenu_ids{};
    std::vector<u32> submenu_ap_costs{};
    std::vector<u32> submenu_quantities{};
    std::vector<::core::StrID> submenu_stack_ids{};
    usize submenu_cursor = 0u;
    Str examine_report{};
    u32 examine_ticks = 0u;
    Str banner{};
};

} // namespace bof3::scene
