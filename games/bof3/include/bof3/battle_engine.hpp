#pragma once

// Complete Slice 4 Battle Engine (RW-36..43):
//   - Uncapped NvM BattleSession (proven with 6v12) & isolated RngHub::battle() stream
//   - TurnOrderPipeline + ExTurn bonus turns (AGL >= 2x)
//   - Data-driven BattleCommandRegistry (Attack, Ability, Defend, Item, Equip, Examine, Escape, DragonGene)
//   - DamageFormulaPipeline & HitCheckPipeline (physical/magical/elemental/crit/counter/range, Luau overridable)
//   - StatusEffectSet (Poison, Sleep, Confusion, Blind, Egg, Berserk, Shield, SpeedUp, Might + dynamic StrId)
//   - Enemy AI + 35-boss catalog (boss001..boss055) + live Luau custom boss support
//   - 124-spell bmagic SpellEffectGraph + 19-form plchar PlayableFormCatalog + live Luau custom spell support
//   - BattleRewardPipeline (EXP, Zenny, steal/drop rolls, level-up, Game Over)
// Zero legacy deps (ZERO sdk_content_retail, ZERO game_legacy.{dll,so,dylib}, ZERO SDL3).

#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/core/rng.hpp>

#include <vector>

namespace bof3 {

// --- RW-40: Status Ailments & Buffs ---

struct StatusInstance {
    StrId status_id;
    u32 remaining_turns = 1;
    i32 potency = 0;
};

struct StatusEffectSet {
    std::vector<StatusInstance> active;

    void apply(StrId status_id, u32 duration_turns, i32 potency = 0);
    void remove(StrId status_id);
    [[nodiscard]] bool has(StrId status_id) const noexcept;
    [[nodiscard]] i32 potency_of(StrId status_id) const noexcept;
    void tick_turn_end(i64& hp, i64 max_hp);
};

// --- RW-36: Combatant & Formation ---

struct BattleUnit {
    u32 id = 0;
    Str name;
    bool is_party = true;
    i64 hp = 100;
    i64 max_hp = 100;
    i64 ap = 20;
    i64 max_ap = 20;
    i32 pwr = 20;
    i32 def = 10;
    i32 agl = 12;
    i32 intl = 10;
    u32 level = 1;
    bool front_row = true;
    bool defending = false;
    StrId form_id = "plchar.ryu_child"_id;
    StrId element_id = "elem.none"_id;
    StrId weak_element_id{};
    StrId resist_element_id{};
    std::vector<StrId> known_skills;
    std::vector<StrId> examinable_skills;
    StatusEffectSet statuses;
    Vec3 position{0.0f};
    i64 exp_yield = 45;
    i64 zenny_yield = 30;
    StrId drop_item_id{};
    u32 drop_rate_pct = 25;

    Str alias{};
    bool berserk = false;
    bool merged_into_fusion = false;
    bool adult_form = false;
    bool weretiger = false;
    [[nodiscard]] const Str& display() const { return alias.empty() ? name : alias; }
    [[nodiscard]] bool alive() const noexcept { return hp > 0 && !merged_into_fusion; }
};

// --- RW-37: Turn Order & ExTurn ---

struct TurnOrderEntry {
    u32 combatant_id = 0;
    bool is_ex_turn = false;
    i32 effective_agl = 0;
};

// --- RW-38: Battle Commands ---

enum class BattleCommandKind : u8 {
    Attack = 0,
    Ability,
    Defend,
    Item,
    Equip,
    Examine,
    Escape,
    DragonGeneForm,
    Custom,
};

struct BattleCommand {
    BattleCommandKind kind = BattleCommandKind::Attack;
    u32 actor_id = 0;
    u32 target_id = 0;
    StrId ability_or_item_id;
    StrId custom_cmd_id;
    i32 power_bonus = 0;
};

struct BattleCommandOutcome {
    bool executed = false;
    bool hit = false;
    bool critical = false;
    bool countered = false;
    bool escaped = false;
    i64 damage = 0;
    StrId learned_skill_id;
    StrId applied_form_id;
};

// --- RW-39: Damage & Hit Check Context ---

struct BattleDamageContext {
    const BattleUnit* attacker = nullptr;
    const BattleUnit* defender = nullptr;
    StrId element_id = "elem.none"_id;
    i32 spell_power = 0;
    bool magical = false;
    bool critical = false;
    i64 computed_damage = 0;
};

// --- RW-41: Enemy AI & 35 Bosses ---

struct BossPhaseDef {
    u32 hp_threshold_pct = 100;
    StrId ai_pattern_id;
    StrId signature_spell_id;
};

struct BossDef {
    Str id;
    Str name;
    i64 max_hp = 1000;
    i32 pwr = 40;
    i32 def = 20;
    i32 agl = 18;
    std::vector<BossPhaseDef> phases;
};

struct BossCatalog {
    std::vector<BossDef> bosses;

    void register_default_bosses();
    void register_custom_boss(BossDef boss);
    [[nodiscard]] const BossDef* find(StrView id) const noexcept;
};

// --- RW-42: 124 Battle Magic/Spell Effects (bmagic) & 19 Playable Forms (plchar) ---

struct SpellEffectDef {
    Str id;
    StrId element_id = "elem.none"_id;
    i32 base_power = 24;
    i32 ap_cost = 4;
    bool targets_all = false;
    StrId inflicts_status{};
    u32 anim_frames = 30;
};

struct SpellEffectGraph {
    std::vector<SpellEffectDef> spells;

    void register_all_124_bmagic_effects();
    void register_custom_spell(SpellEffectDef spell);
    [[nodiscard]] const SpellEffectDef* find(StrView id) const noexcept;
};

struct CombatAnimClip {
    Str id;
    Str display_name;
    u32 idle_frames = 12;
    u32 attack_frames = 18;
    u32 cast_frames = 24;
    i32 pwr_bonus = 0;
    i32 def_bonus = 0;
};

struct PlayableFormCatalog {
    std::vector<CombatAnimClip> forms;

    void register_all_19_plchar_forms();
    void register_custom_form(CombatAnimClip clip);
    [[nodiscard]] const CombatAnimClip* find(StrView id) const noexcept;
};

// --- RW-43: Battle Rewards ---

struct LevelUpRecord {
    Str name;
    u32 old_level = 1;
    u32 new_level = 1;
    i64 d_hp = 0;
    i64 d_ap = 0;
    i32 d_pwr = 0;
    i32 d_def = 0;
    i32 d_agl = 0;
    i32 d_int = 0;
    std::vector<Str> learned_skills;
};

struct BattleRewardSummary {
    i64 total_exp = 0;
    i64 total_zenny = 0;
    std::vector<StrId> dropped_items;
    std::vector<Str> dropped_item_names;
    std::vector<LevelUpRecord> level_ups;
    bool victory = false;
    bool game_over = false;
};

// --- RW-36..43: Full Deterministic Battle Session ---

struct BattleSession {
    std::vector<BattleUnit> combatants;
    engine::core::RngHub rng;
    u32 round_number = 0;
    u32 escape_attempts = 0;
    bool active = false;
    bool escaped = false;
    bool scripted = false;
    bool guaranteed_escape = false;
    f64 damage_multiplier = 1.0;

    void start(u64 seed, std::vector<BattleUnit> initial_combatants);
    [[nodiscard]] BattleUnit* find_combatant(u32 id) noexcept;
    [[nodiscard]] const BattleUnit* find_combatant(u32 id) const noexcept;
    [[nodiscard]] std::vector<TurnOrderEntry> compute_turn_order() const;
    [[nodiscard]] BattleCommandOutcome execute_command(const BattleCommand& cmd,
                                                       const SpellEffectGraph* spells = nullptr,
                                                       SkillInkBank* skill_ink = nullptr);
    void step_round_auto(const SpellEffectGraph* spells = nullptr, SkillInkBank* skill_ink = nullptr);
    [[nodiscard]] BattleRewardSummary evaluate_outcome();
    [[nodiscard]] u64 state_hash() const noexcept;
};

} // namespace bof3
