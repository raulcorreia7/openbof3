#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_resolver_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace bof3::battle {
namespace {

constexpr u16 kSleepParalyzeCureMask =
    static_cast<u16>(kBattleStatusBlind | kBattleStatusSilenced | kBattleStatusConfused);
constexpr u16 kEggCureOnApplyMask =
    static_cast<u16>(kBattleStatusParalyzed | kBattleStatusBlind | kBattleStatusSilenced | kBattleStatusConfused |
                     kBattleStatusSleeping);
constexpr u32 kAccessorySleepWard = 6u;
constexpr u32 kAccessoryConfuseWard = 8u;
constexpr u32 kAccessoryBlindWard = 9u;
constexpr u32 kHelmetBlindWard = 0x2Bu;
constexpr u64 kStatusChanceRollMax = 99u;
constexpr u64 kStatusResistRollMax = 9999u;

[[nodiscard]] bool HasAccessory(const BattleActor& actor, u32 acc_id) noexcept {
    return actor.combatant.is_ally && (actor.equipment.Get(party::EquipSlot::Acc1) == acc_id ||
                                       actor.equipment.Get(party::EquipSlot::Acc2) == acc_id);
}

void StageControlStatuses(BattleActor& actor, u16 status_mask, u16 current, u16& pending, u16& cured) noexcept {
    if ((status_mask & kBattleStatusSleeping) != 0u && !HasAccessory(actor, kAccessorySleepWard) &&
        (current & (kBattleStatusEgg | kBattleStatusSleeping)) == 0u) {
        cured |= kSleepParalyzeCureMask;
        pending |= kBattleStatusSleeping;
    }
    if ((status_mask & kBattleStatusConfused) != 0u && !HasAccessory(actor, kAccessoryConfuseWard) &&
        (current & (kBattleStatusEgg | kBattleStatusSleeping | kBattleStatusConfused | kBattleStatusParalyzed)) == 0u) {
        pending |= kBattleStatusConfused;
    }
    if ((status_mask & kBattleStatusParalyzed) != 0u && (current & (kBattleStatusEgg | kBattleStatusParalyzed)) == 0u) {
        cured |= kSleepParalyzeCureMask;
        pending |= kBattleStatusParalyzed;
    }
    if ((status_mask & kBattleStatusEgg) != 0u && (current & kBattleStatusEgg) == 0u) {
        cured |= kEggCureOnApplyMask;
        pending |= kBattleStatusEgg;
        actor.flags.egg_counter = 0u;
    }
}

void StageMinorStatuses(const BattleActor& actor, u16 status_mask, u16 current, u16& pending) noexcept {
    const u16 simple_bits = static_cast<u16>(kBattleStatusPoisoned | kBattleStatusRegenHalf);
    pending |= static_cast<u16>((status_mask & simple_bits) & static_cast<u16>(~current));
    if ((status_mask & kBattleStatusBlind) != 0u && !HasAccessory(actor, kAccessoryBlindWard) &&
        actor.equipment.Get(party::EquipSlot::Helm) != kHelmetBlindWard &&
        (current & (kBattleStatusEgg | kBattleStatusBlind | kBattleStatusParalyzed)) == 0u) {
        pending |= kBattleStatusBlind;
    }
    if ((status_mask & kBattleStatusSilenced) != 0u &&
        (current & (kBattleStatusEgg | kBattleStatusSilenced | kBattleStatusParalyzed)) == 0u) {
        pending |= kBattleStatusSilenced;
    }
}

} // namespace

i64 CombatResolver::ApplyPoisonTick(BattleRoster& roster, BattlerId actor, sim::EventBus* bus) noexcept {
    static constexpr CombatFormulas kDefaultFormulas{};
    return ApplyPoisonTick(roster, actor, kDefaultFormulas, bus);
}

i64 CombatResolver::ApplyPoisonTick(BattleRoster& roster, BattlerId actor, const CombatFormulas& formulas,
                                    sim::EventBus* bus) noexcept {
    BattleActor* target = roster.Find(actor);
    if (target == nullptr || !target->vitals.Alive()) return 0;
    const i64 raw = formulas.poison_damage != nullptr ? formulas.poison_damage(target->vitals.hp)
                                                      : BattlePoisonDamage(target->vitals.hp);
    const i64 dmg = std::max<i64>(1, raw);
    target->vitals.hp = std::max<i64>(0, target->vitals.hp - dmg);
    if (bus != nullptr) {
        bus->Emit<DamageDealt>(DamageDealt{.attacker = kInvalidBattlerId, .defender = actor, .amount = dmg});
        if (!target->vitals.Alive()) {
            bus->Emit<CombatantFainted>(CombatantFainted{.actor = actor, .is_ally = target->combatant.is_ally});
        }
    }
    return dmg;
}

bool CombatResolver::ApplyStatusWithExclusion(BattleRoster& roster, BattlerId target, u16 status_mask) noexcept {
    BattleActor* actor = roster.Find(target);
    if (actor == nullptr || !actor->vitals.Alive()) return false;

    const u16 current = static_cast<u16>(actor->ailments.mask);
    u16 pending = 0u;
    u16 cured = 0u;
    StageMinorStatuses(*actor, status_mask, current, pending);
    StageControlStatuses(*actor, status_mask, current, pending, cured);
    if (pending == 0u) return false;

    actor->ailments.mask = static_cast<u32>((current & static_cast<u16>(~cured)) | pending);
    for (usize bit = 0u; bit < StatusAilments::kSlotCount; ++bit) {
        if ((pending & static_cast<u16>(1u << bit)) != 0u) {
            actor->ailments.turns[bit] = 0u;
        }
    }
    return true;
}

RoundEnd::DragonUpkeepOrderOutcome CombatResolver::StepDragonUpkeep(BattleRoster& roster, BattlerId actor, i64 ap_regen,
                                                                    const CombatOptions& opts,
                                                                    party::PartyRoster* party_roster) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->active_dragon.active) return {};
    const bool fix_order = opts.fixes != nullptr && opts.fixes->fix_dragon_upkeep_order;
    const auto res =
        RoundEnd::StepDragonUpkeepAndRegen(member->vitals.ap, member->stats.max_ap,
                                           static_cast<i64>(member->active_dragon.ap_per_turn), ap_regen, fix_order);
    member->vitals.ap = res.ap_after;
    if (res.dragon_reverted) {
        member->active_dragon.saved_base.ApplyTo(member->base);
        member->active_dragon.active = false;
        member->active_dragon.berserk = false;
        member->active_dragon.controlled = true;
        member->active_dragon.ap_per_turn = 0u;
        member->dragon_form.active = false;
        member->dirty_stats = true;
        (void)roster.RecomputeStats(actor);
        if (party_roster != nullptr && member->source_character.has_value()) {
            if (party::Character* ch = party_roster->Find(*member->source_character)) {
                (void)party::DragonCatalog::Revert(*ch);
            }
        }
    }
    return res;
}

bool CombatResolver::StepRoundEndEggHatch(BattleRoster& roster, BattlerId actor) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->vitals.Alive() || (member->ailments.mask & kBattleStatusEgg) == 0u) {
        return false;
    }
    ++member->flags.egg_counter;
    if (member->flags.egg_counter < RoundEnd::kEggHatchTurns) return false;
    member->flags.egg_counter = 0u;
    member->vitals.hp = member->stats.max_hp;
    member->vitals.ap = member->stats.max_ap;
    member->ailments.mask &= ~static_cast<u32>(RoundEnd::kEggCureMask);
    return true;
}

bool CombatResolver::StepRoundEndBerserkCharge(BattleRoster& roster, BattlerId actor, sim::EventBus* bus) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->vitals.Alive() || !member->flags.berserk_charge) return false;
    ++member->flags.charge_counter;
    if (member->flags.charge_counter < RoundEnd::kChargeKoTurns) return false;
    member->flags.charge_counter = 0u;
    member->flags.berserk_charge = false;
    member->dirty_stats = true;
    (void)roster.RecomputeStats(actor);
    bool fainted = false;
    ApplyDamageAndEvents(roster, kInvalidBattlerId, actor, member->vitals.hp, false, false, bus, fainted);
    return fainted;
}

u32 CombatResolver::TickRoundEndStatusRecovery(BattleRoster& roster, BattlerId actor, sim::DeterministicRng& rng,
                                               const StatusFade& fade_rules) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr || !member->vitals.Alive() || member->ailments.mask == 0u) return 0u;
    constexpr std::array<u16, 2> kAutoStatuses{kBattleStatusSleeping, kBattleStatusConfused};
    const u32 resist = member->affinity.resistance[internal::kStatusResistSlot];
    u32 recovered_mask = 0u;
    for (const u16 bit : kAutoStatuses) {
        if ((member->ailments.mask & bit) == 0u) continue;
        const auto slot = static_cast<usize>(std::countr_zero(static_cast<u32>(bit)));
        if (slot >= StatusAilments::kSlotCount) continue;
        const u8 counter = member->ailments.turns[slot];
        const i32 chance_roll = static_cast<i32>(rng.Range(0u, kStatusChanceRollMax));
        const i32 resist_roll = static_cast<i32>(rng.Range(0u, kStatusResistRollMax));
        const bool recovered = fade_rules.RollRecovery(counter, resist, chance_roll, resist_roll);
        const auto rec =
            RoundEnd::RecoverStatusDefault(static_cast<u16>(member->ailments.mask), counter, bit, recovered);
        member->ailments.mask = rec.status;
        member->ailments.turns[slot] = rec.counter;
        if (rec.recovered) recovered_mask |= bit;
    }
    return recovered_mask;
}

void CombatResolver::ResetFocusAndMeditation(BattleRoster& roster, BattlerId actor, ActionKind kind,
                                             u32 action_id) noexcept {
    BattleActor* member = roster.Find(actor);
    if (member == nullptr) return;
    const bool is_focus = (kind == ActionKind::Ability && action_id == kAbilityFocus);
    const bool is_meditation = (kind == ActionKind::Ability && action_id == kAbilityMeditation);
    if (!is_focus && member->flags.power_boost) {
        member->flags.focus_counter = 0u;
        member->flags.power_boost = false;
    }
    if (!is_meditation && member->flags.meditation) {
        member->flags.meditation_counter = 0u;
        member->flags.meditation = false;
    }
}

} // namespace bof3::battle
