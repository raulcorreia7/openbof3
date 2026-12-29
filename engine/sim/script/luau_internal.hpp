#pragma once

#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/luau_sandbox.hpp>
#include <engine/sim/runtime.hpp>

#include "luau_reload.hpp"

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <deque>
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

enum class LuauStage : u8 {
    Control = 0,
    Settings = 1,
    Data = 2,
};

struct LuauHost::Impl : luau_sandbox::QuotaState {
    SimRuntime& world;
    LuauReload* pending{};

    lua_State* l = nullptr;
    LuauStage stage = LuauStage::Control;
    bool in_on_load = false;
    u32 remote_call_depth = 0u;
    PrototypeDb prototypes{};
    ModSettingsStore settings{};
    PrototypeRegistryMap registry_map{};
    SimulationIdentity identity{};
    ConfigurationChangeData last_config_change{};
    ankerl::unordered_dense::map<Str, Str> active_mod_versions{};
    std::vector<std::pair<Str, core::SHA256Digest>> active_pack_digests{};
    ModGuiTree gui_tree{};
    u64 current_tick = 0u;
    bool nth_tick_system_registered = false;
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

    struct SavedRemoteInterface {
        Str name;
        ankerl::unordered_dense::map<Str, int> methods;
    };

    struct SavedCommand {
        Str name;
        Str help;
        int fn_ref = LUA_NOREF;
    };

    // Per-mod isolated environment registry refs and tracked C++ hooks for clean transactional hot-reload
    struct ModRuntime {
        int env_ref = LUA_NOREF;
        int storage_ref = LUA_NOREF;
        u64 reload_generation = 0;
        u64 system_order = 0;
        bool save_dirty = false;
        bool has_structured_storage = false;
        ankerl::unordered_dense::map<Str, Str, ModKeyHash, std::equal_to<>> save_kv;
        bool save_valid = true;
        int on_init_ref = LUA_NOREF;
        int on_load_ref = LUA_NOREF;
        int on_config_changed_ref = LUA_NOREF;
        int gui_click_ref = LUA_NOREF;
        int gui_value_changed_ref = LUA_NOREF;
        std::vector<std::pair<u64, int>> nth_tick_refs;
        std::vector<SavedRemoteInterface> registered_remotes;
        std::vector<SavedCommand> registered_commands;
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

    struct RemoteInterface {
        Str owner_mod;
        ankerl::unordered_dense::map<Str, int> methods;
    };

    struct RegisteredCommand {
        Str owner_mod;
        Str help;
        int fn_ref = LUA_NOREF;
    };

    struct NthTickHandlerRef {
        Str mod_id;
        u64 interval = 1u;
        int fn_ref = LUA_NOREF;
        u64 mod_order = 0u;
        u64 seq = 0u;
    };

    struct EventHandlerRef {
        Str mod_id;
        int fn_ref = LUA_NOREF;
        u64 mod_order = 0;
        u64 seq = 0;
    };

    struct FlatWrapEntry {
        Str mod_id;
        int fn_ref = LUA_NOREF;
    };

    struct FlatWrapChain {
        std::vector<FlatWrapEntry> entries;
    };

    struct ActiveWrapFrame {
        const FlatWrapChain* chain = nullptr;
        const SystemFn* base = nullptr;
        usize next_index = 0u;
        u64 token = 0u;
    };

    struct HostFnSlot {
        Str table_name;
        Str fn_name;
        LuauHostFn fn;
        u32 generation = 1u;
        bool alive = false;
    };

    struct PooledWrapStep {
        void* userdata = nullptr;
        int closure_ref = LUA_NOREF;
    };

    ankerl::unordered_dense::segmented_map<Str, ModRuntime, ModKeyHash, std::equal_to<>> mods;
    ankerl::unordered_dense::map<StrID, std::vector<EventHandlerRef>> event_handlers;
    u64 event_handlers_generation = 0u;
    ankerl::unordered_dense::map<StrID, std::vector<SystemWrapperRef>> system_wrappers;
    ankerl::unordered_dense::map<StrID, FlatWrapChain> flat_wrap_chains;
    core::SmallVector<ActiveWrapFrame, 4> active_wrap_frames;
    std::vector<PooledWrapStep> wrap_step_pool;
    usize wrap_step_depth = 0u;
    u64 next_wrap_token = 1u;
    ankerl::unordered_dense::map<StrID, bool> wrapped_systems;
    ankerl::unordered_dense::map<StrID, bool> wrap_override_systems;
    ankerl::unordered_dense::map<StrID, i32> base_system_priorities;
    ankerl::unordered_dense::map<Str, RemoteInterface> remote_interfaces;
    ankerl::unordered_dense::map<Str, RegisteredCommand> commands;
    std::vector<NthTickHandlerRef> nth_tick_handlers;
    u64 nth_tick_generation = 0u;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, LuauHostFn>> host_functions;
    std::deque<HostFnSlot> host_fn_slots;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, u32>> host_fn_slot_index;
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

    explicit Impl(SimRuntime& w, LuauQuotas q);
    ~Impl();

    ModRuntime& EnsureModRuntime(StrView mod_id);
    int GetOrCreateModEnv(StrView mod_id);
    Expected<void, LuauError> CompileAndLoadChunk(StrView chunk_name, StrView source) const;
    Expected<void, LuauError> RunLoadedChunk(StrView mod_id);
    Expected<void, LuauError> CompileAndRun(StrView mod_id, StrView chunk_name, StrView source);
    void LoadModSaveFromWorld(StrView mod_id, ModRuntime& rt);
    bool PersistSingleModSave(StrView mod_id, ModRuntime& rt);
    [[nodiscard]] Expected<std::vector<core::byte>, LuauError> EncodeModSave(StrView mod_id,
                                                                             const ModRuntime& rt) const;
    [[nodiscard]] Expected<void, LuauError> PersistSingleModSaveChecked(StrView mod_id, ModRuntime& rt);
    void SetStorageReadOnly(int storage_ref, bool readonly) const;
    void SyncNthTickSystem();
    void DispatchNthTick(u64 tick);
    void RecomputeIdentity();
    u64 SystemOrderFor(ModRuntime& rt) noexcept;
    void AddEventHandler(StrID event_id, EventHandlerRef handler);
    void AddSystemWrapper(StrID system_id, SystemWrapperRef wrapper);
    void RebuildFlatWrapChain(StrID system_id);
    bool EnsureTrampoline(StrID system_id);
    void RunWrappedSystem(StrID system_id, f64 dt, const SystemFn& base);
    [[nodiscard]] Opt<SystemFn> FindActiveReplacement(StrID system_id, StrView exclude_mod = {}) const;
    void SyncWrapOverride(StrID system_id, StrView exclude_mod = {});
    void RecordBasePriority(StrID system_id);
    void SyncSystemPriority(StrID system_id, StrView exclude_mod = {});
    [[nodiscard]] std::pair<u32, u32> EnsureHostFnSlot(StrView table_name, StrView fn_name, const LuauHostFn& fn,
                                                       bool bump_generation);
    void RetireHostFnSlot(StrView table_name, StrView fn_name);
    void AttachHostTables(int env_ref);
    void InstallHostFunction(StrView table_name, StrView fn_name);
    void DetachModHooks(StrView mod_id, const ModRuntime& rt);
    void AttachModHooks(StrView mod_id, ModRuntime& rt);
    void ConnectEvents();
    void ConnectStructuredEvents();
    void ConnectScriptHook();
    void ClearControls();
    void UnrefModRuntime(ModRuntime& rt) const;
    int Invoke(StrView mod_id, int nargs, int nresults, bool callback = false, const LuauRuleContext* context = nullptr,
               bool preserve_quota = false);
    int CallLuaRef(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context = nullptr);
    struct Script {
        StrView mod_id;
        StrView source;
    };
    struct AtomicStageState {
        PrototypeDb prototypes{};
        ModSettingsStore settings{};
        PrototypeRegistryMap registry_map{};
        SimulationIdentity identity{};
        ankerl::unordered_dense::map<Str, Str> mod_versions{};
        std::vector<std::pair<Str, core::SHA256Digest>> pack_digests{};
        bool startup_settings_changed = false;
    };
    class Batch;
    Expected<void, LuauError> Activate(Span<const Script> scripts, const ControlActivation& activation,
                                       bool reload = false, Opt<AtomicStageState> atomic_state = std::nullopt);
    // Lifecycle changes must reject before detaching refs or moving a runtime whose callbacks are live.
    [[nodiscard]] bool CallbacksLive() const noexcept;
};

[[nodiscard]] inline LuauHost::Impl* GetHost(lua_State* state) noexcept {
    return static_cast<LuauHost::Impl*>(lua_touserdata(state, lua_upvalueindex(1)));
}

inline void PushStrView(lua_State* state, StrView text) {
    lua_pushlstring(state, text.empty() ? "" : text.data(), text.size());
}

using LuauLibrary = std::initializer_list<std::pair<cstr, lua_CFunction>>;
void PushLibTable(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions);
void RegisterLuauModBridge(lua_State* l, LuauHost::Impl* host);
void RegisterLuauCallbacks(lua_State* state, LuauHost::Impl* host);
[[nodiscard]] Expected<void, LuauError> ValidateModSettingValue(const ModSettingSpec& spec,
                                                                const ModSettingValue& value);
[[nodiscard]] Expected<ModSettingsStore, LuauError>
BuildModSettingsFromPrototypes(const PrototypeDb& settings_db, const ModSettingValues& user_overrides);

} // namespace sim
