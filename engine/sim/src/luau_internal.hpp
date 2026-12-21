#pragma once

#include "luau_reload.hpp"

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <initializer_list>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <memory>
#include <utility>
#include <vector>

namespace engine::sim {

struct LuauHost::Impl {
    SimWorld& world;
    LuauReload* pending{};
    std::vector<byte> component_patch;
    [[nodiscard]] bool valid(entt::entity entity) const {
        return pending ? pending->valid(entity) : world.registry().valid(entity);
    }
    [[nodiscard]] DynamicPodStorage& storage() { return pending ? pending->storage() : world.dynamic_storage(); }
    [[nodiscard]] RelationStore& relations() { return pending ? pending->relations() : world.relations(); }
    LuauQuotas quotas{};
    usize bytes_allocated = 0;
    u64 interrupt_ticks = 0;
    bool interrupt_armed = false;

    lua_State* L = nullptr;
    PrototypeDb prototypes{};
    // Luau validation errors can longjmp out of a C callback.
    std::vector<PrototypeRecord> pending_prototypes;
    // First diagnostics from newly quarantined rules, consumed by LuauHost::take_rule_error().
    std::vector<LuauError> rule_errors;

    // Active mod_id during chunk execution / callbacks. Non-owning: the caller or runtime
    // owns the string for the duration of the call, and callbacks restore it on return.
    StrView current_mod_id;

    struct SavedSystem {
        SimPhase phase = SimPhase::Sim;
        StrId id{};
        i32 priority = 0;
        SystemFn fn;
        int fn_ref = LUA_NOREF;
    };

    // One scheduler override layer per owner/system. Empty replacement inherits lower layers.
    struct SavedSystemOverride {
        StrId id{};
        SystemFn replacement;
        Opt<bool> enabled;
        int fn_ref = LUA_NOREF;
    };

    struct SavedRule {
        StrId owner{};
        StrId pipe_id{};
        StrId rule_id{};
        RuleStage stage = RuleStage::Resolve;
        i32 priority = 0;
        RulePipeline<LuauRuleContext>::RuleFn fn;
        int fn_ref = LUA_NOREF;
    };

    // Shared by a live pipeline entry and SavedRule copies so reload rollback preserves quarantine.
    struct RuleState {
        Str mod_id;
        Str pipeline_name;
        Str rule_name;
        bool quarantined = false;
    };

    // Per-mod isolated environment registry refs and tracked C++ hooks for clean transactional hot-reload
    struct ModRuntime {
        int env_ref = LUA_NOREF;
        u64 reload_generation = 0;
        u64 system_order = 0;
        bool save_dirty = false;
        ankerl::unordered_dense::map<Str, Str, ModKeyHash, std::equal_to<>> save_kv;
        bool save_valid = true;
        std::vector<SavedSystem> registered_systems;
        std::vector<SavedSystemOverride> system_overrides;
        std::vector<SavedRule> registered_rules;
        std::vector<std::pair<StrId, int>> registered_events;
        // Validation may longjmp through a Luau C function. Keep owned strings off its stack.
        LuauOption pending_option;
        std::vector<LuauOption> options;
        ankerl::unordered_dense::map<Str, int> option_callbacks;
    };

    struct EventHandlerRef {
        Str mod_id;
        int fn_ref = LUA_NOREF;
        u64 mod_order = 0;
        u64 seq = 0;
    };

    ankerl::unordered_dense::segmented_map<Str, ModRuntime, ModKeyHash, std::equal_to<>> mods;
    ankerl::unordered_dense::map<StrId, std::vector<EventHandlerRef>> event_handlers;
    EventSubscription event_bridge;
    const LuauRuleContext* active_rule{};
    u64 next_system_order = 1;
    u64 save_revision = 0;
    // Callbacks must not mutate dispatch containers (systems, events, rules) they may be running inside.
    u32 callback_dispatch_depth = 0;
    std::shared_ptr<std::atomic<bool>> alive_token = std::make_shared<std::atomic<bool>>(true);

    explicit Impl(SimWorld& w, LuauQuotas q);
    ~Impl();

    ModRuntime& mod_runtime(StrView mod_id);
    int get_or_create_mod_env(StrView mod_id);
    Expected<void, LuauError> compile_and_load_chunk(StrView chunk_name, StrView source) const;
    Expected<void, LuauError> run_loaded_chunk(StrView mod_id);
    Expected<void, LuauError> compile_and_run(StrView mod_id, StrView chunk_name, StrView source);
    void load_mod_save_from_world(StrView mod_id, ModRuntime& rt);
    bool persist_single_mod_save(StrView mod_id, ModRuntime& rt);
    u64 system_order_for(ModRuntime& rt) noexcept;
    void add_event_handler(StrId event_id, EventHandlerRef handler);
    void detach_mod_hooks(StrView mod_id, const ModRuntime& rt);
    void attach_mod_hooks(StrView mod_id, ModRuntime& rt);
    void connect_events();
    void clear_controls();
    void unref_mod_runtime(ModRuntime& rt) const;
    int invoke(StrView mod_id, int nargs, int nresults, bool callback = false,
               const LuauRuleContext* context = nullptr);
    int call_lua_ref(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context = nullptr);
    struct Script {
        StrView mod_id;
        StrView source;
    };
    class Batch;
    Expected<void, LuauError> activate(Span<const Script> scripts, const ControlActivation& activation,
                                       bool reload = false);
    // Lifecycle changes must reject before detaching refs or moving a runtime whose callbacks are live.
    [[nodiscard]] bool callbacks_live() const noexcept;
};

[[nodiscard]] inline LuauHost::Impl* get_host(lua_State* state) noexcept {
    return static_cast<LuauHost::Impl*>(lua_touserdata(state, lua_upvalueindex(1)));
}

int ecs_define_component(lua_State* state);
int ecs_set_component(lua_State* state);
int ecs_get_component(lua_State* state);

using LuauLibrary = std::initializer_list<std::pair<cstr, lua_CFunction>>;
void push_lib_table(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions);
void register_luau_ecs_bridge(lua_State* L, LuauHost::Impl* host);
void register_luau_mod_bridge(lua_State* L, LuauHost::Impl* host);
void register_luau_callbacks(lua_State* state, LuauHost::Impl* host);

} // namespace engine::sim
