#include <bof3/sim/battle/boss_ai_runner.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>

namespace bof3::sim_battle {
namespace {

using ::core::literals::operator""_id;

constexpr u8 kTargetNone = 0xFFu;
constexpr u8 kTargetEnemySideMask = 0x40u;
constexpr u8 kTargetPartySideMask = 0x80u;
constexpr u8 kTargetBothSidesMask = 0xC0u;

constexpr u8 kAiSlotAttack = 0u;
constexpr u8 kAiSlotDefend = 1u;
constexpr u8 kAiSlotEscape = 2u;
constexpr u8 kAiSlotAbility = 3u;

[[nodiscard]] bool IsReactionTriggered(const Combatant& enemy, u32 rule_index) noexcept {
    if (rule_index >= 32u) return false;
    return (enemy.triggered_reactions_mask & (1u << rule_index)) != 0u;
}

void SetReactionTriggered(Combatant& enemy, u32 rule_index, bool set) noexcept {
    if (rule_index >= 32u) return;
    if (set) {
        enemy.triggered_reactions_mask |= (1u << rule_index);
    } else {
        enemy.triggered_reactions_mask &= ~(1u << rule_index);
    }
}

[[nodiscard]] bool HitHasElement(const BattleState& state, const HitEventContext& hit, u16 required_mask) noexcept {
    if (hit.hp_change == 0) return false;
    if (hit.action_type == BattleCommandType::Ability) {
        return (hit.element_mask & required_mask) != 0u;
    }
    if (hit.action_type == BattleCommandType::Attack) {
        const Combatant* attacker = state.FindCombatant(hit.attacker_slot);
        if (attacker == nullptr || !attacker->IsPlayer()) return false;
        if ((required_mask & sim_rules::kElemDeath) != 0u) return false;
        return (attacker->weapon_elements & required_mask) != 0u;
    }
    return false;
}

[[nodiscard]] bool OtherReactionsTriggered(const Combatant& enemy, u32 skip_index) noexcept {
    const usize count = std::min<usize>(enemy.reactions.size(), 4u);
    if (count < 4u) return false;
    for (u32 i = 0u; i < 4u; ++i) {
        if (i == skip_index) continue;
        if (enemy.reactions[i].condition == static_cast<u8>(ReactionCondition::None)) return false;
        if (!IsReactionTriggered(enemy, i)) return false;
    }
    return true;
}

void ScaleEnemyStat(Combatant& enemy, u8 stat_type, u8 rate_percent, const sim_rules::RuleLimits& limits) noexcept {
    const i64 scale = static_cast<i64>(rate_percent) * 100;
    const i64 stat_cap = limits.IsClassic() ? 999 : limits.max_stat;
    const auto apply_cap = [](i64 val, i64 cap) noexcept {
        if (val < 0) return i64{0};
        return (cap > 0 && val > cap) ? cap : val;
    };

    switch (stat_type) {
    case 0u: {
        const i64 value = (enemy.hp * scale) / 1000;
        enemy.hp = std::min(enemy.max_hp, std::max<i64>(0, value));
        return;
    }
    case 1u: {
        const i64 value = (enemy.ap * scale) / 1000;
        enemy.ap = std::min(enemy.max_ap, std::max<i64>(0, value));
        return;
    }
    case 2u:
        enemy.base.power = apply_cap((enemy.base.power * scale) / 1000, stat_cap);
        return;
    case 3u:
        enemy.base.defense = apply_cap((enemy.base.defense * scale) / 1000, stat_cap);
        return;
    case 4u:
        enemy.base.agility = apply_cap((enemy.base.agility * scale) / 1000, stat_cap);
        return;
    case 5u:
        enemy.base.intelligence = apply_cap((enemy.base.intelligence * scale) / 1000, stat_cap);
        return;
    case 6u: {
        // Retail Battle_ScaleEnemyStat multiplies level * percent * (percent * 100) / 1000 in Classic1to1,
        // and fixes the duplicate percent factor under UnlockedModern.
        const i64 value = limits.IsClassic() ? (enemy.level * static_cast<i64>(rate_percent) * scale) / 1000
                                             : (enemy.level * scale) / 1000;
        enemy.level = apply_cap(value, stat_cap);
        return;
    }
    default:
        return;
    }
}

void SetEnemyResistanceBit(Combatant& enemy, u8 element_bit, u8 value) noexcept {
    // Retail skips RES_INDEX_STATUS (7) when mapping the 8 selector bits to resistance slots.
    const usize slot = element_bit == 7u ? 8u : static_cast<usize>(element_bit);
    if (slot < enemy.base.resistances.size()) {
        enemy.base.resistances[slot] = value;
        enemy.stats.resistances[slot] = value;
    }
}

[[nodiscard]] TargetSpec DecodeTargetSelector(u8 selector, u32 self_slot) noexcept {
    if (selector == kTargetBothSidesMask) return TargetSpec::Everyone();
    if (selector == kTargetPartySideMask) return TargetSpec::AllParty();
    if (selector == kTargetEnemySideMask) return TargetSpec::AllEnemies();
    if (selector == kTargetNone) return TargetSpec::SelfTarget(self_slot);
    return TargetSpec::SingleSlot(selector);
}

[[nodiscard]] u32 ParseAreaIndexFromPath(StrView area_path) noexcept {
    usize pos = area_path.rfind("area");
    if (pos == StrView::npos) pos = area_path.rfind("AREA");
    if (pos == StrView::npos) return 0u;
    u32 val = 0u;
    for (usize i = pos + 4u; i < area_path.size(); ++i) {
        const char c = area_path[i];
        if (c < '0' || c > '9') break;
        val = val * 10u + static_cast<u32>(c - '0');
    }
    return val;
}

} // namespace

const AuthenticBossDescriptor* FindAuthenticBoss(u32 encounter_id) noexcept {
    for (const auto& entry : kAuthenticBossEncounters) {
        if (entry.encounter_id == encounter_id) return &entry;
    }
    return nullptr;
}

Combatant BuildEnemyFromPrototype(const data::EnemyPrototype& proto, u32 slot) {
    Combatant enemy{};
    enemy.slot = slot;
    enemy.side = CombatantSide::Enemy;
    enemy.prototype_id = proto.id;
    enemy.name = proto.name.empty() ? proto.id : proto.name;
    enemy.character_id = static_cast<u8>(proto.retail_index & 0xFFu);
    enemy.enemy_family = static_cast<u8>((proto.retail_index >> 8u) & 0xFFu);
    enemy.boss_special_id = proto.special_id;
    enemy.is_boss = proto.is_boss;
    enemy.level = proto.level;
    enemy.hp = proto.hp;
    enemy.max_hp = proto.hp;
    enemy.ap = proto.ap;
    enemy.max_ap = proto.ap;
    enemy.base.power = proto.power;
    enemy.base.defense = proto.defense;
    enemy.base.agility = proto.agility;
    enemy.base.intelligence = proto.intelligence;
    enemy.base.accuracy = 100;
    enemy.base.evasion = 0;
    enemy.base.reprisal_chance = (proto.action_flags & kEnemyFlagReprisal) != 0u ? 25 : 0;
    enemy.base.critical_chance = (proto.action_flags & kEnemyFlagCritical) != 0u ? 15 : 0;
    for (usize i = 0u; i < enemy.base.resistances.size() && i < proto.resistances.size(); ++i) {
        enemy.base.resistances[i] = proto.resistances[i];
    }
    enemy.stats = enemy.base;
    enemy.event_flags = static_cast<u16>(proto.action_flags);
    enemy.reward_exp = proto.exp;
    enemy.reward_zenny = proto.zenny;
    enemy.drops[0u] = EnemyDropSlot{
        .item_id = static_cast<u16>(proto.steal.item_index),
        .category = static_cast<u8>(proto.steal.category),
        .rate = proto.steal.rate,
        .flags = proto.steal.flags,
    };
    enemy.drops[1u] = EnemyDropSlot{
        .item_id = static_cast<u16>(proto.drop.item_index),
        .category = static_cast<u8>(proto.drop.category),
        .rate = proto.drop.rate,
        .flags = proto.drop.flags,
    };

    // Map decision pattern byte back to index in kAiActionSlots.
    for (u8 idx = 0u; idx < 35u; ++idx) {
        if (kAiActionSlots[idx] == static_cast<u8>(proto.decision_pattern & 0xFFu)) {
            enemy.choice_ai = idx;
            break;
        }
    }

    for (usize i = 0u; i < enemy.ai_skills.size() && i < proto.initial_skills.size(); ++i) {
        enemy.ai_skills[i] = proto.initial_skills[i];
    }
    enemy.known_abilities = proto.skills;

    enemy.reactions.reserve(proto.reactions.size());
    for (const auto& rx : proto.reactions) {
        EnemyReactionRule rule{};
        rule.condition = rx.condition;
        rule.effect_type = rx.modifier;
        rule.selector = rx.mask;
        rule.value = rx.value;
        for (u8 idx = 0u; idx < 35u; ++idx) {
            if (kAiActionSlots[idx] == static_cast<u8>(rx.pattern & 0xFFu)) {
                rule.choice_ai = idx;
                break;
            }
        }
        for (usize i = 0u; i < rule.skills.size() && i < rx.skills.size(); ++i) {
            rule.skills[i] = rx.skills[i];
        }
        enemy.reactions.push_back(rule);
    }
    return enemy;
}

std::vector<Combatant> BuildBossFormationFromCatalog(u32 encounter_id, const data::PrototypeCatalog& catalog,
                                                     u32 first_enemy_slot) {
    std::vector<Combatant> enemies;
    const auto* desc = FindAuthenticBoss(encounter_id);
    if (desc == nullptr) return enemies;

    // Collect enemies residing in the boss's home area.
    std::vector<const data::EnemyPrototype*> area_enemies;
    for (const auto& ep : catalog.Enemies().All()) {
        if (!ep.active) continue;
        if (ParseAreaIndexFromPath(ep.area_path) == desc->home_area_id) {
            area_enemies.push_back(&ep);
        }
    }

    // Try matching the authentic formation slot (desc->enemy_group) in the boss home area.
    const data::FormationPrototype* matched_form = nullptr;
    for (const auto& fp : catalog.Formations().All()) {
        if (!fp.active) continue;
        if (ParseAreaIndexFromPath(fp.area_path) == desc->home_area_id && fp.encounter_slot == desc->enemy_group) {
            matched_form = &fp;
            break;
        }
    }

    u32 next_slot = first_enemy_slot;
    if (matched_form != nullptr && !area_enemies.empty()) {
        for (const u32 slot_idx : matched_form->enemy_slots) {
            if (slot_idx < area_enemies.size()) {
                Combatant c = BuildEnemyFromPrototype(*area_enemies[slot_idx], next_slot++);
                c.is_boss = true;
                enemies.push_back(std::move(c));
            }
        }
    }

    // If the formation slot is scripted/zero-rate (omitted from random formations), pull all boss
    // prototypes from the boss's home area directly from Plane 1 PrototypeCatalog.
    if (enemies.empty()) {
        for (const auto* ep : area_enemies) {
            if (ep->is_boss) {
                enemies.push_back(BuildEnemyFromPrototype(*ep, next_slot++));
            }
        }
    }
    if (enemies.empty() && !area_enemies.empty()) {
        Combatant c = BuildEnemyFromPrototype(*area_enemies.back(), next_slot++);
        c.is_boss = true;
        enemies.push_back(std::move(c));
    }
    return enemies;
}

BossAiRunner::BossAiRunner(const data::PrototypeCatalog* catalog, const sim_rules::RuleEngine* rules,
                           sim::EventBus* event_bus, sim::LuauHost* luau) noexcept
    : m_catalog(catalog), m_rules(rules), m_event_bus(event_bus), m_luau(luau) {}

u8 BossAiRunner::AbilityTargetingFlags(u32 ability_id) const noexcept {
    if (m_catalog != nullptr) {
        if (const auto* ab = m_catalog->Abilities().Find(std::format("ability_{}", ability_id)); ab != nullptr) {
            return static_cast<u8>(ab->flags & 0xFFu);
        }
        for (const auto& ab : m_catalog->Abilities().All()) {
            if (ab.active && ab.retail_index == ability_id) return static_cast<u8>(ab.flags & 0xFFu);
        }
    }
    return kAbilityTargetOpponent | kAbilityTargetSelect;
}

u32 BossAiRunner::PickFormationTarget(const BattleState& state, sim_rules::DeterministicRng& rng) const noexcept {
    std::vector<u32> party_slots;
    for (const auto& c : state.combatants) {
        if (c.IsPlayer() && c.active) party_slots.push_back(c.slot);
    }
    if (party_slots.empty()) return kTargetNone;

    const u8 form = static_cast<u8>(state.formation);
    if (party_slots.size() == 1u) {
        return state.FindCombatant(party_slots[0u])->IsBlocked() ? kTargetNone : party_slots[0u];
    }

    if (party_slots.size() == 2u) {
        const usize row = std::min<usize>(form, kPartialPartyTargetWeights.size() - 1u);
        u32 total = 0u;
        for (usize i = 0u; i < 2u; ++i) {
            if (!state.FindCombatant(party_slots[i])->IsBlocked()) {
                total += kPartialPartyTargetWeights[row][i];
            }
        }
        if (total == 0u) return kTargetNone;
        const u32 pick = static_cast<u32>(rng.Mod(static_cast<i32>(total)));
        u32 running = 0u;
        for (usize i = 0u; i < 2u; ++i) {
            if (state.FindCombatant(party_slots[i])->IsBlocked()) continue;
            running += kPartialPartyTargetWeights[row][i];
            if (pick < running) return party_slots[i];
        }
        return party_slots.back();
    }

    if (party_slots.size() == 3u) {
        const usize row = std::min<usize>(form, kFullPartyTargetWeights.size() - 1u);
        u32 total = 0u;
        for (usize i = 0u; i < 3u; ++i) {
            if (!state.FindCombatant(party_slots[i])->IsBlocked()) {
                total += kFullPartyTargetWeights[row][i];
            }
        }
        if (total == 0u) return kTargetNone;
        const u32 pick = static_cast<u32>(rng.Mod(static_cast<i32>(total)));
        u32 running = 0u;
        for (usize i = 0u; i < 3u; ++i) {
            if (state.FindCombatant(party_slots[i])->IsBlocked()) continue;
            running += kFullPartyTargetWeights[row][i];
            if (pick < running) return party_slots[i];
        }
        return party_slots.back();
    }

    // UnlockedModern (> 3 party members): uniform weighted draw across all living party members.
    std::vector<u32> living;
    for (const u32 s : party_slots) {
        if (!state.FindCombatant(s)->IsBlocked()) living.push_back(s);
    }
    if (living.empty()) return kTargetNone;
    return living[static_cast<usize>(rng.Mod(static_cast<i32>(living.size())))];
}

u8 BossAiRunner::PickLowestHpEnemySlot(const BattleState& state) const noexcept {
    u8 best_slot = 0u;
    i64 best_hp = std::numeric_limits<i64>::max();
    for (const auto& c : state.combatants) {
        if (!c.IsPlayer() && !c.IsBlocked() && c.hp < best_hp) {
            best_hp = c.hp;
            best_slot = static_cast<u8>(c.slot);
        }
    }
    return best_slot;
}

u8 BossAiRunner::PickWeakestPartySlot(const BattleState& state) const noexcept {
    u8 best_slot = 0u;
    i64 best_hp = std::numeric_limits<i64>::max();
    for (const auto& c : state.combatants) {
        if (c.IsPlayer() && !c.IsBlocked() && c.hp < best_hp) {
            best_hp = c.hp;
            best_slot = static_cast<u8>(c.slot);
        }
    }
    return best_slot;
}

u8 BossAiRunner::PickRandomOtherEnemySlot(const BattleState& state, u32 excluded_slot,
                                          sim_rules::DeterministicRng& rng) const noexcept {
    std::vector<u8> choices;
    for (const auto& c : state.combatants) {
        if (!c.IsPlayer() && !c.IsBlocked() && c.slot != excluded_slot) {
            choices.push_back(static_cast<u8>(c.slot));
        }
    }
    if (choices.empty()) return kTargetNone;
    return choices[static_cast<usize>(rng.Mod(static_cast<i32>(choices.size())))];
}

bool BossAiRunner::CheckInfluenceTarget(const BattleState& state, const Combatant& actor, BattleCommandType action_type,
                                        u32 skill_id, u8& out_selector) const noexcept {
    if (!state.influence_active) return true;
    const Combatant* inf_tgt = state.FindCombatant(state.influence_target_slot);
    if (inf_tgt == nullptr || inf_tgt->IsBlocked() || state.influence_target_slot == actor.slot) return true;
    if (actor.IsPlayer()) {
        out_selector = static_cast<u8>(state.influence_target_slot);
        return false;
    }
    if (actor.stats.intelligence < 2 || (actor.status & sim_rules::kStatusConfused) != 0u || actor.charging) {
        if (action_type == BattleCommandType::Ability) {
            const u8 tflags = AbilityTargetingFlags(skill_id);
            if ((tflags & kAbilityTargetAll) != 0u) {
                if ((tflags & kAbilityTargetBothSides) == 0u) {
                    out_selector = inf_tgt->IsPlayer() ? kTargetEnemySideMask : kTargetPartySideMask;
                } else {
                    out_selector = kTargetBothSidesMask;
                }
                return true;
            }
            if ((tflags & kAbilityTargetSelect) == 0u) {
                out_selector = static_cast<u8>(actor.slot);
                return true;
            }
        }
        out_selector = static_cast<u8>(state.influence_target_slot);
        return false;
    }
    return true;
}

u8 BossAiRunner::PickEnemyTargetSelector(const BattleState& state, const Combatant& enemy,
                                         BattleCommandType action_type, u32 skill_id,
                                         sim_rules::DeterministicRng& rng) const noexcept {
    switch (action_type) {
    case BattleCommandType::Attack: {
        if ((enemy.event_flags & kEnemyFlagTargetAllies) != 0u) {
            const u8 picked =
                state.living_enemy_count != 1u ? PickRandomOtherEnemySlot(state, enemy.slot, rng) : kTargetNone;
            if (picked == kTargetNone) return static_cast<u8>(PickFormationTarget(state, rng));
            return picked;
        }
        if ((enemy.event_flags & kEnemyFlagTargetWeakest) != 0u) {
            return PickWeakestPartySlot(state);
        }
        return static_cast<u8>(PickFormationTarget(state, rng));
    }
    case BattleCommandType::Ability: {
        const u8 tflags = AbilityTargetingFlags(skill_id);
        const u16 eflags = enemy.event_flags;
        if ((eflags & kEnemyFlagTargetAllies) != 0u) {
            if ((tflags & kAbilityTargetAll) != 0u) {
                if ((tflags & kAbilityTargetBothSides) != 0u && (tflags & kAbilityTargetSelect) == 0u) {
                    return kTargetBothSidesMask;
                }
                return (tflags & kAbilityTargetOpponent) != 0u ? kTargetEnemySideMask : kTargetPartySideMask;
            }
            if ((tflags & kAbilityTargetSelect) == 0u) return static_cast<u8>(enemy.slot);
            if ((tflags & kAbilityTargetOpponent) != 0u) {
                return state.living_enemy_count == 1u ? static_cast<u8>(PickFormationTarget(state, rng))
                                                      : PickRandomOtherEnemySlot(state, enemy.slot, rng);
            }
            if ((eflags & kEnemyFlagTargetWeakest) != 0u) return PickWeakestPartySlot(state);
            return static_cast<u8>(PickFormationTarget(state, rng));
        }

        if ((tflags & kAbilityTargetAll) != 0u) {
            if ((tflags & kAbilityTargetBothSides) != 0u && (tflags & kAbilityTargetSelect) == 0u) {
                return kTargetBothSidesMask;
            }
            return (tflags & kAbilityTargetOpponent) != 0u ? kTargetPartySideMask : kTargetEnemySideMask;
        }
        if ((tflags & kAbilityTargetSelect) == 0u) return static_cast<u8>(enemy.slot);
        if ((tflags & kAbilityTargetOpponent) != 0u) {
            if ((eflags & kEnemyFlagTargetWeakest) != 0u) return PickWeakestPartySlot(state);
            return static_cast<u8>(PickFormationTarget(state, rng));
        }
        return PickLowestHpEnemySlot(state);
    }
    default:
        return static_cast<u8>(enemy.slot);
    }
}

EnemyAiDecision BossAiRunner::ChooseEnemyAction(BattleState& state, u32 enemy_slot) const {
    EnemyAiDecision decision{};
    Combatant* enemy = state.FindCombatant(enemy_slot);
    if (enemy == nullptr || enemy->IsPlayer() || !enemy->CanAct()) return decision;

    const u8 ai_idx = static_cast<u8>(std::min<usize>(enemy->choice_ai, kAiActionSlots.size() - 1u));
    const u32 shift = static_cast<u32>(state.rng.Mask(3)) * 2u;
    u8 raw_action = static_cast<u8>((static_cast<u32>(kAiActionSlots[ai_idx]) >> shift) & 3u);

    // Optional Luau live boss AI action override via rules.add("boss.ai_action", ...).
    if (m_rules != nullptr && m_rules->Registry() != nullptr) {
        const std::array<std::pair<StrView, f64>, 4u> params{{
            {"encounter_id", static_cast<f64>(state.encounter_id)},
            {"enemy_slot", static_cast<f64>(enemy->slot)},
            {"round", static_cast<f64>(state.round)},
            {"hp_ratio", enemy->max_hp > 0 ? static_cast<f64>(enemy->hp) / static_cast<f64>(enemy->max_hp) : 0.0},
        }};
        const auto res = bof3::core::EvaluateLuauRule(m_rules->Registry(), "boss.ai_action"_id,
                                                      static_cast<f64>(raw_action), enemy->name, params);
        if (!res.cancelled && std::isfinite(res.value)) {
            raw_action = static_cast<u8>(std::clamp<i64>(static_cast<i64>(std::llround(res.value)), 0, 3));
        }
    }

    decision.raw_ai_slot = raw_action;
    if (state.influence_active && enemy->stats.intelligence < 2) {
        raw_action = kAiSlotAttack;
    }

    BattleCommandType cmd = BattleCommandType::Attack;
    u32 skill_id = 0u;
    switch (raw_action) {
    case kAiSlotAttack:
        cmd = BattleCommandType::Attack;
        break;
    case kAiSlotDefend:
        if ((enemy->event_flags & kEnemyFlagCanDefend) != 0u) {
            cmd = BattleCommandType::Defend;
            enemy->defending = true;
        } else {
            cmd = BattleCommandType::Attack;
        }
        break;
    case kAiSlotEscape:
        if ((enemy->event_flags & kEnemyFlagCanEscape) != 0u) {
            cmd = BattleCommandType::Escape;
        } else {
            cmd = BattleCommandType::Attack;
        }
        break;
    case kAiSlotAbility:
        if ((enemy->event_flags & kEnemyFlagCanAbility) != 0u) {
            cmd = BattleCommandType::Ability;
            skill_id = enemy->ai_skills[static_cast<usize>(state.rng.Mask(7))];
            if (m_rules != nullptr && m_rules->Registry() != nullptr) {
                const std::array<std::pair<StrView, f64>, 3u> params{{
                    {"encounter_id", static_cast<f64>(state.encounter_id)},
                    {"enemy_slot", static_cast<f64>(enemy->slot)},
                    {"phase", static_cast<f64>(enemy->boss_phase_tier)},
                }};
                const auto res = bof3::core::EvaluateLuauRule(m_rules->Registry(), "boss.ai_skill"_id,
                                                              static_cast<f64>(skill_id), enemy->name, params);
                if (!res.cancelled && std::isfinite(res.value)) {
                    skill_id = static_cast<u32>(std::max<i64>(0, static_cast<i64>(std::llround(res.value))));
                }
            }
        } else {
            cmd = BattleCommandType::Attack;
        }
        break;
    }

    u8 target_selector = kTargetNone;
    if ((enemy->status & sim_rules::kStatusConfused) != 0u || enemy->charging) {
        cmd = BattleCommandType::Attack;
        if (CheckInfluenceTarget(state, *enemy, cmd, skill_id, target_selector)) {
            if (!(state.rng.Mask(7) < 3 || state.living_enemy_count == 1u)) {
                target_selector = PickRandomOtherEnemySlot(state, enemy->slot, state.rng);
            } else {
                target_selector = static_cast<u8>(PickFormationTarget(state, state.rng));
            }
        }
    } else if (CheckInfluenceTarget(state, *enemy, cmd, skill_id, target_selector)) {
        target_selector = PickEnemyTargetSelector(state, *enemy, cmd, skill_id, state.rng);
        if (m_rules != nullptr && m_rules->Registry() != nullptr) {
            const std::array<std::pair<StrView, f64>, 3u> params{{
                {"encounter_id", static_cast<f64>(state.encounter_id)},
                {"enemy_slot", static_cast<f64>(enemy->slot)},
                {"action_type", static_cast<f64>(static_cast<u8>(cmd))},
            }};
            const auto res = bof3::core::EvaluateLuauRule(m_rules->Registry(), "boss.ai_target"_id,
                                                          static_cast<f64>(target_selector), enemy->name, params);
            if (!res.cancelled && std::isfinite(res.value)) {
                target_selector = static_cast<u8>(std::clamp<i64>(static_cast<i64>(std::llround(res.value)), 0, 255));
            }
        }
    }

    decision.raw_target_selector = target_selector;
    decision.action.actor_slot = enemy->slot;
    decision.action.command = target_selector == kTargetNone ? BattleCommandType::None : cmd;
    decision.action.ability_id = skill_id;
    decision.action.target = DecodeTargetSelector(target_selector, enemy->slot);
    return decision;
}

void BossAiRunner::ApplyReaction(BattleState& state, Combatant& enemy, u32 rule_index,
                                 const EnemyReactionRule& rule) const {
    const sim_rules::RuleLimits limits =
        m_rules != nullptr ? m_rules->Limits() : sim_rules::RuleLimits::UnlockedModern();
    switch (static_cast<ReactionEffect>(rule.effect_type)) {
    case ReactionEffect::AiOnly:
        break;
    case ReactionEffect::SetActionFlags:
        enemy.event_flags = rule.selector;
        break;
    case ReactionEffect::SetStatus:
        enemy.status = rule.selector;
        break;
    case ReactionEffect::ScaleStats: {
        u32 mask = rule.selector;
        for (u8 i = 0u; i < 8u; ++i) {
            if ((mask & 0x80u) != 0u) ScaleEnemyStat(enemy, i, rule.value, limits);
            mask <<= 1u;
        }
        break;
    }
    case ReactionEffect::SetResistances: {
        u32 mask = rule.selector;
        for (u8 i = 0u; i < 8u; ++i) {
            if ((mask & 0x80u) != 0u) SetEnemyResistanceBit(enemy, i, rule.value);
            mask <<= 1u;
        }
        break;
    }
    case ReactionEffect::SetItemRates:
        if ((rule.selector & 0x2u) != 0u) enemy.drops[0u].rate = rule.value;
        if ((rule.selector & 0x1u) != 0u) enemy.drops[1u].rate = rule.value;
        break;
    case ReactionEffect::ScaleRewards: {
        const i64 factor = static_cast<i64>(rule.value) * 100;
        if ((rule.selector & 0x2u) != 0u) {
            const i64 scaled = (enemy.reward_exp * factor) / 1000;
            enemy.reward_exp = limits.IsClassic() ? std::min<i64>(scaled, 0xFFFF) : std::max<i64>(0, scaled);
        }
        if ((rule.selector & 0x1u) != 0u) {
            const i64 scaled = (enemy.reward_zenny * factor) / 1000;
            enemy.reward_zenny = limits.IsClassic() ? std::min<i64>(scaled, 0xFFFF) : std::max<i64>(0, scaled);
        }
        break;
    }
    case ReactionEffect::SetBattleFlag:
        state.enemy_event_selector = rule.selector;
        break;
    }

    enemy.choice_ai = rule.choice_ai;
    enemy.ai_skills = rule.skills;

    const sim_rules::StatRescaleRequest rreq{
        .is_player = false,
        .base = enemy.base,
        .stat_multipliers = enemy.stat_multipliers,
        .charging = enemy.charging,
        .selection_bonus = enemy.selection_bonus,
        .zero_holy_resist = enemy.zero_holy_resist,
        .zero_fire_resist = enemy.zero_fire_resist,
    };
    enemy.stats = sim_rules::RescaleBattlerStats(rreq, limits);

    if (m_event_bus != nullptr) {
        m_event_bus->Trigger<EnemyReactionTriggeredEvent>(EnemyReactionTriggeredEvent{
            .enemy_slot = enemy.slot,
            .rule_index = rule_index,
            .condition = rule.condition,
            .effect_type = rule.effect_type,
        });
    }
    if (m_luau != nullptr) {
        const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
            {"enemy_slot", static_cast<f64>(enemy.slot)},
            {"rule_index", static_cast<f64>(rule_index)},
            {"condition", static_cast<f64>(rule.condition)},
            {"effect_type", static_cast<f64>(rule.effect_type)},
        }};
        m_luau->DispatchEvent("battle.boss_reaction"_id, fields);
    }
}

u32 BossAiRunner::EvaluateHitReactions(BattleState& state, u32 enemy_slot, const HitEventContext& hit) const {
    Combatant* enemy = state.FindCombatant(enemy_slot);
    if (enemy == nullptr || enemy->IsPlayer()) return 0u;

    u32 triggered = 0u;
    for (u32 i = 0u; i < static_cast<u32>(enemy->reactions.size()); ++i) {
        const EnemyReactionRule& rule = enemy->reactions[i];
        bool match = false;
        bool repeat = false;
        switch (static_cast<ReactionCondition>(rule.condition)) {
        case ReactionCondition::HitFire:
            match = HitHasElement(state, hit, sim_rules::kElemFire);
            break;
        case ReactionCondition::HitFrost:
            match = HitHasElement(state, hit, sim_rules::kElemFrost);
            break;
        case ReactionCondition::HitElectric:
            match = HitHasElement(state, hit, sim_rules::kElemElectric);
            break;
        case ReactionCondition::HitEarth:
            match = HitHasElement(state, hit, sim_rules::kElemEarth);
            break;
        case ReactionCondition::HitWind:
            match = HitHasElement(state, hit, sim_rules::kElemWind);
            break;
        case ReactionCondition::HitHoly:
            match = HitHasElement(state, hit, sim_rules::kElemHoly);
            break;
        case ReactionCondition::HitPsionic:
            match = HitHasElement(state, hit, sim_rules::kElemPsionic);
            break;
        case ReactionCondition::HitDeath:
            match = HitHasElement(state, hit, sim_rules::kElemDeath);
            break;
        case ReactionCondition::HitStatus:
            match = HitHasElement(state, hit, sim_rules::kElemStatus);
            break;
        case ReactionCondition::HitByAbility:
            match = hit.action_type == BattleCommandType::Ability && hit.hp_change != 0;
            break;
        case ReactionCondition::HitByAttack:
            match = hit.action_type == BattleCommandType::Attack && hit.hp_change != 0;
            break;
        case ReactionCondition::Blinded:
            match = (enemy->status & sim_rules::kStatusBlind) != 0u;
            break;
        case ReactionCondition::Poisoned:
            match = (enemy->status & sim_rules::kStatusPoisoned) != 0u;
            break;
        case ReactionCondition::NothingToSteal:
            match = enemy->drops[0u].rate == 0u;
            break;
        case ReactionCondition::RepeatHitFire:
            match = HitHasElement(state, hit, sim_rules::kElemFire);
            repeat = true;
            break;
        case ReactionCondition::RepeatHitFrost:
            match = HitHasElement(state, hit, sim_rules::kElemFrost);
            repeat = true;
            break;
        case ReactionCondition::RepeatHitElectric:
            match = HitHasElement(state, hit, sim_rules::kElemElectric);
            repeat = true;
            break;
        case ReactionCondition::RepeatHitByAttack:
            match = hit.action_type == BattleCommandType::Attack && hit.hp_change != 0;
            repeat = true;
            break;
        case ReactionCondition::LethalHit:
            match = enemy->hp <= hit.hp_change;
            break;
        default:
            break;
        }

        if (!match) continue;
        if (repeat) {
            ApplyReaction(state, *enemy, i, rule);
            ++triggered;
        } else if (!IsReactionTriggered(*enemy, i)) {
            ApplyReaction(state, *enemy, i, rule);
            SetReactionTriggered(*enemy, i, true);
            ++triggered;
        }
    }
    return triggered;
}

u32 BossAiRunner::EvaluateRoundReactions(BattleState& state) const {
    state.RefreshLivingCounts();
    i64 leader_level = 1;
    for (const auto& c : state.combatants) {
        if (c.IsPlayer() && c.active) {
            leader_level = c.level;
            break;
        }
    }

    u32 any_enemy_low_hp = 0u;
    for (const auto& c : state.combatants) {
        if (!c.IsPlayer() && !c.IsBlocked() && (c.status & sim_rules::kStatusLowHp) != 0u) {
            ++any_enemy_low_hp;
        }
    }

    u32 triggered = 0u;
    for (auto& enemy : state.combatants) {
        if (enemy.IsPlayer() || enemy.IsBlocked()) continue;

        for (u32 i = 0u; i < static_cast<u32>(enemy.reactions.size()); ++i) {
            const EnemyReactionRule& rule = enemy.reactions[i];
            bool evaluated = true;
            bool cond = false;
            switch (static_cast<ReactionCondition>(rule.condition)) {
            case ReactionCondition::HpQuarter:
                cond = enemy.hp <= enemy.max_hp / 4;
                break;
            case ReactionCondition::HpHalf:
                cond = enemy.hp <= enemy.max_hp / 2;
                break;
            case ReactionCondition::ApFifth:
                cond = enemy.ap <= enemy.max_ap / 5;
                break;
            case ReactionCondition::EnemyLowHp:
                cond = any_enemy_low_hp != 0u;
                break;
            case ReactionCondition::EnemyDown:
                cond = state.initial_enemy_count > state.living_enemy_count;
                break;
            case ReactionCondition::LastEnemy:
                cond = state.living_enemy_count == 1u;
                break;
            case ReactionCondition::HpOverHalf:
                cond = enemy.hp > enemy.max_hp / 2;
                break;
            case ReactionCondition::ApOverHalf:
                cond = enemy.ap > enemy.max_ap / 2;
                break;
            case ReactionCondition::Round2:
                cond = state.round == 2u;
                break;
            case ReactionCondition::Round10:
                cond = state.round == 10u;
                break;
            case ReactionCondition::Outleveled:
                cond = (leader_level - enemy.level) >= 6;
                break;
            case ReactionCondition::EvenRound:
                cond = (state.round & 1u) == 0u;
                break;
            case ReactionCondition::OddRound:
                cond = (state.round & 1u) != 0u;
                break;
            case ReactionCondition::ThirdRound:
                cond = (state.round % 3u) == 0u;
                break;
            case ReactionCondition::NotThirdRound:
                cond = (state.round % 3u) != 0u;
                break;
            case ReactionCondition::OneMemberLeft:
                cond = state.living_party_count == 1u;
                break;
            case ReactionCondition::NotOneMemberLeft:
                cond = state.living_party_count != 1u;
                break;
            case ReactionCondition::NoEnemyDown:
                cond = state.living_enemy_count == state.initial_enemy_count;
                break;
            case ReactionCondition::NotLastEnemy:
                cond = state.living_enemy_count != 1u;
                break;
            case ReactionCondition::OthersTriggered:
                cond = OtherReactionsTriggered(enemy, i);
                break;
            case ReactionCondition::BattleFlagOne:
                cond = state.enemy_event_selector == 1u;
                break;
            default:
                evaluated = false;
                break;
            }
            if (!evaluated) continue;

            if (cond) {
                if (!IsReactionTriggered(enemy, i)) {
                    ApplyReaction(state, enemy, i, rule);
                    SetReactionTriggered(enemy, i, true);
                    ++triggered;
                }
            } else if (IsReactionTriggered(enemy, i)) {
                SetReactionTriggered(enemy, i, false);
            }
        }

        // Data-driven Boss phase tier tracking + optional Luau phase override.
        if (enemy.is_boss && enemy.max_hp > 0) {
            const f64 hp_ratio = static_cast<f64>(enemy.hp) / static_cast<f64>(enemy.max_hp);
            u8 next_phase = (hp_ratio <= 0.30) ? 3u : (hp_ratio <= 0.65 ? 2u : 1u);
            if (m_rules != nullptr && m_rules->Registry() != nullptr) {
                const std::array<std::pair<StrView, f64>, 3u> params{{
                    {"encounter_id", static_cast<f64>(state.encounter_id)},
                    {"hp_ratio", hp_ratio},
                    {"round", static_cast<f64>(state.round)},
                }};
                const auto eval = bof3::core::EvaluateLuauRule(m_rules->Registry(), "boss.phase_transition"_id,
                                                               static_cast<f64>(next_phase), enemy.name, params);
                if (!eval.cancelled && std::isfinite(eval.value)) {
                    next_phase = static_cast<u8>(std::clamp<i64>(static_cast<i64>(std::llround(eval.value)), 1, 16));
                }
            }
            if (next_phase != enemy.boss_phase_tier) {
                const u8 old_phase = enemy.boss_phase_tier;
                enemy.boss_phase_tier = next_phase;
                if (m_event_bus != nullptr) {
                    m_event_bus->Trigger<BossPhaseChangedEvent>(BossPhaseChangedEvent{
                        .enemy_slot = enemy.slot,
                        .encounter_id = state.encounter_id,
                        .old_phase = old_phase,
                        .new_phase = next_phase,
                    });
                }
                if (m_luau != nullptr) {
                    const std::array<std::pair<StrView, sim::LuauScalar>, 4u> fields{{
                        {"enemy_slot", static_cast<f64>(enemy.slot)},
                        {"encounter_id", static_cast<f64>(state.encounter_id)},
                        {"old_phase", static_cast<f64>(old_phase)},
                        {"new_phase", static_cast<f64>(next_phase)},
                    }};
                    m_luau->DispatchEvent("battle.boss_phase"_id, fields);
                }
            }
        }
    }
    return triggered;
}

BossEndingSummary BossAiRunner::EvaluateBossEnding(const BattleState& state, u8 current_script_var0) const noexcept {
    BossEndingSummary out{};
    out.encounter_id = state.encounter_id;
    out.script_var0 = current_script_var0;
    const auto* desc = FindAuthenticBoss(state.encounter_id);
    if (desc != nullptr) {
        out.options = desc->options;
        // Retail s_BattleEncounters options bits 6 & 7 denote story-continue/non-fatal boss bouts.
        out.allow_story_continue_on_defeat = (desc->options & 0xC0u) != 0u;
    }
    switch (state.outcome) {
    case BattleOutcome::InProgress:
        out.exit = BossEndingExit::InProgress;
        break;
    case BattleOutcome::Victory:
        out.exit = BossEndingExit::Victory;
        break;
    case BattleOutcome::Escaped:
        out.exit = BossEndingExit::Escaped;
        break;
    case BattleOutcome::Defeat:
        out.exit = out.allow_story_continue_on_defeat ? BossEndingExit::ScriptedContinue : BossEndingExit::GameOver;
        break;
    }
    return out;
}

} // namespace bof3::sim_battle
