#include "battle_roster.hpp"

#include <algorithm>
#include <utility>

namespace bof3::battle {
namespace {

[[nodiscard]] bool HasCustomAffinity(const ElementalAffinity& affinity) noexcept {
    return std::ranges::any_of(affinity.resistance, [](u8 rank) noexcept { return rank != 0u; });
}

[[nodiscard]] ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> CollectLivingTeam(const BattleRoster& roster,
                                                                                          bool want_allies) {
    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> out{};
    const auto values = roster.actors.Values();
    for (usize i = 0u; i < values.size(); ++i) {
        const BattleActor& actor = values[i];
        if (actor.combatant.is_ally != want_allies) continue;
        if (!actor.vitals.Alive() || actor.combatant.escaped || actor.flags.fused_into_dragon) continue;
        out.push_back(roster.actors.HandleAtDense(i));
    }
    std::ranges::sort(out, [&roster](BattlerId a, BattlerId b) noexcept {
        const BattleActor* lhs = roster.Find(a);
        const BattleActor* rhs = roster.Find(b);
        const u32 lhs_slot = lhs != nullptr ? lhs->combatant.slot : 0u;
        const u32 rhs_slot = rhs != nullptr ? rhs->combatant.slot : 0u;
        if (lhs_slot != rhs_slot) return lhs_slot < rhs_slot;
        return a.Raw() < b.Raw();
    });
    return out;
}

} // namespace

BattlerId BattleRoster::CreateActor(BattleActor init) {
    return actors.Insert(std::move(init));
}

bool BattleRoster::DestroyActor(BattlerId id) noexcept {
    return actors.Erase(id);
}

::core::SmallVector<BattlerId, kInlineBattleTeamCapacity>
BattleRoster::SyncFromParty(const party::PartyRoster& party_roster) {
    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> spawned{};
    spawned.reserve(party_roster.active_members.size());

    for (usize slot = 0u; slot < party_roster.active_members.size(); ++slot) {
        const CharacterId cid = party_roster.active_members[slot];
        const party::Character* ch = party_roster.Find(cid);
        if (ch == nullptr) continue;

        BattleActor actor{};
        actor.combatant = ch->combatant;
        actor.combatant.slot = static_cast<u32>(slot);
        actor.combatant.is_ally = true;
        actor.combatant.guarding = false;
        actor.combatant.observing = false;
        actor.combatant.escaped = false;
        actor.identity = ch->identity;
        actor.base = ch->base;
        actor.stats = ch->stats;
        actor.vitals = ch->vitals;
        actor.modifiers = ch->modifiers;
        actor.equipment = ch->equipment;
        actor.dragon_form = ch->dragon_form;
        actor.active_dragon = ch->active_dragon;
        actor.ailments = ch->ailments;
        actor.condition = ch->condition;
        if (HasCustomAffinity(ch->affinity)) {
            actor.affinity = ch->affinity;
        }
        actor.experience.total_exp = ch->progression.total_exp;
        actor.source_character = cid;
        actor.dirty_stats = ch->dirty_stats;
        actor.mod_data = ch->mod_data;

        const BattlerId bid = CreateActor(std::move(actor));
        if (auto* created = Find(bid); created != nullptr && created->dirty_stats) {
            (void)RecomputeStats(bid);
        }
        spawned.push_back(bid);
    }
    return spawned;
}

void BattleRoster::SyncBackToParty(party::PartyRoster& party_roster) const {
    for (const BattleActor& actor : actors.Values()) {
        if (!actor.combatant.is_ally || !actor.source_character.has_value()) continue;
        party::Character* ch = party_roster.Find(*actor.source_character);
        if (ch == nullptr) continue;
        ch->vitals = actor.vitals;
        ch->ailments = actor.ailments;
        ch->condition = actor.condition;
        ch->dragon_form = actor.dragon_form;
        ch->active_dragon = actor.active_dragon;
        ch->equipment = actor.equipment;
    }
}

::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> BattleRoster::LivingAllies() const {
    return CollectLivingTeam(*this, true);
}

::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> BattleRoster::LivingEnemies() const {
    return CollectLivingTeam(*this, false);
}

namespace {

constexpr i64 kStatScalePercent = 100;
constexpr i64 kChargePowerMultiplier = 3;

void ApplyRetailBattleStatMultipliers(BattleActor& actor) noexcept {
    const auto& mults = actor.flags.stat_multipliers;
    const auto scale_i64 = [](i64 value, i8 mult) noexcept -> i64 {
        const i64 pct = kStatScalePercent + static_cast<i64>(mult) * 2;
        return std::max<i64>(0, SaturatingAdd(SaturatingMul(value / kStatScalePercent, pct),
                                              value % kStatScalePercent * pct / kStatScalePercent));
    };
    const auto scale_f64 = [](f64 value, i8 mult) noexcept -> f64 {
        const f64 pct = static_cast<f64>(kStatScalePercent + static_cast<i64>(mult) * 2);
        return std::max<f64>(0.0, (value * pct) / static_cast<f64>(kStatScalePercent));
    };

    actor.stats.power = scale_i64(actor.stats.power, mults[static_cast<usize>(BattleStatIndex::Power)]);
    actor.stats.defense = scale_i64(actor.stats.defense, mults[static_cast<usize>(BattleStatIndex::Defense)]);
    actor.stats.agility = scale_i64(actor.stats.agility, mults[static_cast<usize>(BattleStatIndex::Agility)]);
    actor.stats.intelligence =
        scale_i64(actor.stats.intelligence, mults[static_cast<usize>(BattleStatIndex::Intelligence)]);
    actor.stats.crit_rate = scale_f64(actor.stats.crit_rate, mults[static_cast<usize>(BattleStatIndex::Critical)]);
    actor.stats.evasion = scale_f64(actor.stats.evasion, mults[static_cast<usize>(BattleStatIndex::Evasion)]);
    actor.stats.accuracy = scale_f64(actor.stats.accuracy, mults[static_cast<usize>(BattleStatIndex::Accuracy)]);

    if (actor.flags.weretiger_active) {
        actor.stats.power = SaturatingMul(actor.stats.power, kChargePowerMultiplier);
    }
    if (actor.flags.berserk_charge) {
        actor.stats.power = SaturatingMul(actor.stats.power, kChargePowerMultiplier);
    }
    if (actor.flags.last_resort) {
        actor.stats.power = SaturatingAdd(actor.stats.power, actor.stats.defense);
        actor.stats.defense = 0;
    }
}

} // namespace

bool BattleRoster::RecomputeStats(BattlerId id) {
    auto* actor = actors.Find(id);
    if (actor == nullptr) return false;
    party::ResolveStats(actor->base, actor->modifiers, actor->stats, &actor->vitals, &actor->dirty_stats);
    ApplyRetailBattleStatMultipliers(*actor);
    return true;
}

usize BattleRoster::ResolveAllDirtyStats() {
    usize recomputed = 0u;
    for (BattleActor& actor : actors.Values()) {
        if (!actor.dirty_stats) continue;
        party::ResolveStats(actor.base, actor.modifiers, actor.stats, &actor.vitals, &actor.dirty_stats);
        ApplyRetailBattleStatMultipliers(actor);
        ++recomputed;
    }
    return recomputed;
}

void MarkStatsDirty(BattleActor& actor) noexcept {
    actor.dirty_stats = true;
}

void MarkStatsDirty(BattleRoster& roster, BattlerId id) noexcept {
    if (auto* actor = roster.Find(id)) {
        actor->dirty_stats = true;
    }
}

void AddStatMultiplierClamped(BattleActor& actor, BattleStatIndex stat, i16 delta) noexcept {
    const auto idx = static_cast<usize>(stat);
    if (idx >= kBattleStatMultiplierCount) return;
    const i32 total = static_cast<i32>(actor.flags.stat_multipliers[idx]) + static_cast<i32>(delta);
    actor.flags.stat_multipliers[idx] =
        static_cast<i8>(std::clamp<i32>(total, kBattleStatMultiplierMin, kBattleStatMultiplierMax));
    actor.dirty_stats = true;
}

void AddStatMultiplierClamped(BattleRoster& roster, BattlerId id, BattleStatIndex stat, i16 delta) noexcept {
    if (auto* actor = roster.Find(id)) {
        AddStatMultiplierClamped(*actor, stat, delta);
    }
}

void AttachModifier(BattleActor& actor, const party::StatModifier& mod) {
    party::AttachModifier(actor.modifiers, actor.dirty_stats, mod);
}

void AttachModifier(BattleRoster& roster, BattlerId id, const party::StatModifier& mod) {
    if (auto* actor = roster.Find(id)) {
        AttachModifier(*actor, mod);
    }
}

usize DetachModifiersBySource(BattleActor& actor, ::core::StrID source_id) {
    return party::DetachModifiersBySource(actor.modifiers, actor.dirty_stats, source_id);
}

usize DetachModifiersBySource(BattleRoster& roster, BattlerId id, ::core::StrID source_id) {
    auto* actor = roster.Find(id);
    return actor != nullptr ? DetachModifiersBySource(*actor, source_id) : 0u;
}

} // namespace bof3::battle
