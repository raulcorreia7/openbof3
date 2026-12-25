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

namespace sim {

struct LuauStructuredEvent {
    StrID name{};
    std::vector<std::pair<Str, LuauScalar>> fields;
    bool from_script = false;
};

struct ScriptHookEvent {
    StrID name{};
    std::vector<std::pair<Str, LuauScalar>> fields;
};

struct LuauHost::Impl {
    SimWorld& world;
    LuauReload* pending{};
    std::vector<byte> component_patch;
    [[nodiscard]] bool Valid(entt::entity entity) const {
        return pending ? pending->Valid(entity) : world.Registry().valid(entity);
    }
    [[nodiscard]] DynamicPodStorage& Storage() { return pending ? pending->Storage() : world.DynamicStorage(); }
    [[nodiscard]] RelationStore& Relations() { return pending ? pending->Relations() : world.Relations(); }
    LuauQuotas quotas{};
    usize bytes_allocated = 0;
    u64 interrupt_ticks = 0;
    bool interrupt_armed = false;

    lua_State* l = nullptr;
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
        StrID id{};
        i32 priority = 0;
        SystemFn fn;
        int fn_ref = LUA_NOREF;
    };

    // One scheduler override layer per owner/system. Empty replacement inherits lower layers.
    struct SavedSystemOverride {
        StrID id{};
        SystemFn replacement;
        Opt<bool> enabled;
        int fn_ref = LUA_NOREF;
    };

    struct SavedSystemWrapper {
        StrID id{};
        int fn_ref = LUA_NOREF;
        u64 mod_order = 0;
        u64 seq = 0;
    };

    struct SavedPriorityOverride {
        StrID id{};
        i32 priority = 0;
    };

    struct SystemWrapperRef {
        Str mod_id;
        int fn_ref = LUA_NOREF;
        u64 mod_order = 0;
        u64 seq = 0;
    };

    struct SavedRule {
        StrID owner{};
        StrID pipe_id{};
        StrID rule_id{};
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
        std::vector<SavedSystemWrapper> system_wrappers;
        std::vector<SavedPriorityOverride> priority_overrides;
        std::vector<SavedRule> registered_rules;
        std::vector<std::pair<StrID, int>> registered_events;
        // Validation may longjmp through a Luau C function. Keep owned strings off its stack.
        LuauOption pending_option;
        std::vector<LuauOption> options;
        ankerl::unordered_dense::map<Str, int> option_callbacks;
        ankerl::unordered_dense::map<Str, int> require_cache;
        std::vector<Str> require_stack;
    };

    struct EventHandlerRef {
        Str mod_id;
        int fn_ref = LUA_NOREF;
        u64 mod_order = 0;
        u64 seq = 0;
    };

    ankerl::unordered_dense::segmented_map<Str, ModRuntime, ModKeyHash, std::equal_to<>> mods;
    ankerl::unordered_dense::map<StrID, std::vector<EventHandlerRef>> event_handlers;
    ankerl::unordered_dense::map<StrID, std::vector<SystemWrapperRef>> system_wrappers;
    ankerl::unordered_dense::map<StrID, bool> wrapped_systems;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, LuauHostFn>> host_functions;
    ankerl::unordered_dense::map<Str, std::shared_ptr<const io::Mount>, ModKeyHash, std::equal_to<>> mod_mounts;
    std::vector<std::pair<Str, LuauScalar>> pending_event_fields;
    std::vector<std::pair<Str, f64>> pending_rule_params;
    ScriptEventHook script_event_hook;
    EventSubscription event_bridge;
    EventSubscription structured_event_bridge;
    EventSubscription script_hook_bridge;
    const LuauRuleContext* active_rule{};
    u64 next_system_order = 1;
    u64 save_revision = 0;
    // Callbacks must not mutate dispatch containers (systems, events, rules) they may be running inside.
    u32 callback_dispatch_depth = 0;
    std::shared_ptr<std::atomic<bool>> alive_token = std::make_shared<std::atomic<bool>>(true);

    explicit Impl(SimWorld& w, LuauQuotas q);
    ~Impl();

    ModRuntime& EnsureModRuntime(StrView mod_id);
    int GetOrCreateModEnv(StrView mod_id);
    Expected<void, LuauError> CompileAndLoadChunk(StrView chunk_name, StrView source) const;
    Expected<void, LuauError> RunLoadedChunk(StrView mod_id);
    Expected<void, LuauError> CompileAndRun(StrView mod_id, StrView chunk_name, StrView source);
    void LoadModSaveFromWorld(StrView mod_id, ModRuntime& rt);
    bool PersistSingleModSave(StrView mod_id, ModRuntime& rt);
    u64 SystemOrderFor(ModRuntime& rt) noexcept;
    void AddEventHandler(StrID event_id, EventHandlerRef handler);
    void AddSystemWrapper(StrID system_id, SystemWrapperRef wrapper);
    bool EnsureTrampoline(StrID system_id);
    void RunWrappedSystem(StrID system_id, entt::registry& reg, f64 dt, const SystemFn& base);
    void AttachHostTables(int env_ref);
    void InstallHostFunction(StrView table_name, StrView fn_name);
    void DetachModHooks(StrView mod_id, const ModRuntime& rt);
    void AttachModHooks(StrView mod_id, ModRuntime& rt);
    void ConnectEvents();
    void ConnectStructuredEvents();
    void ConnectScriptHook();
    void ClearControls();
    void UnrefModRuntime(ModRuntime& rt) const;
    int Invoke(StrView mod_id, int nargs, int nresults, bool callback = false,
               const LuauRuleContext* context = nullptr);
    int CallLuaRef(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context = nullptr);
    struct Script {
        StrView mod_id;
        StrView source;
    };
    class Batch;
    Expected<void, LuauError> Activate(Span<const Script> scripts, const ControlActivation& activation,
                                       bool reload = false);
    // Lifecycle changes must reject before detaching refs or moving a runtime whose callbacks are live.
    [[nodiscard]] bool CallbacksLive() const noexcept;
};

[[nodiscard]] inline LuauHost::Impl* GetHost(lua_State* state) noexcept {
    return static_cast<LuauHost::Impl*>(lua_touserdata(state, lua_upvalueindex(1)));
}

int EcsDefineComponent(lua_State* state);
int EcsSetComponent(lua_State* state);
int EcsGetComponent(lua_State* state);

using LuauLibrary = std::initializer_list<std::pair<cstr, lua_CFunction>>;
void PushLibTable(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions);
void RegisterLuauEcsBridge(lua_State* l, LuauHost::Impl* host);
void RegisterLuauModBridge(lua_State* l, LuauHost::Impl* host);
void RegisterLuauCallbacks(lua_State* state, LuauHost::Impl* host);

} // namespace sim
