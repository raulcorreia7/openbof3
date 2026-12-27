#pragma once

// [bof3:batl.overlays] Clean-room battle flow controller interfaces (init, combat step, victory/defeat).

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>
#include <engine/sim/entity_store.hpp>

#include <vector>

namespace bof3::story::battle {

using ::core::i64;
using ::core::Span;
using ::core::u32;
using ::core::u64;
using ::core::u8;
// batl_ini: battle encounter initialization (archive selection, entry camera, formation setup).
struct BatlIniRequest {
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

struct BatlIniState {
    BattleEntry::View entry_view{};
    BattleEntry::Archive archive = BattleEntry::Archive::Child;
    bof3::battle::FormationId formation = bof3::battle::FormationId::Normal;
    bool ready = false;
};

class BatlIniOverlay {
public:
    [[nodiscard]] static BatlIniState Initialize(sim::EntityStore& reg, Span<const sim::Entity> party_slots,
                                                 const BatlIniRequest& req, bof3::battle::TurnScheduler& scheduler,
                                                 sim::DeterministicRng& rng);
};

// batl_sub: battle round-loop controller (command select -> turn order -> turn execution -> round end).
struct BatlSubOutcome {
    bof3::battle::RoundPhase phase = bof3::battle::RoundPhase::CommandSelect;
    bool round_finished = false;
    bool victory = false;
    bool defeat = false;
    bool escaped = false;
    bool escape_failed = false;
    bool countered = false;
    bool stolen = false;
    u32 turns_executed = 0u;
    sim::Entity acted_actor = sim::kNullEntity;
    ActionKind acted_kind = ActionKind::None;
    u32 acted_ability_id = 0u;
};

struct BatlSubStepContext {
    sim::EntityStore& reg;
    const GameContent* content = nullptr;
    Span<const sim::Entity> allies{};
    Span<const sim::Entity> enemies{};
    Span<const std::pair<sim::Entity, CommandChoice>> committed{};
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

class BatlSubOverlay {
public:
    static void BeginRound(const sim::EntityStore& reg, Span<const sim::Entity> allies, Span<const sim::Entity> enemies,
                           Span<const std::pair<sim::Entity, CommandChoice>> committed,
                           const bof3::battle::TurnOrderOptions& opts, bof3::battle::TurnScheduler& scheduler,
                           sim::DeterministicRng& rng);

    [[nodiscard]] static BatlSubOutcome StepTurn(const BatlSubStepContext& ctx);

    [[nodiscard]] static BatlSubOutcome
    StepTurn(sim::EntityStore& reg, const GameContent* content, Span<const sim::Entity> allies,
             Span<const sim::Entity> enemies, Span<const std::pair<sim::Entity, CommandChoice>> committed,
             bof3::battle::FormationId formation, u8& escape_attempts, bool is_scripted,
             const bof3::battle::CombatOptions& opts, bof3::battle::TurnScheduler& scheduler,
             const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
             party::Inventory* inventory = nullptr, sim::EventBus* bus = nullptr, Span<const Enemy> enemy_defs = {});
};

// batl_end: retail victory screen state machine (EXP split -> level-up -> Zenny + drops -> exit to area).
enum class BatlEndStep : u8 {
    ExpSplit = 0,
    LevelUp = 1,
    ZennyAndDrops = 2,
    ReturnToArea = 3,
};

struct BatlEndState {
    BatlEndStep step = BatlEndStep::ExpSplit;
    bof3::battle::RewardSummary rewards{};
    bool finished = false;
};

class BatlEndOverlay {
public:
    [[nodiscard]] static BatlEndState
    BeginVictory(sim::EntityStore& reg, Span<const Enemy> defeated_enemies, Span<const sim::Entity> party_entities,
                 const bof3::battle::CombatOptions& opts, const bof3::battle::CombatResolver& resolver,
                 sim::DeterministicRng& rng, party::Inventory* inventory = nullptr, sim::EventBus* bus = nullptr);

    static bool AdvanceStep(BatlEndState& state, bool confirm_pressed) noexcept;
};

} // namespace bof3::story::battle
