#include <bof3/systems/core/catalog_view.hpp>

#include "combat_resolver_internal.hpp"

#include <algorithm>

namespace bof3::battle {
namespace {

constexpr i64 kInfluenceMinEnemyInt = 2;

[[nodiscard]] bool IsLearnerEligible(const BattleActor& actor, BattlerId enemy_caster) noexcept {
    if (!actor.combatant.is_ally || !actor.vitals.Alive() || actor.combatant.escaped || actor.flags.fused_into_dragon)
        return false;
    if ((actor.ailments.mask & internal::kBlockedLearnerStatusMask) != 0u) return false;
    return actor.flags.examining && actor.flags.examine_target == enemy_caster;
}

[[nodiscard]] bool IsSkillAlreadyKnown(Span<const u32> learned_skills, u32 ability_id) noexcept {
    return std::ranges::find(learned_skills, ability_id) != learned_skills.end();
}

[[nodiscard]] bool RollLearnCandidate(const BattleActor& actor, u8 learn_difficulty, bool learnable,
                                      sim::DeterministicRng& rng) noexcept {
    if (!learnable) {
        return rng.RangeU32(0u, 1u) == 0u;
    }
    const usize tier = std::min<usize>(learn_difficulty, kBattleLearnOdds.size() - 1u);
    const bool is_peco = actor.identity.character_id == kCharacterIdPeco;
    const u8 odds = is_peco ? kBattleLearnOddsPeco[tier] : kBattleLearnOdds[tier];
    return odds > 0u && rng.RangeU32(0u, static_cast<u32>(odds) - 1u) == 0u;
}

} // namespace

ItemCancelOutcome CancelQueuedTurnItem(const PendingTurnItemRollback& pending, bool fix_item_rollback) noexcept {
    if (!pending.swapped_equip_mid_turn || fix_item_rollback) {
        return ItemCancelOutcome{
            .restored_item_count = pending.reserved_count,
            .active_equip_id = pending.post_swap_equip_id,
            .equip_preserved = true,
        };
    }
    return ItemCancelOutcome{
        .restored_item_count = pending.reserved_count,
        .active_equip_id = pending.pre_swap_equip_id,
        .equip_preserved = false,
    };
}

const Enemy* CombatResolver::FindEnemyDef(const GameContent* content, u32 id) const noexcept {
    if (m_active_field != nullptr) {
        for (const Enemy& e : m_active_field->units) {
            if (e.id == id) return &e;
        }
    }
    if (content == nullptr) return nullptr;
    for (const Enemy& e : content->enemy_catalog) {
        if (e.id == id) return &e;
    }
    for (const FieldMap& area : content->areas) {
        for (const Enemy& e : area.units) {
            if (e.id == id) return &e;
        }
    }
    return nullptr;
}

ExamineReport CombatResolver::BuildExamineReport(const BattleRoster& roster, const GameContent* content,
                                                 BattlerId target) const noexcept {
    ExamineReport r{};
    const BattleActor* actor = roster.Find(target);
    if (actor == nullptr) return r;
    r.valid = true;
    r.target = target;
    core::CatalogView fallback_view{};
    if (m_catalog == nullptr && content != nullptr) {
        fallback_view = core::CatalogView{*content};
    }
    const core::CatalogView& view = m_catalog != nullptr ? *m_catalog : fallback_view;
    const Enemy* enemy_def = FindEnemyDef(content, actor->combatant.enemy_id);
    if (enemy_def != nullptr) {
        const Enemy merged = view.OverlayEnemy(*enemy_def);
        r.name = merged.name;
        r.level = static_cast<i64>(merged.level);
        r.drop = merged.drop;
        r.steal = merged.steal;
    } else if (const auto resolved = view.ResolveEnemy(actor->combatant.enemy_id)) {
        r.name = resolved->name;
        r.level = static_cast<i64>(resolved->level);
        r.drop = resolved->drop;
        r.steal = resolved->steal;
    }
    if (actor->flags.stolen) r.steal = {};
    r.hp = actor->vitals.hp;
    r.ap = actor->vitals.ap;
    r.max_hp = actor->stats.max_hp;
    r.max_ap = actor->stats.max_ap;
    if (r.level <= 1) r.level = actor->stats.level;
    r.resistances = actor->affinity.resistance;
    return r;
}

BattlerId CombatResolver::ResolveInfluenceTarget(const BattleRoster& roster, const InfluenceState& influence,
                                                 BattlerId acting, BattlerId chosen_target, bool is_aoe,
                                                 bool self_only) noexcept {
    if (is_aoe || self_only || !influence.active || !influence.target.Valid() || influence.target == acting)
        return chosen_target;
    const BattleActor* inf_target = roster.Find(influence.target);
    if (inf_target == nullptr || !inf_target->vitals.Alive() || inf_target->combatant.escaped ||
        inf_target->flags.fused_into_dragon)
        return chosen_target;

    const BattleActor* actor = roster.Find(acting);
    if (actor == nullptr) return chosen_target;
    if (actor->combatant.is_ally) return influence.target;

    const bool enemy_susceptible = actor->stats.intelligence < kInfluenceMinEnemyInt ||
                                   (actor->ailments.mask & kBattleStatusConfused) != 0u || actor->flags.berserk_charge;
    if (!enemy_susceptible) return chosen_target;
    return influence.target;
}

BattlerId CombatResolver::PickWeretigerTarget(const BattleRoster& roster, BattlerId actor, Span<const BattlerId> allies,
                                              Span<const BattlerId> enemies, sim::DeterministicRng& rng) {
    const BattleActor* acting = roster.Find(actor);
    const u8 charge =
        acting != nullptr ? std::min<u8>(acting->flags.weretiger_turns, kMaxWeretigerPartyAttackWeight) : 0u;

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> other_allies{};
    for (const BattlerId id : allies) {
        if (id == actor) continue;
        if (const BattleActor* a = roster.Find(id);
            a != nullptr && a->vitals.Alive() && !a->combatant.escaped && !a->flags.fused_into_dragon)
            other_allies.push_back(id);
    }
    if (!other_allies.empty() && rng.RangeU32(0u, kWeretigerTargetRollMod - 1u) < charge) {
        return other_allies[rng.Index(other_allies.size())];
    }

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> living_enemies{};
    for (const BattlerId id : enemies) {
        if (const BattleActor* e = roster.Find(id); e != nullptr && e->vitals.Alive() && !e->combatant.escaped)
            living_enemies.push_back(id);
    }
    if (!living_enemies.empty()) {
        return living_enemies[rng.Index(living_enemies.size())];
    }
    return kInvalidBattlerId;
}

SkillLearnOutcome CombatResolver::PickSkillLearner(BattleRoster& roster, BattlerId enemy_caster, u32 ability_id,
                                                   u8 learn_difficulty, bool learnable, BattlerId direct_target,
                                                   bool target_all, Span<const BattlerId> allies,
                                                   Span<const u32> party_learned_skills, sim::DeterministicRng& rng) {
    SkillLearnOutcome out{.ability_id = ability_id};
    if (ability_id == 0u || (learnable && IsSkillAlreadyKnown(party_learned_skills, ability_id))) return out;

    if (!target_all && direct_target.Valid()) {
        if (BattleActor* direct = roster.Find(direct_target);
            direct != nullptr && IsLearnerEligible(*direct, enemy_caster) &&
            RollLearnCandidate(*direct, learn_difficulty, learnable, rng)) {
            direct->flags.learning_pending = true;
            out.picked = true;
            out.learner = direct_target;
            return out;
        }
    }

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> candidates{};
    for (const BattlerId aid : allies) {
        const BattleActor* member = roster.Find(aid);
        if (member == nullptr || !IsLearnerEligible(*member, enemy_caster)) continue;
        if (RollLearnCandidate(*member, learn_difficulty, learnable, rng)) {
            candidates.push_back(aid);
        }
    }
    if (candidates.empty()) return out;

    const BattlerId picked = candidates[rng.Index(candidates.size())];
    if (BattleActor* winner = roster.Find(picked)) {
        winner->flags.learning_pending = true;
        out.picked = true;
        out.learner = picked;
    }
    return out;
}

SkillLearnOutcome CombatResolver::LearnPendingSkills(BattleRoster& roster, Span<const BattlerId> allies, u32 ability_id,
                                                     bool learnable, party::PartyRoster* party_roster,
                                                     std::vector<u32>* party_learned_skills) {
    SkillLearnOutcome out{.ability_id = ability_id};
    for (const BattlerId aid : allies) {
        BattleActor* member = roster.Find(aid);
        if (member == nullptr || !member->flags.learning_pending) continue;
        member->flags.learning_pending = false;
        if (out.learned || ability_id == 0u || !member->vitals.Alive() || member->combatant.escaped ||
            member->flags.fused_into_dragon || (member->ailments.mask & internal::kBlockedLearnerStatusMask) != 0u)
            continue;
        out.picked = true;
        out.learner = aid;
        if (!learnable) {
            out.cant_learn_notice = true;
            continue;
        }
        const bool already_known =
            party_learned_skills != nullptr && IsSkillAlreadyKnown(*party_learned_skills, ability_id);
        if (already_known) continue;
        if (party_roster != nullptr && member->source_character.has_value()) {
            auto* ch = party_roster->Find(*member->source_character);
            if (!ch || ch->progression.HasAnySkill(ability_id) || !ch->progression.AddEnemySkill(ability_id)) continue;
        }
        if (party_learned_skills != nullptr) {
            party_learned_skills->push_back(ability_id);
        }
        out.learned = true;
    }
    return out;
}

} // namespace bof3::battle
