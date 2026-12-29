#pragma once

// Internal helpers shared across battle_controller.cpp, battle_round.cpp, battle_presentation.cpp,
// battle_menu.cpp, and battle_submenu_actions.cpp.

#include <bof3/systems/battle/selection.hpp>

#include "host_internal.hpp"

#include <algorithm>

namespace bof3::scene::battle_detail {

inline constexpr u32 kTurnAnimDurationTicks = 12u;
inline constexpr u32 kHurtFlashDurationTicks = 8u;
inline constexpr u32 kDragonTransformCommandId = 0xFFFF0001u;
inline constexpr u32 kDragonRevertCommandId = 0xFFFF0002u;
inline constexpr u32 kDragonConfirmGenesId = 0xFFFF0003u;
inline constexpr u32 kBattleReserveSwapBaseId = 0xFFFE0000u;

[[nodiscard]] inline bool IsAlive(const battle::BattleRoster& roster, BattlerId id) noexcept {
    const auto* a = roster.Find(id);
    return a != nullptr && a->vitals.Alive() && !a->combatant.escaped && !a->flags.fused_into_dragon;
}

[[nodiscard]] inline bool AllDead(const battle::BattleRoster& roster, Span<const BattlerId> ids) noexcept {
    return std::ranges::none_of(ids, [&](BattlerId id) noexcept { return IsAlive(roster, id); });
}

[[nodiscard]] inline BattlerId FirstLiving(const battle::BattleRoster& roster, Span<const BattlerId> ids) noexcept {
    for (const BattlerId id : ids) {
        if (IsAlive(roster, id)) return id;
    }
    return ids.empty() ? kInvalidBattlerId : ids.front();
}

[[nodiscard]] inline bool CanCommand(const battle::BattleRoster& roster, BattlerId id) noexcept {
    const auto* actor = roster.Find(id);
    return IsAlive(roster, id) && !(actor->ailments.mask & BattleSelection::kPartyCommandBlocked) &&
           !actor->active_dragon.berserk && !actor->flags.weretiger_active && !actor->dragon_form.weretiger;
}

[[nodiscard]] inline usize NextLivingPartyIndex(const battle::BattleRoster& roster, Span<const BattlerId> party,
                                                usize start_idx) noexcept {
    for (usize i = start_idx; i < party.size(); ++i) {
        if (CanCommand(roster, party[i])) return i;
    }
    return party.size();
}

[[nodiscard]] inline u32 EffectiveTurnDuration(const BattleScene& battle) noexcept {
    return (battle.action_ticks > 0u && battle.action_ticks < kTurnAnimDurationTicks) ? battle.action_ticks
                                                                                      : kTurnAnimDurationTicks;
}

[[nodiscard]] StrView AbilityDisplayName(const GameContent* content, u32 ability_id) noexcept;
[[nodiscard]] StrView ItemDisplayName(const GameContent* content, u32 item_id) noexcept;

// Presentation (battle_presentation.cpp)
struct TurnActionEffectDesc {
    BattlerId actor = kInvalidBattlerId;
    BattlerId target = kInvalidBattlerId;
    ActionKind kind = ActionKind::Attack;
    u32 action_id = 0u;
};

void TickPopups(std::vector<BattlePopupAnim>& popups) noexcept;
void EmitDamageEventPopups(const sdk::HostServiceTable* services, Span<const DamageDealt> events,
                           Span<const BattlerId> party, Span<const BattlerId> enemies, BattleScene& battle);
void SyncRoundPrevHp(const battle::BattleRoster& roster, Span<const BattlerId> actors,
                     std::vector<i64>& prev_hp) noexcept;
void EmitHpDeltaPopups(const battle::BattleRoster& roster, Span<const BattlerId> actors, std::vector<i64>& prev_hp,
                       bool is_party, BattleScene& battle);
void StepBossProgram(SceneHost& host, BattleScene& battle);
void GrantBossSkills(SceneHost& host, BattleScene& battle);
void DispatchBossEvent(SceneHost& host, BattleScene& battle, story::boss::BossEvent event,
                       CommandChoice* choice = nullptr);
void TriggerTurnActionEffects(SceneHost& host, BattleScene& battle, const TurnActionEffectDesc& desc);
void UpdateTurnActionBanner(SceneHost& host, BattleScene& battle, const battle::ScheduledTurn& next, u32 action_id);
void StepActiveBattleVfx(const SceneHost& host, BattleScene& battle);
void AdvanceEnemyDeathTimers(BattleScene& battle) noexcept;

// Round execution (battle_round.cpp)
void PerformExamineAction(SceneHost& host, BattleScene& battle, BattlerId target);
void StepExecuteBattlePhase(SceneHost& host, BattleScene& battle, const sdk::HostServiceTable* services);

// Submenu helpers (battle_menu.cpp)
void QueueCommand(SceneHost& host, BattleScene& battle, CommandChoice choice);
void ClearBattleSubmenu(BattleScene& battle);
void PopulateDragonGeneSubmenu(const SceneHost& host, BattleScene& battle);

} // namespace bof3::scene::battle_detail
