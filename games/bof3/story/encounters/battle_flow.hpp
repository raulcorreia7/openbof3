#pragma once

// [bof3:story.battle_flow] Battle flow controllers (setup, round loop, victory screen).

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>

#include <vector>

namespace bof3::story::battle {

using ::core::i64;
using ::core::Span;
using ::core::u32;
using ::core::u64;
using ::core::u8;

// Battle encounter initialization (archive selection, entry camera, formation setup).
struct BattleInitRequest {
    i64 field_height = 0;
    u32 facing_direction = 0u;
    bool stream_sprites = true;
    bool scripted = false;
    bool adult_era = false;
    bool preemptive = false;
    bool ambush = false;
    bof3::battle::FormationId formation = bof3::battle::FormationId::Normal;
    u64 rng_seed = 0xB0F3'0001ULL;
};

struct BattleInitState {
    BattleEntry::View entry_view{};
    BattleEntry::Archive archive = BattleEntry::Archive::Child;
    bof3::battle::FormationId formation = bof3::battle::FormationId::Normal;
    bool ready = false;
};

class BattleSetup {
public:
    [[nodiscard]] static BattleInitState Initialize(bof3::battle::BattleRoster& roster,
                                                    Span<const BattlerId> party_slots, const BattleInitRequest& req,
                                                    bof3::battle::TurnScheduler& scheduler, sim::DeterministicRng& rng);
};

// Battle round-loop controller (command select -> turn order -> turn execution -> round end).
struct BattleStepOutcome {
    bof3::battle::RoundPhase phase = bof3::battle::RoundPhase::CommandSelect;
    bool round_finished = false;
    bool victory = false;
    bool defeat = false;
    bool escaped = false;
    bool escape_failed = false;
    bool countered = false;
    bool stolen = false;
    u32 turns_executed = 0u;
    BattlerId acted_actor = kInvalidBattlerId;
    ActionKind acted_kind = ActionKind::None;
    u32 acted_ability_id = 0u;
};

struct BattleStepContext {
    bof3::battle::BattleRoster& roster;
    const GameContent* content = nullptr;
    Span<const BattlerId> allies{};
    Span<const BattlerId> enemies{};
    Span<const std::pair<BattlerId, CommandChoice>> committed{};
    bof3::battle::FormationId formation = bof3::battle::FormationId::Normal;
    u8& escape_attempts;
    bool is_scripted = false;
    const bof3::battle::CombatOptions& opts;
    bof3::battle::TurnScheduler& scheduler;
    const bof3::battle::CombatResolver& resolver;
    sim::DeterministicRng& rng;
    party::Inventory* inventory = nullptr;
    sim::EventBus* bus = nullptr;
    Span<const Enemy> enemy_defs{};
};

class BattleRound {
public:
    static void Begin(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                      Span<const BattlerId> enemies, Span<const std::pair<BattlerId, CommandChoice>> committed,
                      const bof3::battle::TurnOrderOptions& opts, bof3::battle::TurnScheduler& scheduler,
                      sim::DeterministicRng& rng);

    // Freeze the command once for both the animation and its later impact.
    static CommandChoice ChooseTurn(const BattleStepContext& ctx);
    [[nodiscard]] static BattleStepOutcome Step(const BattleStepContext& ctx);
};

// Victory screen state machine (EXP split -> level-up -> Zenny + drops -> exit to area).
enum class VictoryStep : u8 {
    ExpSplit = 0,
    LevelUp = 1,
    ZennyAndDrops = 2,
    ReturnToArea = 3,
};

struct VictoryState {
    VictoryStep step = VictoryStep::ExpSplit;
    bof3::battle::RewardSummary rewards{};
    bool finished = false;
};

class BattleVictory {
public:
    [[nodiscard]] static VictoryState Begin(bof3::battle::BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                            Span<const BattlerId> party_actors, const bof3::battle::CombatOptions& opts,
                                            const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                            party::Inventory* inventory = nullptr, sim::EventBus* bus = nullptr,
                                            party::PartyRoster* party_roster = nullptr);

    static bool Advance(VictoryState& state, bool confirm_pressed) noexcept;
};

} // namespace bof3::story::battle
