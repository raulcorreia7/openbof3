#pragma once

// Persistent sandboxed Luau 0.750 scripting host, zero-alloc ECS/reflection bridge,
// Factorio two-stage mod loader (Stage 1 Data -> Stage 2 Control), and .d.luau emitter.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/world.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace io {
class Vfs;
}

namespace sim {

using namespace core;
using core::Str;
using core::StrID;
using core::StrView;

inline constexpr usize kDefaultLuauMaxMemoryBytes = usize{64} * 1024 * 1024;
inline constexpr u64 kDefaultLuauMaxInterruptTicks = 200'000;
inline constexpr usize kDefaultLuauMaxScriptBytes = usize{4} * 1024 * 1024;

struct LuauQuotas {
    usize max_memory_bytes = kDefaultLuauMaxMemoryBytes;
    u64 max_interrupt_ticks = kDefaultLuauMaxInterruptTicks;
    usize max_script_bytes = kDefaultLuauMaxScriptBytes;
};

struct ModScriptSet {
    Str mod_id;
    Str data_luau;
    Str data_updates_luau;
    Str data_final_fixes_luau;
    Str control_luau;
};

struct PrototypeRecord {
    Str category;
    Str id;
    ankerl::unordered_dense::map<Str, f64> numbers;
    ankerl::unordered_dense::map<Str, Str> strings;
    ankerl::unordered_dense::map<Str, bool> flags;

    // Indices into writers record the last pack that replaced this row or patched a field.
    std::vector<Str> writers;
    Opt<usize> replacement;
    ankerl::unordered_dense::map<Str, usize> edits;
    [[nodiscard]] StrView Writer(StrView field) const;
};

// Uncapped Stage-1 prototype database populated by data.luau -> data-updates.luau -> data-final-fixes.luau.
class PrototypeDb {
public:
    void Upsert(PrototypeRecord record, StrView writer = {});
    bool Patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer = {});
    bool Remove(StrView category, StrView id);
    [[nodiscard]] const PrototypeRecord* find(StrView category, StrView id) const noexcept;
    [[nodiscard]] usize Count(StrView category) const noexcept;
    [[nodiscard]] std::vector<Str> Categories() const;
    [[nodiscard]] std::vector<Str> Ids(StrView category) const;
    [[nodiscard]] usize TotalCount() const noexcept;
    void Freeze() noexcept { m_frozen = true; }
    [[nodiscard]] bool Frozen() const noexcept { return m_frozen; }
    void clear();

private:
    bool m_frozen{};
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, PrototypeRecord>> m_categories;
};

// Shared C++/Luau rule context for RulePipeline<LuauRuleContext>.
struct LuauRuleContext {
    f64 value = 0.0;
    Str tag;
    ankerl::unordered_dense::map<Str, f64> params;
};

// Generic named event for EventQueue <-> Luau bridge.
struct LuauNamedEvent {
    StrID name{};
    f64 payload = 0.0;
};

using LuauScalar = std::variant<std::monostate, bool, f64, Str>;
using LuauHostFn = std::function<Expected<std::vector<LuauScalar>, Str>(StrView mod_id, Span<const LuauScalar> args)>;
using ScriptEventHook =
    std::function<void(StrID name, Span<const std::pair<Str, LuauScalar>> fields, bool immediate)>;

class LuauHost;

struct ControlActivation {
    LuauHost* previous{};
    const ModSaveStore* restored{};
    // Called after all scripts succeed, before any changes reach the world.
    std::function<Expected<void, LuauError>()> validate;
};

class LuauHost {
public:
    explicit LuauHost(SimWorld& world, LuauQuotas quotas = {});
    ~LuauHost();

    LuauHost(const LuauHost&) = delete;
    LuauHost& operator=(const LuauHost&) = delete;

    // Discard script environments and their registrations, keeping the world and quotas.
    void Reset();

    // Exposes a sandboxed host function inside every mod environment under table_name.fn_name.
    void RegisterHostFunction(StrView table_name, StrView fn_name, LuauHostFn fn);

    // Observes events emitted or triggered by scripts via events.emit / events.trigger.
    void SetScriptEventHook(ScriptEventHook hook);

    // Dispatches a structured event immediately to all Luau subscribers without invoking ScriptEventHook.
    void DispatchEvent(StrID name, Span<const std::pair<StrView, LuauScalar>> fields);

    // Evaluates a sandboxed Luau chunk inside a mod's isolated environment.
    [[nodiscard]] Expected<void, LuauError> EvalModChunk(StrView mod_id, StrView chunk_name, StrView source);

    // Factorio Stage 1 (Data): runs data.luau -> data-updates.luau -> data-final-fixes.luau in pack order.
    [[nodiscard]] Expected<void, LuauError> RunStage1Data(Span<const ModScriptSet> ordered_mods);

    // Factorio Stage 2 (Runtime): runs control.luau per pack with isolated saves.mods[mod_id].
    [[nodiscard]] Expected<void, LuauError> RunStage2Control(Span<const ModScriptSet> ordered_mods,
                                                             const ControlActivation& activation = {});

    // Live hot-reload (< 5 ms) of a single mod's control script preserving saves.mods[mod_id] and world state.
    // Transactional: safely rolls back to the previous live environment, hooks, rules, and saves on syntax or runtime
    // error.
    [[nodiscard]] Expected<void, LuauError> ReloadMod(StrView mod_id, StrView new_control_source);

    // Reload from an explicit mount table. No host paths or persistent I/O state.
    [[nodiscard]] Expected<void, LuauError> ReloadModFromFile(StrView mod_id, const io::Vfs& files, StrView path);

    [[nodiscard]] u64 ReloadGeneration(StrView mod_id) const noexcept;

    // Returns and clears the oldest diagnostic from a failed or quarantined Luau rule.
    [[nodiscard]] Opt<LuauError> TakeRuleError();

    // A copy keeps menu state independent of registry references across script reload.
    [[nodiscard]] std::vector<LuauOption> Options(StrView mod_id) const;
    [[nodiscard]] Expected<Str, LuauError> ActivateOption(StrView mod_id, StrView id, i32 value = 0);

    // Flushes all live mod save tables into SimWorld::mod_saves().
    void PersistModSaves();
    // Refresh live saves.get() after restoring a world snapshot.
    void RestoreModSaves();
    // Monotonic count of committed live save changes since construction.
    [[nodiscard]] u64 SaveRevision() const noexcept;

    [[nodiscard]] PrototypeDb& Prototypes() noexcept;
    [[nodiscard]] const PrototypeDb& Prototypes() const noexcept;
    [[nodiscard]] usize MemoryUsed() const noexcept;

    // Emits strict .d.luau definitions from ReflectionCatalog, RelationStore, and RulePipelineRegistry.
    [[nodiscard]] static Str EmitDts(const SimWorld& world, StrView module_title = "Engine SDK");

    // Validates Luau source syntax using Luau's Ast parser.
    [[nodiscard]] static Expected<void, LuauError> ValidateLuauSyntax(StrView source);

    struct Impl;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace sim
