#pragma once

// Unbounded SlotMap-backed battle actor roster (BattleActor / BattleRoster) with
// party sync helpers and per-actor stat recomputation (zero retail party/enemy caps).

#include <bof3/systems/core/rpg_formulas.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/party.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/memory/small_vector.hpp>

namespace bof3::battle {

using ::core::i64;
using ::core::Opt;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kInlineBattleTeamCapacity = 8u;
inline constexpr usize kBattleStatMultiplierCount = 8u;
inline constexpr i8 kBattleStatMultiplierMin = -25;
inline constexpr i8 kBattleStatMultiplierMax = 50;

enum class BattleStatIndex : u8 {
    Power = 0,
    Defense = 1,
    Agility = 2,
    Intelligence = 3,
    Reprisal = 4,
    Critical = 5,
    Evasion = 6,
    Accuracy = 7,
};

struct InfluenceState {
    bool active = false;
    BattlerId caster = kInvalidBattlerId;
    BattlerId target = kInvalidBattlerId;
};

struct CombatFlags {
    bool last_resort = false;
    bool exp_excluded = false;
    bool turn_cancelled = false;
    bool boss_immune = false;
    bool signature = false;
    bool escalate_aoe = false;
    bool reprisal_granted = false;
    bool skip_def_reduction = false;
    bool demon_weapon = false;
    bool demon_target = false;
    bool dragon_weapon = false;
    bool dragon_target = false;
    bool damage_immune = false;
    bool undead = false;
    bool charging = false;
    bool can_counter = false;
    bool stolen = false;
    bool always_hits = false;
    bool enemy_event_evade = false;
    bool death_touch = false;
    bool power_boost = false;
    bool meditation = false;
    bool berserk_charge = false;
    bool weretiger_active = false;
    bool examining = false;
    bool learning_pending = false;
    bool fused_into_dragon = false;
    u8 reprisal_pct = 0u;
    u8 combo_hits = 1u;
    u8 focus_counter = 0u;
    u8 meditation_counter = 0u;
    u8 charge_counter = 0u;
    u8 weretiger_turns = 0u;
    u8 egg_counter = 0u;
    BattlerId examine_target = kInvalidBattlerId;
    std::array<i8, kBattleStatMultiplierCount> stat_multipliers{};
};

struct ExperienceProgress {
    i64 total_exp = 0;
};

[[nodiscard]] constexpr ElementalAffinity DefaultBattleAffinity() noexcept {
    ElementalAffinity aff{};
    aff.resistance.fill(kDefaultElementRank);
    aff.resistance[kRankIndexHoly] = kDefaultHolyRank;
    return aff;
}

// Cache-local battle combatant record owning all per-battler stats, vitals, gear,
// dragon state, ailments, commands, turn slot, combat flags, and mod properties.
struct BattleActor {
    Combatant combatant{};
    CharacterIdentity identity{};
    party::BaseAttributes base{};
    party::ComputedStats stats{};
    party::Vitals vitals{};
    party::StatModifierList modifiers{};
    party::EquipmentLoadout equipment{};
    DragonForm dragon_form{};
    party::ActiveDragonState active_dragon{};
    StatusAilments ailments{};
    party::PartyCondition condition{};
    ElementalAffinity affinity = DefaultBattleAffinity();
    CommandChoice command{};
    std::array<party::GeneId, party::kDragonMaxGenes> queued_genes{party::GeneId::Empty, party::GeneId::Empty,
                                                                   party::GeneId::Empty};
    TurnSlot turn{};
    CombatFlags flags{};
    ExperienceProgress experience{};
    Opt<CharacterId> source_character{};
    bool dirty_stats = true;
    ::core::memory::ModBag mod_data{};
};

// Unbounded SlotMap-backed roster of active battle combatants (allies and enemies).
struct BattleRoster {
    ::core::memory::SlotMap<BattleActor, BattlerTag> actors{};

    [[nodiscard]] BattlerId CreateActor(BattleActor init = {});
    bool DestroyActor(BattlerId id) noexcept;
    InfluenceState influence{};
    void Clear() noexcept {
        actors.Clear();
        influence = {};
    }

    [[nodiscard]] BattleActor* Find(BattlerId id) noexcept { return actors.Find(id); }
    [[nodiscard]] const BattleActor* Find(BattlerId id) const noexcept { return actors.Find(id); }
    [[nodiscard]] bool Contains(BattlerId id) const noexcept { return actors.Contains(id); }
    [[nodiscard]] usize Size() const noexcept { return actors.Size(); }
    [[nodiscard]] bool Empty() const noexcept { return actors.Empty(); }

    // Spawns an ally BattleActor for every active member of `party_roster`, preserving slot order.
    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> SyncFromParty(const party::PartyRoster& party_roster);

    // Copies surviving vitals, ailments, condition, dragon state, and equipment back to `party_roster`.
    void SyncBackToParty(party::PartyRoster& party_roster) const;

    [[nodiscard]] ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> LivingAllies() const;
    [[nodiscard]] ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> LivingEnemies() const;

    bool RecomputeStats(BattlerId id);
    usize ResolveAllDirtyStats();
};

void MarkStatsDirty(BattleActor& actor) noexcept;
void MarkStatsDirty(BattleRoster& roster, BattlerId id) noexcept;
void AddStatMultiplierClamped(BattleActor& actor, BattleStatIndex stat, i16 delta) noexcept;
void AddStatMultiplierClamped(BattleRoster& roster, BattlerId id, BattleStatIndex stat, i16 delta) noexcept;
void AttachModifier(BattleActor& actor, const party::StatModifier& mod);
void AttachModifier(BattleRoster& roster, BattlerId id, const party::StatModifier& mod);
usize DetachModifiersBySource(BattleActor& actor, ::core::StrID source_id);
usize DetachModifiersBySource(BattleRoster& roster, BattlerId id, ::core::StrID source_id);

} // namespace bof3::battle
