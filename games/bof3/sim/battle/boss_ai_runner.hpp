#pragma once

// 100% data-driven and Luau-scriptable Boss AI and Enemy Reaction Script runner.
// Executes all 35 authentic boss encounters and every retail EnemyReactionRule
// directly from Plane 1 PrototypeCatalog + bof3::sim_rules + sim::LuauHost
// (rules.* / events.*) with zero per-boss C++ hacks.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <span>
#include <vector>

namespace bof3::sim_battle {

inline constexpr usize kAuthenticBossEncounterCount = 35u;

// Pure data descriptor for each of the 35 authentic boss encounters.
struct AuthenticBossDescriptor {
    u16 encounter_id = 0u;
    u16 home_area_id = 0u;
    u8 options = 0u;
    u8 scroll_dir = 0u;
    u8 enemy_group = 0u;
    u8 boss_slot = 0u;
    StrView slug{};
};

// Canonical sorted table of all 35 authentic retail boss encounters matching s_BattleEncounters 1:1.
inline constexpr std::array<AuthenticBossDescriptor, kAuthenticBossEncounterCount> kAuthenticBossEncounters{{
    {1u, 24u, 0x4Fu, 0x01u, 0x04u, 0x04u, "gary_mogu"},
    {2u, 23u, 0x0Du, 0x03u, 0x07u, 0x01u, "nue_mount_glaus"},
    {4u, 24u, 0x45u, 0x00u, 0x07u, 0x02u, "miner_engineer"},
    {7u, 2u, 0x87u, 0x00u, 0x07u, 0x03u, "worker_operator"},
    {8u, 27u, 0x05u, 0x02u, 0x07u, 0x05u, "torast"},
    {12u, 28u, 0x05u, 0x02u, 0x07u, 0x06u, "amalgam"},
    {13u, 11u, 0x8Fu, 0x00u, 0x07u, 0x07u, "balio_sunder_capture"},
    {14u, 26u, 0x07u, 0x03u, 0x07u, 0x08u, "rocky"},
    {15u, 26u, 0x05u, 0x00u, 0x06u, 0x09u, "pooch"},
    {17u, 52u, 0x27u, 0x03u, 0x07u, 0x0Au, "mutant"},
    {18u, 79u, 0x87u, 0x02u, 0x07u, 0x0Bu, "contest_claw"},
    {21u, 81u, 0x07u, 0x02u, 0x07u, 0x0Eu, "contest_emitai"},
    {22u, 80u, 0xC7u, 0x02u, 0x07u, 0x0Fu, "contest_garr"},
    {23u, 67u, 0x07u, 0x03u, 0x07u, 0x10u, "bully"},
    {24u, 67u, 0x07u, 0x03u, 0x06u, 0x11u, "stallion"},
    {25u, 92u, 0x47u, 0x03u, 0x07u, 0x12u, "beyd_training_1"},
    {28u, 77u, 0x05u, 0x02u, 0x07u, 0x14u, "gazer"},
    {29u, 175u, 0x05u, 0x01u, 0x07u, 0x15u, "dolphin"},
    {30u, 103u, 0x05u, 0x03u, 0x07u, 0x16u, "gisshan"},
    {31u, 85u, 0x67u, 0x01u, 0x07u, 0x17u, "garr_angel_tower"},
    {32u, 108u, 0x27u, 0x02u, 0x07u, 0x18u, "dragon_zombie"},
    {33u, 35u, 0x05u, 0x02u, 0x07u, 0x19u, "weretiger"},
    {34u, 43u, 0x27u, 0x02u, 0x07u, 0x1Au, "mikba"},
    {35u, 120u, 0x27u, 0x02u, 0x07u, 0x1Bu, "gaist"},
    {36u, 75u, 0x07u, 0x02u, 0x07u, 0x1Cu, "angler"},
    {37u, 144u, 0x07u, 0x02u, 0x07u, 0x1Du, "elder"},
    {38u, 134u, 0x05u, 0x02u, 0x07u, 0x1Eu, "ammonite"},
    {40u, 159u, 0x05u, 0x03u, 0x07u, 0x1Fu, "sample_2"},
    {42u, 161u, 0x05u, 0x03u, 0x07u, 0x26u, "sample_4"},
    {49u, 196u, 0x07u, 0x02u, 0x07u, 0x20u, "manmo"},
    {50u, 197u, 0x05u, 0x02u, 0x07u, 0x21u, "chimera"},
    {51u, 142u, 0x07u, 0x02u, 0x07u, 0x22u, "arwan"},
    {52u, 172u, 0x27u, 0x02u, 0x07u, 0x23u, "dragon_lord"},
    {54u, 119u, 0x07u, 0x02u, 0x06u, 0x24u, "shroom"},
    {55u, 198u, 0x27u, 0x02u, 0x07u, 0x25u, "myria"},
}};

[[nodiscard]] const AuthenticBossDescriptor* FindAuthenticBoss(u32 encounter_id) noexcept;

// Retail reaction trigger condition codes (BattleEventTrigger).
enum class ReactionCondition : u8 {
    HitFire = 0u,
    HitFrost = 1u,
    HitElectric = 2u,
    HitEarth = 3u,
    HitWind = 4u,
    HitHoly = 5u,
    HitPsionic = 6u,
    HitDeath = 7u,
    HitStatus = 8u,
    HitByAbility = 9u,
    HitByAttack = 10u,
    HpQuarter = 11u,
    HpHalf = 12u,
    ApFifth = 13u,
    EnemyLowHp = 14u,
    EnemyDown = 15u,
    LastEnemy = 16u,
    HpOverHalf = 17u,
    ApOverHalf = 18u,
    Round2 = 19u,
    Round10 = 20u,
    Outleveled = 21u,
    Blinded = 22u,
    Poisoned = 23u,
    NothingToSteal = 24u,
    EvenRound = 25u,
    OddRound = 26u,
    ThirdRound = 27u,
    NotThirdRound = 28u,
    OneMemberLeft = 29u,
    NotOneMemberLeft = 30u,
    NoEnemyDown = 31u,
    NotLastEnemy = 32u,
    RepeatHitFire = 33u,
    RepeatHitFrost = 34u,
    RepeatHitElectric = 35u,
    RepeatHitByAttack = 36u,
    LethalHit = 37u,
    OthersTriggered = 38u,
    BattleFlagOne = 39u,
    None = 99u,
};

// Retail reaction effect codes (BattleEventEffect).
enum class ReactionEffect : u8 {
    AiOnly = 0u,
    SetActionFlags = 1u,
    SetStatus = 2u,
    ScaleStats = 3u,
    SetResistances = 4u,
    SetItemRates = 5u,
    ScaleRewards = 6u,
    SetBattleFlag = 7u,
};

struct HitEventContext {
    BattleCommandType action_type = BattleCommandType::None;
    u32 attacker_slot = 0u;
    u32 ability_id = 0u;
    u16 element_mask = 0u;
    i64 hp_change = 0;
};

enum class BossEndingExit : u8 {
    InProgress = 0u,
    Victory = 1u,
    GameOver = 2u,
    ScriptedContinue = 3u,
    Escaped = 4u,
};

struct BossEndingSummary {
    BossEndingExit exit = BossEndingExit::InProgress;
    u32 encounter_id = 0u;
    u8 options = 0u;
    u8 script_var0 = 0u;
    bool allow_story_continue_on_defeat = false;
};

struct EnemyAiDecision {
    BattleAction action{};
    u8 raw_ai_slot = 0u;
    u8 raw_target_selector = 0xFFu;
};

// Builds a Combatant from a Plane 1 EnemyPrototype record.
[[nodiscard]] Combatant BuildEnemyFromPrototype(const data::EnemyPrototype& proto, u32 slot);

// Resolves all enemies for a boss encounter from a compiled Plane 1 PrototypeCatalog.
// Falls back cleanly to matching area/formation boss prototypes when present.
[[nodiscard]] std::vector<Combatant>
BuildBossFormationFromCatalog(u32 encounter_id, const data::PrototypeCatalog& catalog, u32 first_enemy_slot = 3u);

class BossAiRunner {
public:
    BossAiRunner(const data::PrototypeCatalog* catalog = nullptr, const sim_rules::RuleEngine* rules = nullptr,
                 sim::EventBus* event_bus = nullptr, sim::LuauHost* luau = nullptr) noexcept;

    void SetCatalog(const data::PrototypeCatalog* catalog) noexcept { m_catalog = catalog; }
    void SetRuleEngine(const sim_rules::RuleEngine* rules) noexcept { m_rules = rules; }
    void SetEventBus(sim::EventBus* event_bus) noexcept { m_event_bus = event_bus; }
    void SetLuauHost(sim::LuauHost* luau) noexcept { m_luau = luau; }

    // Exact retail Battle_ChooseEnemyAction + Battle_PickEnemyTarget + Luau rules.* overrides.
    [[nodiscard]] EnemyAiDecision ChooseEnemyAction(BattleState& state, u32 enemy_slot) const;

    // Exact retail Battle_TriggerEnemyEvents (hit-triggered reaction packets).
    [[nodiscard]] u32 EvaluateHitReactions(BattleState& state, u32 enemy_slot, const HitEventContext& hit) const;

    // Exact retail Battle_RunEnemyEvents (round/state-triggered reaction packets + boss phase tracking).
    [[nodiscard]] u32 EvaluateRoundReactions(BattleState& state) const;

    // Exact retail Battle_ApplyEnemyEvent + Battle_ScaleEnemyStat.
    void ApplyReaction(BattleState& state, Combatant& enemy, u32 rule_index, const EnemyReactionRule& rule) const;

    // Evaluates data-driven ending decision for a finished boss encounter from AuthenticBossDescriptor::options.
    [[nodiscard]] BossEndingSummary EvaluateBossEnding(const BattleState& state,
                                                       u8 current_script_var0 = 0u) const noexcept;

    // Exact retail formation-weighted party targeting helper.
    [[nodiscard]] u32 PickFormationTarget(const BattleState& state, sim_rules::DeterministicRng& rng) const noexcept;

private:
    [[nodiscard]] u8 PickEnemyTargetSelector(const BattleState& state, const Combatant& enemy,
                                             BattleCommandType action_type, u32 skill_id,
                                             sim_rules::DeterministicRng& rng) const noexcept;
    [[nodiscard]] u8 PickLowestHpEnemySlot(const BattleState& state) const noexcept;
    [[nodiscard]] u8 PickWeakestPartySlot(const BattleState& state) const noexcept;
    [[nodiscard]] u8 PickRandomOtherEnemySlot(const BattleState& state, u32 excluded_slot,
                                              sim_rules::DeterministicRng& rng) const noexcept;
    [[nodiscard]] bool CheckInfluenceTarget(const BattleState& state, const Combatant& actor,
                                            BattleCommandType action_type, u32 skill_id,
                                            u8& out_selector) const noexcept;
    [[nodiscard]] u8 AbilityTargetingFlags(u32 ability_id) const noexcept;

    const data::PrototypeCatalog* m_catalog = nullptr;
    const sim_rules::RuleEngine* m_rules = nullptr;
    sim::EventBus* m_event_bus = nullptr;
    sim::LuauHost* m_luau = nullptr;
};

} // namespace bof3::sim_battle
