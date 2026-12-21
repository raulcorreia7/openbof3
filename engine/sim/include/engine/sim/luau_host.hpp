#pragma once

// Persistent sandboxed Luau 0.750 scripting host, zero-alloc ECS/reflection bridge,
// Factorio two-stage mod loader (Stage 1 Data -> Stage 2 Control), and .d.luau emitter.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/world.hpp>

#include <ankerl/unordered_dense.h>
#include <memory>
#include <vector>

namespace foundation::io {
class vfs;
}

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

struct LuauQuotas {
    usize max_memory_bytes = usize{64} * 1024 * 1024;
    u64 max_interrupt_ticks = 200'000;
    usize max_script_bytes = usize{4} * 1024 * 1024;
};

struct LuauError {
    Str message;
};

enum class LuauOptionKind : u8 { Toggle, Integer, Slider, Choice, Action, Submenu, Section };

struct LuauOption {
    LuauOptionKind kind{};
    Str id;
    Str label;
    Str parent;
    Str visible_when;
    i32 equals = 1;
    i32 minimum = 0;
    i32 maximum = 1;
    i32 step = 1;
    i32 initial = 0;
    std::vector<Str> choices;

    [[nodiscard]] bool page() const noexcept {
        return kind == LuauOptionKind::Submenu || kind == LuauOptionKind::Section;
    }

    [[nodiscard]] bool editable() const noexcept { return !page() && kind != LuauOptionKind::Action; }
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
    [[nodiscard]] StrView writer(StrView field) const;
};

// Uncapped Stage-1 prototype database populated by data.luau -> data-updates.luau -> data-final-fixes.luau.
class PrototypeDb {
public:
    void upsert(PrototypeRecord record, StrView writer = {});
    bool patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer = {});
    bool remove(StrView category, StrView id);
    [[nodiscard]] const PrototypeRecord* find(StrView category, StrView id) const noexcept;
    [[nodiscard]] usize count(StrView category) const noexcept;
    [[nodiscard]] std::vector<Str> categories() const;
    [[nodiscard]] std::vector<Str> ids(StrView category) const;
    [[nodiscard]] usize total_count() const noexcept;
    void freeze() noexcept { frozen_ = true; }
    [[nodiscard]] bool frozen() const noexcept { return frozen_; }
    void clear();

private:
    bool frozen_{};
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, PrototypeRecord>> categories_;
};

// Shared C++/Luau rule context for RulePipeline<LuauRuleContext>.
struct LuauRuleContext {
    f64 value = 0.0;
    Str tag;
    ankerl::unordered_dense::map<Str, f64> params;
};

// Generic named event for EventQueue <-> Luau bridge.
struct LuauNamedEvent {
    StrId name{};
    f64 payload = 0.0;
};

class LuauHost {
public:
    explicit LuauHost(SimWorld& world, LuauQuotas quotas = {});
    ~LuauHost();

    LuauHost(const LuauHost&) = delete;
    LuauHost& operator=(const LuauHost&) = delete;

    // Discard script environments and their registrations, keeping the world and quotas.
    void reset();

    // Evaluates a sandboxed Luau chunk inside a mod's isolated environment.
    [[nodiscard]] Expected<void, LuauError> eval_mod_chunk(StrView mod_id, StrView chunk_name, StrView source);

    // Factorio Stage 1 (Data): runs data.luau -> data-updates.luau -> data-final-fixes.luau in pack order.
    [[nodiscard]] Expected<void, LuauError> run_stage1_data(Span<const ModScriptSet> ordered_mods);

    // Factorio Stage 2 (Runtime): runs control.luau per pack with isolated saves.mods[mod_id].
    [[nodiscard]] Expected<void, LuauError> run_stage2_control(Span<const ModScriptSet> ordered_mods);

    // Live hot-reload (< 5 ms) of a single mod's control script preserving saves.mods[mod_id] and world state.
    // Transactional: safely rolls back to the previous live environment, hooks, rules, and saves on syntax or runtime
    // error.
    [[nodiscard]] Expected<void, LuauError> reload_mod(StrView mod_id, StrView new_control_source);

    // Reload from an explicit mount table. No host paths or persistent I/O state.
    [[nodiscard]] Expected<void, LuauError> reload_mod_from_file(StrView mod_id, const foundation::io::vfs& files,
                                                                 StrView path);

    [[nodiscard]] u64 reload_generation(StrView mod_id) const noexcept;

    // Returns and clears the oldest diagnostic from a failed or quarantined Luau rule.
    [[nodiscard]] Opt<LuauError> take_rule_error();

    // A copy keeps menu state independent of registry references across script reload.
    [[nodiscard]] std::vector<LuauOption> options(StrView mod_id) const;
    [[nodiscard]] Expected<Str, LuauError> activate_option(StrView mod_id, StrView id, i32 value = 0);

    // Flushes all live mod save tables into SimWorld::mod_saves().
    void persist_mod_saves();
    // Refresh live saves.get() after restoring a world snapshot.
    void restore_mod_saves();

    [[nodiscard]] PrototypeDb& prototypes() noexcept;
    [[nodiscard]] const PrototypeDb& prototypes() const noexcept;
    [[nodiscard]] usize memory_used() const noexcept;

    // Emits strict .d.luau definitions from ReflectionCatalog, RelationStore, and RulePipelineRegistry.
    [[nodiscard]] static Str emit_dts(const SimWorld& world, StrView module_title = "Engine SDK");

    // Validates Luau source syntax using Luau's Ast parser.
    [[nodiscard]] static Expected<void, LuauError> validate_luau_syntax(StrView source);

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::sim
