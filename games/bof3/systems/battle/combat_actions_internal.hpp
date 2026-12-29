#pragma once

#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/core/catalog_view.hpp>

#include <algorithm>
#include <format>

namespace bof3::battle::internal {

inline constexpr i64 kPercentFull = 100;
inline constexpr u32 kCureStatusMask =
    static_cast<u32>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusSilenced | kBattleStatusConfused |
                     kBattleStatusSleeping | kBattleStatusPoisoned);

[[nodiscard]] inline core::CatalogView ResolveCombatCatalog(const GameContent* content,
                                                            const CombatOptions& opts) noexcept {
    if (opts.catalog != nullptr) return *opts.catalog;
    if (content != nullptr) return core::CatalogView{*content};
    return {};
}

[[nodiscard]] inline ::core::StrID MakeDropStackId(u32 category, u32 item_id) {
    return ::core::StrID(std::format("item.{}.{}", category, item_id));
}

inline void ApplyHealOrReviveEffect(BattleRoster& roster, BattlerId actor, BattlerId target, i64 magnitude,
                                    bool is_revive, const CombatOptions& opts, sim::EventBus* bus, ActionOutcome& out) {
    const bool reverse = CombatResolver::TargetIsUndead(roster, target) && opts.heal_on_undead;
    if (is_revive && !reverse) {
        if (BattleActor* target_actor = roster.Find(target); target_actor != nullptr && !target_actor->vitals.Alive()) {
            const i64 max_hp = target_actor->stats.max_hp > 0 ? target_actor->stats.max_hp : magnitude;
            target_actor->vitals.hp = std::min(max_hp, magnitude);
        }
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, actor, target, reverse ? magnitude : -magnitude, false, false, bus,
                                         fainted);
    out.hit = true;
    out.healed = out.healed || !reverse;
    out.undead_reversed = out.undead_reversed || reverse;
    out.fainted = out.fainted || fainted;
    out.total_amount += magnitude;
    ++out.hits_landed;
}

} // namespace bof3::battle::internal
