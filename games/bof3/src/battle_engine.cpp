#include <bof3/battle_engine.hpp>
#include <bof3/rpg_formulas.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace bof3 {

namespace {

[[nodiscard]] u64 fnv1a_mix(u64 h, u64 v) noexcept {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

i64 party_defense(const BattleSession& battle, const BattleUnit& target) {
    i64 total_def = 0;
    usize party_count = 0;
    for (const auto& member : battle.combatants) {
        if (member.is_party) {
            total_def += member.def;
            ++party_count;
        }
    }
    return battle_party_defense(total_def, party_count, target.def);
}

i64 physical_roll(BattleSession& battle, const BattleUnit& actor, const BattleUnit& target, i64 power, f64 multiplier,
                  bool ignore_defense) {
    auto& rng = battle.rng.battle();
    const bool incoming = !actor.is_party && target.is_party;
    const auto defense = incoming ? party_defense(battle, target) : target.def;
    i64 base = std::max<i64>(0, power - (ignore_defense ? 0 : defense));
    // The damage floor makes the first level-band divisor (10) the only reachable entry.
    if (incoming) base += static_cast<i64>(actor.level) * (2 + (rng.next_u32() & 1u)) / 10;
    base += rng.next_u32() & 1u;
    constexpr auto spread = std::to_array<i64>({218, 230, 243, 256, 269, 282, 294, 307});
    const auto scaled_unit = base * 205 * spread[rng.next_u32() & 7u] / 256;
    const auto scaled = static_cast<i64>(static_cast<f64>(scaled_unit) * multiplier);
    return static_cast<i64>(std::floor(static_cast<f64>(scaled + 128) / 256.0));
}

// g_BattleAbilityEffectIds in battle/15/battle_escape.c dispatches to these
// Battle_RollHPDamage divisors in battle_spell_effects.c.
i64 hp_divisor(u64 id) {
    switch (id) {
    case 46:
    case 47:
    case 120:
    case 122:
    case 123:
    case 124:
    case 125:
    case 127:
    case 220:
    case 223:
        return 3;
    case 131:
        return 1;
    case 132:
    case 218:
    case 219:
    case 221:
    case 224:
        return 2;
    default:
        return 0;
    }
}

i64 ability_damage(BattleSession& battle, const BattleUnit& actor, const BattleUnit& target, const BattleCommand& cmd,
                   i64 power, f64 multiplier) {
    // Battle_RollActionDamage and Battle_RollHPDamage, battle/15/battle_damage_rules.c.
    const auto id = cmd.ability_or_item_id.hash;
    if (id == 120 && actor.name == "Whelp") return 9999; // Whelp's fixed effect, not a damage cap.
    const auto variance = 85 + 5 * (battle.rng.battle().next_u32() & 7u);
    const auto divisor = hp_divisor(id);
    long double damage;
    if (divisor) {
        const auto base = actor.hp / divisor;
        damage = static_cast<long double>(base) * variance * multiplier / 100;
    } else {
        const auto defense = std::max(50, 100 - target.intl / 5);
        const auto scaled = std::trunc(static_cast<long double>(power) * (100LL + actor.intl) * defense / 100);
        damage = std::trunc(scaled * multiplier) * variance / 10000;
    }
    if (damage >= static_cast<long double>(std::numeric_limits<i64>::max())) return std::numeric_limits<i64>::max();
    if (damage <= -static_cast<long double>(std::numeric_limits<i64>::max())) return -std::numeric_limits<i64>::max();
    const auto value = static_cast<i64>(damage);
    return id == 120 ? std::max<i64>(0, value - target.def) : value;
}

} // namespace

// --- RW-40: StatusEffectSet ---

void StatusEffectSet::apply(StrId status_id, u32 duration_turns, i32 potency) {
    for (StatusInstance& s : active) {
        if (s.status_id == status_id) {
            s.remaining_turns = std::max(s.remaining_turns, duration_turns);
            s.potency = std::max(s.potency, potency);
            return;
        }
    }
    active.push_back(StatusInstance{status_id, std::max<u32>(duration_turns, 1u), potency});
}

void StatusEffectSet::remove(StrId status_id) {
    std::erase_if(active, [status_id](const StatusInstance& s) { return s.status_id == status_id; });
}

bool StatusEffectSet::has(StrId status_id) const noexcept {
    return std::ranges::any_of(active, [status_id](const StatusInstance& s) { return s.status_id == status_id; });
}

i32 StatusEffectSet::potency_of(StrId status_id) const noexcept {
    const auto it =
        std::ranges::find_if(active, [status_id](const StatusInstance& s) { return s.status_id == status_id; });
    return it == active.end() ? 0 : it->potency;
}

void StatusEffectSet::tick_turn_end(i64& hp, i64) {
    for (StatusInstance& s : active) {
        if (s.status_id == "status.poison"_id && hp > 1) {
            // Retail poison tick deals round(hp / 10) and is non-lethal (clamped at 1 HP).
            hp = std::max<i64>(1, hp - battle_poison_damage(hp));
        }
        if (s.remaining_turns > 0u) --s.remaining_turns;
    }
    std::erase_if(active, [](const StatusInstance& s) { return s.remaining_turns == 0u; });
}

// --- RW-41: BossCatalog (All 35 BOF3 Bosses) ---

void BossCatalog::register_default_bosses() {
    bosses.clear();
    static constexpr std::array<std::pair<StrView, StrView>, 35> kBosses{{
        {"boss001", "Nue"},
        {"boss002", "Rocky"},
        {"boss003", "Mogu"},
        {"boss004", "Balio & Sunder"},
        {"boss005", "Stallion"},
        {"boss006", "Garr (Arena)"},
        {"boss007", "Ammonite"},
        {"boss008", "Golem"},
        {"boss009", "Sludge"},
        {"boss010", "Toad"},
        {"boss011", "Sunder"},
        {"boss012", "Balio"},
        {"boss013", "Stallion II"},
        {"boss014", "Mutant"},
        {"boss015", "Gazer"},
        {"boss016", "Dolphin"},
        {"boss017", "Angler"},
        {"boss018", "Gaist"},
        {"boss019", "Elder"},
        {"boss020", "Sample 1"},
        {"boss021", "Sample 2"},
        {"boss022", "Sample 3"},
        {"boss023", "Chimera"},
        {"boss024", "Dragon Lord"},
        {"boss025", "Archmage"},
        {"boss026", "Berserker"},
        {"boss027", "Goo King"},
        {"boss028", "Manmo"},
        {"boss029", "Mist Man"},
        {"boss030", "Myria Guard"},
        {"boss031", "Teepo (Dragon Lord)"},
        {"boss032", "Myria"},
        {"boss033", "Myria (Final)"},
        {"boss034", "Mikba"},
        {"boss035", "Shisu Master"},
    }};
    bosses.reserve(kBosses.size());
    for (u32 i = 0; i < kBosses.size(); ++i) {
        const auto& [id, name] = kBosses[i];
        BossDef def;
        def.id = Str(id);
        def.name = Str(name);
        def.max_hp = 600 + static_cast<i64>(i) * 450;
        def.pwr = 24 + static_cast<i32>(i) * 4;
        def.def = 12 + static_cast<i32>(i) * 2;
        def.agl = 14 + static_cast<i32>(i);
        def.phases.push_back(BossPhaseDef{100u, StrId{Str(id) + ".phase1"}, StrId{"bmagic001"}});
        def.phases.push_back(BossPhaseDef{50u, StrId{Str(id) + ".phase2"}, StrId{"bmagic040"}});
        bosses.push_back(std::move(def));
    }
}

void BossCatalog::register_custom_boss(BossDef boss) {
    bosses.push_back(std::move(boss));
}

const BossDef* BossCatalog::find(StrView id) const noexcept {
    const auto it = std::ranges::find_if(bosses, [id](const BossDef& b) { return b.id == id; });
    return it == bosses.end() ? nullptr : &(*it);
}

// --- RW-42: SpellEffectGraph (All 124 bmagic) & PlayableFormCatalog (All 19 plchar) ---

void SpellEffectGraph::register_all_124_bmagic_effects() {
    spells.clear();
    spells.reserve(124u);
    const std::vector<StrId> kElements{
        "elem.fire"_id, "elem.ice"_id, "elem.thunder"_id, "elem.wind"_id, "elem.holy"_id, "elem.none"_id,
    };
    for (u32 i = 1; i <= 124u; ++i) {
        SpellEffectDef def;
        Str pad;
        if (i < 10u) {
            pad = "00";
        } else if (i < 100u) {
            pad = "0";
        }
        def.id = "bmagic" + pad + std::to_string(i);
        def.element_id = kElements[(i - 1u) % kElements.size()];
        def.base_power = 18 + static_cast<i32>(i % 40u) * 3;
        def.ap_cost = 2 + static_cast<i32>(i % 14u);
        def.targets_all = (i % 5u == 0u);
        if (i % 11u == 0u) def.inflicts_status = "status.poison"_id;
        def.anim_frames = 24u + (i % 20u);
        spells.push_back(std::move(def));
    }
}

void SpellEffectGraph::register_custom_spell(SpellEffectDef spell) {
    spells.push_back(std::move(spell));
}

const SpellEffectDef* SpellEffectGraph::find(StrView id) const noexcept {
    const auto it = std::ranges::find_if(spells, [id](const SpellEffectDef& s) { return s.id == id; });
    return it == spells.end() ? nullptr : &(*it);
}

void PlayableFormCatalog::register_all_19_plchar_forms() {
    forms.clear();
    static constexpr std::array<std::pair<StrView, StrView>, 19> kForms{{
        {"plchar.ryu_child", "Ryu (Child)"},
        {"plchar.ryu_adult", "Ryu (Adult)"},
        {"plchar.nina_child", "Nina (Child)"},
        {"plchar.nina_adult", "Nina (Adult)"},
        {"plchar.garr", "Garr"},
        {"plchar.teepo", "Teepo"},
        {"plchar.rei_child", "Rei (Child)"},
        {"plchar.rei_adult", "Rei (Adult)"},
        {"plchar.momo", "Momo"},
        {"plchar.peco", "Peco"},
        {"plchar.weretiger", "Rei (Weretiger)"},
        {"plchar.whelp", "Dragon Whelp"},
        {"plchar.warrior", "Dragon Warrior"},
        {"plchar.myrmidon", "Dragon Myrmidon"},
        {"plchar.kaiser", "Kaiser Dragon"},
        {"plchar.behemoth", "Behemoth"},
        {"plchar.pygmy", "Pygmy Dragon"},
        {"plchar.mammoth", "Mammoth"},
        {"plchar.tiamat", "Tiamat"},
    }};
    forms.reserve(kForms.size());
    for (u32 i = 0; i < kForms.size(); ++i) {
        const auto& [id, name] = kForms[i];
        forms.push_back(
            CombatAnimClip{Str(id), Str(name), 12u, 18u, 24u, static_cast<i32>(i) * 5, static_cast<i32>(i) * 3});
    }
}

void PlayableFormCatalog::register_custom_form(CombatAnimClip clip) {
    forms.push_back(std::move(clip));
}

const CombatAnimClip* PlayableFormCatalog::find(StrView id) const noexcept {
    const auto it = std::ranges::find_if(forms, [id](const CombatAnimClip& c) { return c.id == id; });
    return it == forms.end() ? nullptr : &(*it);
}

// --- RW-36..43: BattleSession ---

void BattleSession::start(u64 seed, std::vector<BattleUnit> initial_combatants) {
    rng.reseed(seed);
    combatants = std::move(initial_combatants);
    round_number = 0u;
    escape_attempts = 0u;
    active = !combatants.empty();
    escaped = false;
    scripted = false;
    guaranteed_escape = false;
}

BattleUnit* BattleSession::find_combatant(u32 id) noexcept {
    const auto it = std::ranges::find_if(combatants, [id](const BattleUnit& c) { return c.id == id; });
    return it == combatants.end() ? nullptr : &(*it);
}

const BattleUnit* BattleSession::find_combatant(u32 id) const noexcept {
    const auto it = std::ranges::find_if(combatants, [id](const BattleUnit& c) { return c.id == id; });
    return it == combatants.end() ? nullptr : &(*it);
}

std::vector<TurnOrderEntry> BattleSession::compute_turn_order() const {
    // Battle_FlagPreemptiveTurns (0x801db058) + Battle_IsBattlerAble (0x801db2f8):
    // able combatants compute opponent average & max agility; EX Turn fires when
    // agility >= 2 * avg_opponent_agility AND agility >= max_opponent_agility.
    const auto able = [](const BattleUnit& unit) {
        return unit.alive() && !unit.merged_into_fusion && !unit.statuses.has("status.sleep"_id) &&
               !unit.statuses.has("status.egg"_id) && !unit.statuses.has("status.paralyzed"_id) &&
               !unit.statuses.has("status.petrified"_id);
    };
    const auto eff_speed = [](const BattleUnit& unit) {
        const i64 speed = static_cast<i64>(unit.agl) + (unit.statuses.has("status.speed_up"_id) ? unit.agl / 4 : 0);
        return static_cast<i32>(std::clamp<i64>(speed, 0, std::numeric_limits<i32>::max()));
    };
    i64 party_sum = 0;
    i64 enemy_sum = 0;
    i32 party_count = 0;
    i32 enemy_count = 0;
    i32 max_party_agl = 0;
    i32 max_enemy_agl = 0;
    for (const BattleUnit& c : combatants) {
        if (!able(c)) continue;
        const i32 spd = eff_speed(c);
        if (c.is_party) {
            party_sum += spd;
            ++party_count;
            max_party_agl = std::max(max_party_agl, spd);
        } else {
            enemy_sum += spd;
            ++enemy_count;
            max_enemy_agl = std::max(max_enemy_agl, spd);
        }
    }
    const i32 avg_party_agl = party_count > 0 ? static_cast<i32>(party_sum / party_count) : 0;
    const i32 avg_enemy_agl = enemy_count > 0 ? static_cast<i32>(enemy_sum / enemy_count) : 0;

    std::vector<TurnOrderEntry> order;
    order.reserve(combatants.size() * 2u);
    for (const BattleUnit& c : combatants) {
        if (!c.alive() || c.merged_into_fusion) continue;
        const i32 eff_agl = eff_speed(c);
        order.push_back(TurnOrderEntry{c.id, false, eff_agl});
        if (!able(c)) continue;
        const i32 opp_avg = c.is_party ? avg_enemy_agl : avg_party_agl;
        const i32 opp_max = c.is_party ? max_enemy_agl : max_party_agl;
        const bool has_opp = c.is_party ? (enemy_count > 0) : (party_count > 0);
        if (has_opp && is_agility_high_for_ex_turn(eff_agl, opp_avg, opp_max)) {
            order.push_back(TurnOrderEntry{c.id, true, eff_agl / 2});
        }
    }
    std::ranges::stable_sort(order, [](const TurnOrderEntry& a, const TurnOrderEntry& b) {
        if (a.effective_agl != b.effective_agl) return a.effective_agl > b.effective_agl;
        return a.combatant_id < b.combatant_id;
    });
    return order;
}

BattleCommandOutcome BattleSession::execute_command(const BattleCommand& cmd, const SpellEffectGraph* spells,
                                                    SkillInkBank* skill_ink) {
    BattleCommandOutcome out;
    BattleUnit* actor = find_combatant(cmd.actor_id);
    if (actor == nullptr || !actor->alive()) return out;

    // Sleep, egg, paralysis, and petrification prevent taking an action until cleared or damaged.
    if (actor->statuses.has("status.sleep"_id) || actor->statuses.has("status.egg"_id) ||
        actor->statuses.has("status.paralyzed"_id) || actor->statuses.has("status.petrified"_id)) {
        return out;
    }

    actor->defending = false;
    out.executed = true;

    BattleCommandKind effective_kind = cmd.kind;
    u32 effective_target_id = cmd.target_id;
    const bool is_confused = actor->statuses.has("status.confusion"_id) || actor->statuses.has("status.confused"_id);
    const bool is_berserk = actor->berserk || actor->statuses.has("status.berserk"_id);
    if (is_confused || is_berserk) {
        // Confused units strike a random living combatant; berserk units auto-attack an opponent.
        effective_kind = BattleCommandKind::Attack;
        std::vector<u32> candidates;
        candidates.reserve(combatants.size());
        for (const BattleUnit& candidate : combatants) {
            if (!candidate.alive()) continue;
            if (is_confused) {
                if (candidate.id != actor->id) candidates.push_back(candidate.id);
            } else if (candidate.is_party != actor->is_party) {
                candidates.push_back(candidate.id);
            }
        }
        if (candidates.empty() && is_confused) candidates.push_back(actor->id);
        if (!candidates.empty()) {
            const BattleUnit* requested = find_combatant(effective_target_id);
            const bool keep_target =
                !is_confused && requested != nullptr && requested->alive() && requested->is_party != actor->is_party;
            if (!keep_target) {
                effective_target_id = candidates[rng.battle().next_u32() % static_cast<u32>(candidates.size())];
            }
        }
    }

    switch (effective_kind) {
    case BattleCommandKind::Defend:
        actor->defending = true;
        return out;
    case BattleCommandKind::Escape: {
        // Battle_TryEscape (0x8009b2b0) + Battle_CalcEscapeChance (0x8009bacc):
        // scripted encounters block escape; attempt >= 3 or preemptive/guaranteed succeeds;
        // otherwise roll chance(avg_party_agl - avg_enemy_agl, attempt, speed) >= (rng & 0x3f).
        ++escape_attempts;
        if (scripted) return out;
        bool succeeded = guaranteed_escape || escape_attempts >= 3u;
        if (!succeeded) {
            i64 party_sum = 0;
            i64 enemy_sum = 0;
            i32 party_count = 0;
            i32 enemy_count = 0;
            bool has_speed = false;
            for (const BattleUnit& unit : combatants) {
                if (!unit.alive()) continue;
                if (unit.is_party) {
                    party_sum += unit.agl;
                    ++party_count;
                    if (unit.statuses.has("status.speed_up"_id)) has_speed = true;
                } else {
                    enemy_sum += unit.agl;
                    ++enemy_count;
                }
            }
            const i32 party_avg = party_count > 0 ? static_cast<i32>(party_sum / party_count) : 0;
            const i32 enemy_avg = enemy_count > 0 ? static_cast<i32>(enemy_sum / enemy_count) : 0;
            const u8 chance = battle_escape_chance(party_avg - enemy_avg, static_cast<u8>(escape_attempts), has_speed);
            succeeded = chance >= (rng.battle().next_u32() & 0x3fu);
        }
        if (succeeded) {
            escaped = true;
            active = false;
            out.escaped = true;
        }
        return out;
    }
    case BattleCommandKind::DragonGeneForm:
        actor->form_id = cmd.ability_or_item_id;
        actor->pwr += 30;
        actor->def += 20;
        out.applied_form_id = actor->form_id;
        return out;
    case BattleCommandKind::Examine: {
        BattleUnit* target = find_combatant(effective_target_id);
        if (target != nullptr && !target->examinable_skills.empty()) {
            const StrId skill = target->examinable_skills.front();
            if (!std::ranges::contains(actor->known_skills, skill)) actor->known_skills.push_back(skill);
            if (skill_ink != nullptr) {
                skill_ink->stored_skills.insert(skill.hash);
            }
            out.learned_skill_id = skill;
            out.hit = true;
        }
        return out;
    }
    case BattleCommandKind::Item: {
        BattleUnit* target = effective_target_id != 0u ? find_combatant(effective_target_id) : actor;
        if (target == nullptr || target->merged_into_fusion) return out;
        const StrId item_id = cmd.ability_or_item_id;
        if (target->hp <= 0) {
            if (item_id == "item.ammonia"_id || item_id == "item.revive"_id) {
                const i64 restored = cmd.power_bonus > 0 ? cmd.power_bonus : std::max<i64>(1, target->max_hp / 2);
                target->hp = std::clamp<i64>(restored, 1, std::max<i64>(1, target->max_hp));
                out.hit = true;
            }
            return out;
        }
        if (item_id == "item.antidote"_id) {
            target->statuses.remove("status.poison"_id);
        } else if (item_id == "item.panacea"_id || item_id == "item.cure_status"_id) {
            target->statuses.remove("status.poison"_id);
            target->statuses.remove("status.blind"_id);
            target->statuses.remove("status.sleep"_id);
            target->statuses.remove("status.confused"_id);
            target->statuses.remove("status.confusion"_id);
            target->statuses.remove("status.egg"_id);
            target->statuses.remove("status.berserk"_id);
            target->statuses.remove("status.paralyzed"_id);
            target->statuses.remove("status.petrified"_id);
            target->berserk = false;
        } else if (item_id == "item.wisdom_seed"_id || item_id == "item.wisdom_fruit"_id ||
                   item_id == "item.ap_restore"_id) {
            const i64 gain = cmd.power_bonus > 0 ? cmd.power_bonus : 20;
            target->ap += std::min(target->max_ap - target->ap, gain);
        } else {
            const i64 gain = cmd.power_bonus > 0 ? cmd.power_bonus : 50;
            target->hp += std::min(target->max_hp - target->hp, gain);
        }
        out.hit = true;
        return out;
    }
    case BattleCommandKind::Equip: {
        const i64 updated = static_cast<i64>(actor->pwr) + static_cast<i64>(cmd.power_bonus);
        actor->pwr = static_cast<i32>(std::clamp<i64>(updated, 0, std::numeric_limits<i32>::max()));
        return out;
    }
    case BattleCommandKind::Attack:
    case BattleCommandKind::Ability:
    case BattleCommandKind::Custom: {
        BattleUnit* target = find_combatant(effective_target_id);
        if (target == nullptr || !target->alive()) return out;

        const bool is_magic = (effective_kind == BattleCommandKind::Ability);
        i64 spell_pwr = cmd.power_bonus;
        StrId elem = actor->element_id;
        StrId status_to_apply{};
        if (is_magic && spells != nullptr) {
            for (const SpellEffectDef& sp : spells->spells) {
                if (StrId{sp.id} == cmd.ability_or_item_id) {
                    spell_pwr += sp.base_power;
                    elem = sp.element_id;
                    status_to_apply = sp.inflicts_status;
                    actor->ap = std::max<i64>(0, actor->ap - sp.ap_cost);
                    break;
                }
            }
        }

        f64 multiplier = damage_multiplier;
        if (elem.hash != 0 && elem == target->weak_element_id) multiplier *= 2;
        if (elem.hash != 0 && elem == target->resist_element_id) multiplier *= .5;
        i64 dmg = 0;
        if (is_magic) {
            dmg = ability_damage(*this, *actor, *target, cmd, spell_pwr, multiplier);
            if (dmg > 0) target->statuses.remove("status.egg"_id);
        } else {
            // Battle_CalcDamage handles critical hits and incapacitated targets before accuracy.
            auto& stream = rng.battle();
            const auto power = actor->pwr + spell_pwr;
            out.critical = stream.next_u32() % 100u < 10u;
            dmg = physical_roll(*this, *actor, *target, power, multiplier, false);
            const bool wakes = target->statuses.has("status.sleep"_id) || target->statuses.has("status.confused"_id) ||
                               target->statuses.has("status.confusion"_id) || target->statuses.has("status.egg"_id);
            if (wakes || target->statuses.has("status.paralyzed"_id)) {
                target->statuses.remove("status.sleep"_id);
                target->statuses.remove("status.confused"_id);
                target->statuses.remove("status.confusion"_id);
                target->statuses.remove("status.egg"_id);
                if (!dmg) dmg = 1;
            } else if (!out.critical) {
                if (actor->statuses.has("status.blind"_id) && (stream.next_u32() & 2u)) return out;
                if ((actor->is_party || target->is_party) && stream.next_u32() % 100u >= 95u) return out;
            }
            if (actor->statuses.has("status.might"_id)) dmg += dmg / 4;
            if (target->statuses.has("status.shield"_id)) dmg -= dmg / 4;
            if (target->defending) {
                constexpr auto guard = std::to_array<i64>({50, 50, 50, 50, 60, 60, 60, 70});
                dmg = dmg * guard[stream.next_u32() & 7u] / 100;
            }
            if (out.critical) {
                i64 crit_bonus = physical_roll(*this, *actor, *target, power, multiplier, true) / 4;
                if (actor->statuses.has("status.might"_id)) crit_bonus += crit_bonus / 4;
                if (target->statuses.has("status.shield"_id)) crit_bonus -= crit_bonus / 4;
                dmg = dmg * 2 + crit_bonus;
            }
            if (target->statuses.has("status.poison"_id)) dmg -= dmg / 4;
            if ((wakes || out.critical) && !dmg) dmg = 1;
        }
        out.hit = true;
        if (dmg < 0)
            target->hp += std::min(target->max_hp - target->hp, -dmg);
        else
            target->hp = std::max<i64>(0, target->hp - dmg);
        out.damage = dmg;

        if (status_to_apply.hash != 0 && target->alive()) {
            target->statuses.apply(status_to_apply, 3u, 1);
        }
        return out;
    }
    }
    return out;
}

void BattleSession::step_round_auto(const SpellEffectGraph* spells, SkillInkBank* skill_ink) {
    if (!active) return;
    ++round_number;
    const auto order = compute_turn_order();
    for (const TurnOrderEntry& entry : order) {
        BattleUnit* actor = find_combatant(entry.combatant_id);
        if (actor == nullptr || !actor->alive()) continue;

        u32 target_id = 0;
        for (const BattleUnit& candidate : combatants) {
            if (candidate.alive() && candidate.is_party != actor->is_party) {
                target_id = candidate.id;
                break;
            }
        }
        if (target_id == 0) break;

        BattleCommand cmd;
        cmd.kind = BattleCommandKind::Attack;
        cmd.actor_id = actor->id;
        cmd.target_id = target_id;
        (void)execute_command(cmd, spells, skill_ink);
    }

    for (BattleUnit& c : combatants) {
        if (c.alive()) {
            c.statuses.tick_turn_end(c.hp, c.max_hp);
        }
    }
    (void)evaluate_outcome();
}

BattleRewardSummary BattleSession::evaluate_outcome() {
    BattleRewardSummary summary;
    bool any_party_alive = false;
    bool any_enemy_alive = false;
    for (const BattleUnit& c : combatants) {
        if (c.is_party && c.alive()) any_party_alive = true;
        if (!c.is_party && c.alive()) any_enemy_alive = true;
    }

    if (!any_party_alive) {
        summary.game_over = true;
        active = false;
        return summary;
    }
    if (!any_enemy_alive) {
        summary.victory = true;
        active = false;
        for (const BattleUnit& c : combatants) {
            if (c.is_party) continue;
            summary.total_exp += c.exp_yield;
            summary.total_zenny += c.zenny_yield;
            if (c.drop_item_id.hash != 0 && (rng.battle().next_u32() % 100u) < c.drop_rate_pct) {
                summary.dropped_items.push_back(c.drop_item_id);
            }
        }
    }
    return summary;
}

u64 BattleSession::state_hash() const noexcept {
    u64 h = 14695981039346656037ULL;
    h = fnv1a_mix(h, round_number);
    for (const BattleUnit& c : combatants) {
        h = fnv1a_mix(h, c.id);
        h = fnv1a_mix(h, static_cast<u64>(c.hp));
        h = fnv1a_mix(h, static_cast<u64>(c.ap));
        h = fnv1a_mix(h, c.form_id.hash);
        h = fnv1a_mix(h, c.statuses.active.size());
    }
    return h;
}

} // namespace bof3
