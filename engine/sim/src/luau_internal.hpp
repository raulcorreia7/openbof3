#pragma once

#include <engine/sim/luau_host.hpp>

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <memory>
#include <vector>

namespace engine::sim {

struct LuauHost::Impl {
    SimWorld& world;
    LuauQuotas quotas{};
    usize bytes_allocated = 0;
    u64 interrupt_ticks = 0;
    bool interrupt_armed = false;

    lua_State* L = nullptr;
    PrototypeDb prototypes{};
    // Luau validation errors can longjmp out of a C callback.
    std::vector<PrototypeRecord> pending_prototypes;

    // Active mod_id during chunk execution / callbacks
    Str current_mod_id;

    struct SavedSystem {
        SimPhase phase = SimPhase::Sim;
        StrId id{};
        i32 priority = 0;
        SystemFn fn;
        bool is_replace = false;
    };

    struct SavedRule {
        StrId pipe_id{};
        StrId rule_id{};
        RuleStage stage = RuleStage::Resolve;
        i32 priority = 0;
        RulePipeline<LuauRuleContext>::RuleFn fn;
    };

    // Per-mod isolated environment registry refs and tracked C++ hooks for clean transactional hot-reload
    struct ModRuntime {
        int env_ref = LUA_NOREF;
        u64 reload_generation = 0;
        Str last_good_source;
        ankerl::unordered_dense::map<Str, Str> save_kv;
        std::vector<SavedSystem> registered_systems;
        std::vector<SavedRule> registered_rules;
        std::vector<std::pair<StrId, int>> registered_events;
        std::vector<int> lua_fn_refs;
        // Validation may longjmp through a Luau C function. Keep owned strings off its stack.
        LuauOption pending_option;
        std::vector<LuauOption> options;
        ankerl::unordered_dense::map<Str, int> option_callbacks;
    };

    ankerl::unordered_dense::segmented_map<Str, ModRuntime> mods;
    ankerl::unordered_dense::map<StrId, std::vector<std::pair<Str, int>>> event_handlers;
    bool event_bridge_installed = false;
    std::shared_ptr<std::atomic<bool>> alive_token = std::make_shared<std::atomic<bool>>(true);

    explicit Impl(SimWorld& w, LuauQuotas q);
    ~Impl();

    int get_or_create_mod_env(StrView mod_id);
    Expected<void, LuauError> compile_and_load_chunk(StrView chunk_name, StrView source) const;
    Expected<void, LuauError> run_loaded_chunk(StrView mod_id);
    Expected<void, LuauError> compile_and_run(StrView mod_id, StrView chunk_name, StrView source);
    void load_mod_save_from_world(StrView mod_id, ModRuntime& rt);
    void persist_single_mod_save(StrView mod_id, const ModRuntime& rt);
    void detach_mod_hooks(StrView mod_id, const ModRuntime& rt);
    void reattach_mod_hooks(StrView mod_id, const ModRuntime& rt);
    void unref_mod_runtime(ModRuntime& rt) const;
    int call_lua_ref(StrView mod_id, int fn_ref, int nargs, int nresults);
};

// Registers ecs, data, events, rules, systems, ui, saves, and log libraries on L.
void register_luau_ecs_bridge(lua_State* L, LuauHost::Impl* host);

} // namespace engine::sim
