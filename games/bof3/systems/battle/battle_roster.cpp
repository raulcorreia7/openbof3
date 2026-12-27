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
        if (!actor.vitals.Alive() || actor.combatant.escaped) continue;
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

bool BattleRoster::RecomputeStats(BattlerId id) {
    auto* actor = actors.Find(id);
    if (actor == nullptr) return false;
    party::ResolveStats(actor->base, actor->modifiers, actor->stats, &actor->vitals, &actor->dirty_stats);
    return true;
}

usize BattleRoster::ResolveAllDirtyStats() {
    usize recomputed = 0u;
    for (BattleActor& actor : actors.Values()) {
        if (!actor.dirty_stats) continue;
        party::ResolveStats(actor.base, actor.modifiers, actor.stats, &actor.vitals, &actor.dirty_stats);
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
