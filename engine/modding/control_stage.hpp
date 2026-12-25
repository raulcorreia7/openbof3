#pragma once

// Stage 2 Control runtime (Luau 0.750 O2 sandbox):
//   - native vector / buffer, tagged userdata with locked metatable
//   - cycle-checked VFS intra-pack require()
//   - deterministic core::RNGHub math.random
//   - script.on_init, read-only script.on_load, script.on_configuration_changed (SaveEnvelope::Diff)
//   - ordered migrations/*.{json,luau}
//   - script.on_nth_tick, C++-filtered script.on_event
//   - remote.add_interface / remote.call
//   - structured per-mod storage persisted in OBS2 (sim::SaveEnvelope)
//   - zero-alloc FrameArena-backed RulePipeline execution
//   - atomic ReloadMod with rollback on syntax/runtime failure

#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/save_schema.hpp>

#include <memory>
#include <modding/pack_planner.hpp>
#include <modding/prototype_store.hpp>
#include <modding/settings_stage.hpp>
#include <variant>
#include <vector>

namespace modding {

using core::Expected;
using core::f64;
using core::FrameArena;
using core::i64;
using core::Opt;
using core::RNGHub;
using core::Span;
using core::Str;
using core::StrView;
using core::u64;
using core::usize;

using EventValue = std::variant<bool, i64, f64, Str>;

struct EventFilter {
    Str field;
    EventValue value{false};
};

struct MigrationReport {
    std::vector<Str> applied_json;
    std::vector<Str> applied_luau;
};

class ControlStage {
public:
    explicit ControlStage(sim::SimWorld& world, sim::LuauQuotas quotas = {}, u64 master_seed = 1u);
    ~ControlStage();

    ControlStage(const ControlStage&) = delete;
    ControlStage& operator=(const ControlStage&) = delete;

    // Loads control.luau for all ordered packs against frozen settings and PrototypeStore.
    [[nodiscard]] Expected<usize, Str> LoadControl(Span<const MountedPackInfo> ordered_packs,
                                                   const FrozenSettings& settings, const PrototypeStore& store);

    // Runs script.on_init handlers for a new game.
    [[nodiscard]] Expected<void, Str> InitNewGame();

    // Restores per-mod storage & applied migrations from OBS2 SaveEnvelope, runs script.on_load with
    // read-only storage, applies any new migrations/*.{json,luau}, and runs script.on_configuration_changed
    // when SaveEnvelope::Diff reports mod changes.
    [[nodiscard]] Expected<MigrationReport, Str> LoadFromSave(const sim::SaveEnvelope& envelope);

    // Serializes active mod refs, applied migrations, and structured per-mod storage into OBS2 SaveEnvelope.
    [[nodiscard]] Expected<void, Str> SaveToEnvelope(sim::SaveEnvelope& envelope) const;

    // Dispatches script.on_nth_tick(n, fn) callbacks where tick > 0 and tick % n == 0.
    [[nodiscard]] Expected<usize, Str> Tick(u64 tick_number);

    // Evaluates C++ EventFilters before entering Luau; returns number of Luau callbacks actually invoked.
    [[nodiscard]] Expected<usize, Str> EmitEvent(StrView event_name,
                                                 Span<const std::pair<StrView, EventValue>> fields = {});

    // Zero-alloc FrameArena-backed RulePipeline execution.
    [[nodiscard]] std::pair<f64, bool> ExecuteRule(StrView pipeline_name, f64 initial_value, StrView tag = {},
                                                   Span<const std::pair<StrView, f64>> params = {});

    // Atomic live hot-reload for a single mod: rolls back cleanly on syntax or runtime error.
    [[nodiscard]] Expected<void, Str> ReloadMod(StrView mod_id, StrView new_control_source);

    // Evaluates a chunk inside an existing mod's isolated environment (for diagnostics/tests).
    [[nodiscard]] Expected<void, Str> EvalInMod(StrView mod_id, StrView chunk_name, StrView source);

    // Prototype renames accumulated from JSON migrations: category -> (old_id -> new_id).
    [[nodiscard]] Opt<StrView> ResolveMigrationRename(StrView category, StrView old_id) const noexcept;

    [[nodiscard]] u64 ReloadGeneration(StrView mod_id) const noexcept;
    [[nodiscard]] core::RNGHub& RngHub() noexcept;
    [[nodiscard]] usize MemoryUsed() const noexcept;

    struct Impl;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace modding
