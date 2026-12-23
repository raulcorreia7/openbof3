#include "boss_ai.hpp"

#include <algorithm>

namespace bof3 {
namespace {

constexpr u8 kEventFlagDefend = 1u << 0;
constexpr u8 kEventFlagEscape = 1u << 1;
constexpr u8 kEventFlagAbility = 1u << 2;
constexpr u32 kRetailEventAbilityBit = 1u << 5;
constexpr u32 kRetailEventEscapeBit = 1u << 6;
constexpr u32 kRetailEventDefendBit = 1u << 7;
constexpr u16 kAbilityFlagLearnable = 0x200u;
constexpr u32 kActionSlotMaxIndex = 3u;
constexpr u32 kActionSlotMask = 0x03u;
constexpr u32 kEveryNTurnsPeriod = 3u;
constexpr f64 kReactionHp75 = 0.75;
constexpr f64 kReactionHp50 = 0.50;
constexpr f64 kReactionHp25 = 0.25;
constexpr u32 kAbilityDiffShift = 4u;
constexpr usize kAbilityDiffMaxIdx = 7u;
constexpr usize kPecoLearnOddsOffset = 8u;

// Verified byte-for-byte against bof3-decomp origin/enhanced:src/overlays/battle/battle/15/battle_enemy_roster.c.
constexpr std::array<u8, kEnemyTacticsPatternCount> kActionSlots{{
    0x00u, 0x55u, 0xAAu, 0xFFu, 0x40u, 0x80u, 0xC0u, 0x15u, 0x95u, 0xD5u, 0x2Au, 0x6Au,
    0xEAu, 0x3Fu, 0x7Fu, 0xBFu, 0x50u, 0xA0u, 0xF0u, 0xA5u, 0xF5u, 0xFAu, 0x90u, 0xD0u,
    0xE0u, 0x45u, 0xC5u, 0xE5u, 0x4Au, 0xCAu, 0xDAu, 0x4Fu, 0x8Fu, 0x9Fu, 0xE4u,
}};

// Verified byte-for-byte against bof3-decomp origin/enhanced:src/overlays/battle/battle/03/battle_data.c.
constexpr usize kPartialFormationCount = 3u;
constexpr usize kPartialPartyWidth = 2u;
constexpr usize kFullFormationCount = 6u;
constexpr std::array<std::array<u8, kPartialPartyWidth>, kPartialFormationCount> kPartialPartyTargetWeights{{
    {9u, 7u},
    {12u, 4u},
    {8u, 8u},
}};
constexpr std::array<std::array<u8, kDefaultFormationPartyWidth>, kFullFormationCount> kFullPartyTargetWeights{{
    {6u, 6u, 4u},  // Normal
    {10u, 3u, 3u}, // Attack
    {6u, 5u, 5u},  // Defense
    {8u, 5u, 3u},  // Chain
    {6u, 6u, 4u},  // Magic
    {8u, 5u, 3u},  // Refuge
}};

// Verified byte-for-byte against g_BattleLearnOdds in src/overlays/battle/battle/15/battle_actor_effects.c.
constexpr std::array<u8, kBattleLearnOddsCount> kLearnOdds{{
    1u,
    2u,
    4u,
    8u,
    12u,
    16u,
    24u,
    48u,
    1u,
    2u,
    3u,
    6u,
    8u,
    12u,
    18u,
    36u,
}};

struct BossSeed {
    u32 overlay_id = 0u;
    StrView overlay_name{};
    bool phases = true;
    bool signature = true;
};

// All 35 boss overlay IDs verified from bof3-decomp origin/enhanced:src/overlays/boss/bossNNN/.
// Display names, stats, skills, tactics, and reactions come from FieldMap::units / GameContent::abilities.
constexpr std::array<BossSeed, kBossDescriptorCount> kBossSeeds{{
    {1u, "boss001", true, false},   {2u, "boss002", true, true},    {4u, "boss004", true, true},
    {7u, "boss007", true, false},   {8u, "boss008", false, false},  {12u, "boss012", true, true},
    {13u, "boss013", true, true},   {14u, "boss014", true, true},   {15u, "boss015", false, false},
    {17u, "boss017", true, true},   {18u, "boss018", true, true},   {21u, "boss021", true, true},
    {22u, "boss022", true, true},   {23u, "boss023", false, false}, {24u, "boss024", true, true},
    {25u, "boss025", false, false}, {28u, "boss028", true, true},   {29u, "boss029", true, true},
    {30u, "boss030", true, true},   {31u, "boss031", true, true},   {32u, "boss032", true, true},
    {33u, "boss033", true, true},   {34u, "boss034", true, true},   {35u, "boss035", true, true},
    {36u, "boss036", true, true},   {37u, "boss037", true, true},   {38u, "boss038", true, true},
    {40u, "boss040", true, true},   {42u, "boss042", true, true},   {49u, "boss049", true, true},
    {50u, "boss050", true, true},   {51u, "boss051", true, true},   {52u, "boss052", true, true},
    {54u, "boss054", true, true},   {55u, "boss055", true, true},
}};

std::array<BossDescriptor, kBossDescriptorCount> BuildBossTable() noexcept {
    std::array<BossDescriptor, kBossDescriptorCount> out{};
    for (usize i = 0u; i < kBossDescriptorCount; ++i) {
        const BossSeed& seed = kBossSeeds[i];
        BossDescriptor d{};
        d.overlay_id = seed.overlay_id;
        d.encounter_id = seed.overlay_id;
        d.overlay_name = seed.overlay_name;
        d.enemy_spec = BossRules::EnemySpec(seed.overlay_id);
        d.encounter_spec = BossRules::EncounterSpec(seed.overlay_id);
        d.has_phase_transitions = seed.phases || d.enemy_spec.own_mode;
        d.has_signature_skill = seed.signature || d.enemy_spec.parameterized;
        d.observes_allowed = false;
        out[i] = d;
    }
    return out;
}

[[nodiscard]] bool ReactionConditionMatches(u32 condition, f64 hp_ratio, u32 turn_number, bool hit_by_magic,
                                            bool hit_by_physical, bool ally_fainted) noexcept {
    switch (static_cast<EnemyReactionTrigger>(condition)) {
    case EnemyReactionTrigger::HpBelow75:
        return hp_ratio < kReactionHp75;
    case EnemyReactionTrigger::HpBelow50:
        return hp_ratio < kReactionHp50;
    case EnemyReactionTrigger::HpBelow25:
        return hp_ratio < kReactionHp25;
    case EnemyReactionTrigger::EveryNTurns:
        return turn_number > 0u && (turn_number % kEveryNTurnsPeriod) == 0u;
    case EnemyReactionTrigger::HitByMagic:
        return hit_by_magic;
    case EnemyReactionTrigger::HitByPhysical:
        return hit_by_physical;
    case EnemyReactionTrigger::AllyFainted:
        return ally_fainted;
    case EnemyReactionTrigger::None:
        return false;
    }
    return false;
}

[[nodiscard]] i32 PickWeightedSlot(Span<const u8> weights, Span<const bool> alive,
                                   sim::DeterministicRng& rng) noexcept {
    u32 total = 0u;
    for (usize i = 0u; i < weights.size() && i < alive.size(); ++i) {
        if (alive[i]) total += weights[i];
    }
    if (total == 0u) return -1;
    const auto pick = static_cast<u32>(rng.Range(0u, static_cast<u64>(total - 1u)));
    u32 running = 0u;
    for (usize i = 0u; i < weights.size() && i < alive.size(); ++i) {
        if (!alive[i]) continue;
        running += weights[i];
        if (pick < running) return static_cast<i32>(i);
    }
    return 0;
}

} // namespace

BossAi::BossAi() : m_bosses(BuildBossTable()) {}

const BossDescriptor* BossAi::FindBoss(u32 overlay_id) const noexcept {
    const auto* const it =
        std::ranges::find_if(m_bosses, [overlay_id](const BossDescriptor& b) { return b.overlay_id == overlay_id; });
    return it != m_bosses.end() ? it : nullptr;
}

const BossDescriptor* BossAi::FindByEncounter(u32 encounter_id) const noexcept {
    const auto* const it = std::ranges::find_if(
        m_bosses, [encounter_id](const BossDescriptor& b) { return b.encounter_id == encounter_id; });
    return it != m_bosses.end() ? it : nullptr;
}

u8 BossAi::DecodeEnemyEventFlags(u32 action_flags) noexcept {
    u8 flags = 0u;
    if ((action_flags & kRetailEventDefendBit) != 0u) flags = static_cast<u8>(flags | kEventFlagDefend);
    if ((action_flags & kRetailEventEscapeBit) != 0u) flags = static_cast<u8>(flags | kEventFlagEscape);
    if ((action_flags & kRetailEventAbilityBit) != 0u) flags = static_cast<u8>(flags | kEventFlagAbility);
    return flags;
}

i32 BossAi::PickFormationTarget(u8 formation_id, u8 party_count, Span<const bool> slot_alive,
                                sim::DeterministicRng& rng) noexcept {
    if (slot_alive.empty()) return -1;
    if (party_count <= 1u) return slot_alive[0] ? 0 : -1;
    if (party_count == 2u) {
        const usize row = std::min<usize>(formation_id, kPartialPartyTargetWeights.size() - 1u);
        return PickWeightedSlot(kPartialPartyTargetWeights[row], slot_alive, rng);
    }
    const usize row = std::min<usize>(formation_id, kFullPartyTargetWeights.size() - 1u);
    return PickWeightedSlot(kFullPartyTargetWeights[row], slot_alive, rng);
}

EnemyActionDecision BossAi::ChooseAction(const EnemyTacticsContext& ctx, sim::DeterministicRng& rng) noexcept {
    EnemyActionDecision out{};
    out.target_party_slot = PickFormationTarget(ctx.formation_id, ctx.living_party_count, ctx.party_slot_alive, rng);

    if (ctx.confused || ctx.charging || (ctx.influenced && ctx.intelligence < 2)) {
        out.kind = EnemyChoiceKind::Attack;
        out.used_tactics_fallback = true;
        return out;
    }

    const usize pattern = std::min<usize>(ctx.pattern_id, kEnemyTacticsPatternCount - 1u);
    const auto slot = static_cast<u32>(rng.Range(0u, kActionSlotMaxIndex));
    const auto raw_choice =
        static_cast<EnemyChoiceKind>((static_cast<u32>(kActionSlots[pattern]) >> (slot * 2u)) & kActionSlotMask);

    switch (raw_choice) {
    case EnemyChoiceKind::Attack:
        out.kind = EnemyChoiceKind::Attack;
        break;
    case EnemyChoiceKind::Defend:
        out.kind = (ctx.event_flags & kEventFlagDefend) != 0u ? EnemyChoiceKind::Defend : EnemyChoiceKind::Attack;
        break;
    case EnemyChoiceKind::Escape:
        out.kind = (ctx.event_flags & kEventFlagEscape) != 0u ? EnemyChoiceKind::Escape : EnemyChoiceKind::Attack;
        break;
    case EnemyChoiceKind::Ability:
        if ((ctx.event_flags & kEventFlagAbility) != 0u && !ctx.skill_pool.empty()) {
            const auto pick = static_cast<usize>(rng.Range(0u, static_cast<u64>(ctx.skill_pool.size() - 1u)));
            const u32 skill = ctx.skill_pool[pick];
            if (skill != 0u) {
                out.kind = EnemyChoiceKind::Ability;
                out.skill_id = skill;
            } else {
                out.kind = EnemyChoiceKind::Attack;
                out.used_tactics_fallback = true;
            }
        } else {
            out.kind = EnemyChoiceKind::Attack;
            out.used_tactics_fallback = true;
        }
        break;
    }
    return out;
}

BossReactionEvent BossAi::EvaluateReactions(Span<const Tactics> reactions, f64 hp_ratio, u32 turn_number,
                                            bool hit_by_magic, bool hit_by_physical, bool ally_fainted,
                                            sim::DeterministicRng& rng) noexcept {
    BossReactionEvent out{};
    for (const Tactics& rx : reactions) {
        if (!ReactionConditionMatches(rx.condition, hp_ratio, turn_number, hit_by_magic, hit_by_physical,
                                      ally_fainted)) {
            continue;
        }
        out.triggered = true;
        out.reaction_pattern = rx.pattern;
        out.counter_attack = rx.condition == static_cast<u32>(EnemyReactionTrigger::HitByMagic) ||
                             rx.condition == static_cast<u32>(EnemyReactionTrigger::HitByPhysical);
        if (!rx.skills.empty()) {
            const auto pick = static_cast<usize>(rng.Range(0u, static_cast<u64>(rx.skills.size() - 1u)));
            out.skill_id = rx.skills[pick];
        }
        return out;
    }
    return out;
}

BossPhaseUpdate BossAi::UpdateBossPhase(entt::entity boss_entity, u32 ai_id, u32 previous_tier, f64 hp_ratio,
                                        sim::EventBus* bus) {
    const f64 clamped = std::clamp(hp_ratio, 0.0, 1.0);
    const BossPhaseHint hint = BossRules::EvaluatePhaseHint(ai_id, clamped);
    BossPhaseUpdate out{
        .changed = hint.phase_tier != previous_tier,
        .previous_tier = previous_tier,
        .current_tier = hint.phase_tier,
        .allow_signature = hint.allow_signature,
        .escalate_aoe = hint.escalate_aoe,
    };
    if (out.changed && bus != nullptr) {
        bus->Emit<BossPhaseChanged>(BossPhaseChanged{
            .boss = boss_entity,
            .previous = previous_tier,
            .current = hint.phase_tier,
        });
    }
    return out;
}

BossEnemySpec BossAi::EnemySpec(u32 ai_id, u8 var2) noexcept {
    return BossRules::EnemySpec(ai_id, var2);
}

BossEncounterSpec BossAi::EncounterSpec(u32 encounter_id) noexcept {
    return BossRules::EncounterSpec(encounter_id);
}

BossPhaseHint BossAi::EvaluatePhaseHint(u32 ai_id, f64 hp_ratio) noexcept {
    return BossRules::EvaluatePhaseHint(ai_id, hp_ratio);
}

MineCollapse BossAi::EvaluateMineCollapse(u32 ai_id, u32 encounter_id, u8 step, u16 shared_timer,
                                          u8 actor_timer) noexcept {
    return BossRules::EvaluateMineCollapse(ai_id, encounter_id, step, shared_timer, actor_timer);
}

BossEndingDecision BossAi::EvaluateEnding(u32 encounter_id, u8 result_flags, u8 current_script_var0) noexcept {
    return BossRules::EvaluateEnding(encounter_id, result_flags, current_script_var0);
}

BossEndBattleDecision BossAi::EvaluateEndBattle(u32 encounter_id) noexcept {
    return BossRules::EvaluateEndBattle(encounter_id);
}

LearnEligibility BossAi::CheckLearnEligibility(const Ability& ability, bool is_peco) noexcept {
    const bool learnable = (ability.ability_flags & kAbilityFlagLearnable) != 0u;
    if (!learnable) return {};
    const usize diff_idx = std::min<usize>(ability.type >> kAbilityDiffShift, kAbilityDiffMaxIdx);
    const usize table_idx = is_peco ? (diff_idx + kPecoLearnOddsOffset) : diff_idx;
    return LearnEligibility{.learnable = true, .odds_out_of_256 = kLearnOdds[table_idx]};
}

} // namespace bof3
