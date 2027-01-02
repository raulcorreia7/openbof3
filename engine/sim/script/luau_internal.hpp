#pragma once

#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/luau_sandbox.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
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

// Control scripts stage events and system edits transactionally; only a successful load commits.
class LuauReload {
public:
    explicit LuauReload(SimRuntime& runtime) : m_runtime(runtime) {}

    void Commit();
    void ExcludeSystem(StrID id);
    [[nodiscard]] bool HasSystem(StrID id) const;
    [[nodiscard]] bool RegisterSystem(StrID id);
    const ModSaveStore* restored{};
    ModSaveStore staged_saves{};

    std::vector<LuauNamedEvent> events;
    struct PendingStructuredEvent {
        StrID name{};
        std::vector<std::pair<Str, LuauScalar>> fields;
        bool from_script = false;
    };
    std::vector<PendingStructuredEvent> structured_events;
    std::vector<PendingStructuredEvent> hook_events;

private:
    SimRuntime& m_runtime;
    std::vector<StrID> m_removed;
    std::vector<StrID> m_added;
};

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

struct ModVm {
    luau_sandbox::QuotaState quota{};
    lua_State* root_l = nullptr;
    lua_State* thread_l = nullptr;
    int thread_ref = LUA_NOREF;
    Str mod_id{};

    ModVm() = default;
    ~ModVm() { Close(); }
    ModVm(const ModVm&) = delete;
    ModVm& operator=(const ModVm&) = delete;

    void Close() noexcept {
        if (root_l != nullptr) {
            lua_close(root_l);
            root_l = nullptr;
            thread_l = nullptr;
            thread_ref = LUA_NOREF;
        }
    }
};

struct LuauHost::Impl {
    LuauQuotas quotas{};
    SimRuntime& world;
    LuauReload* pending{};

    LuauStage stage = LuauStage::Control;
    bool in_on_load = false;
    u32 remote_call_depth = 0u;
    u64 rng_seed = 0u;
    bool has_rng_seed = false;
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
    std::vector<PrototypeRecord> pending_prototypes;
    std::vector<LuauError> rule_errors;

    StrView current_mod_id;

    struct SavedSystem {
        SimPhase phase = SimPhase::Sim;
        StrID id{};
        i32 priority = 0;
        SystemFn fn;
        int fn_ref = LUA_NOREF;
    };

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

    struct SavedTimer {
        u64 id = 0u;
        f64 interval_sec = 0.0;
        f64 remaining_sec = 0.0;
        bool repeating = false;
        int fn_ref = LUA_NOREF;
    };

    struct SavedGameHook {
        u64 handle = 0u;
        StrID name{};
        i32 priority = 0;
        u64 mod_order = 0u;
        u64 seq = 0u;
        int fn_ref = LUA_NOREF;
    };

    struct SavedProtoChangeListener {
        u64 handle = 0u;
        u64 mod_order = 0u;
        u64 seq = 0u;
        int fn_ref = LUA_NOREF;
    };

    struct ProtoChangeListenerRef {
        Str mod_id;
        u64 handle = 0u;
        u64 mod_order = 0u;
        u64 seq = 0u;
        int fn_ref = LUA_NOREF;
    };

    struct PooledWrapStep {
        void* userdata = nullptr;
        int closure_ref = LUA_NOREF;
    };

    struct ModRuntime {
        std::unique_ptr<ModVm> vm{};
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
        std::vector<SavedTimer> timers;
        std::vector<SavedGameHook> game_hooks;
        std::vector<SavedProtoChangeListener> proto_change_listeners;
        std::vector<SavedSystem> registered_systems;
        std::vector<SavedSystemOverride> system_overrides;
        std::vector<SavedSystemWrapper> system_wrappers;
        std::vector<SavedPriorityOverride> priority_overrides;
        std::vector<SavedRule> registered_rules;
        std::vector<std::pair<StrID, int>> registered_events;
        LuauOption pending_option;
        std::vector<LuauOption> options;
        ankerl::unordered_dense::map<Str, int> option_callbacks;
        ankerl::unordered_dense::map<Str, int> require_cache;
        std::vector<Str> require_stack;
        std::vector<PooledWrapStep> wrap_step_pool;
        usize wrap_step_depth = 0u;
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

    struct TimerEntry {
        Str mod_id;
        u64 id = 0u;
        f64 interval_sec = 0.0;
        f64 remaining_sec = 0.0;
        bool repeating = false;
        int fn_ref = LUA_NOREF;
    };

    struct GameHookEntry {
        Str mod_id;
        u64 handle = 0u;
        i32 priority = 0;
        u64 mod_order = 0u;
        u64 seq = 0u;
        int fn_ref = LUA_NOREF;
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

    ankerl::unordered_dense::segmented_map<Str, ModRuntime, ModKeyHash, std::equal_to<>> mods;
    ankerl::unordered_dense::map<StrID, std::vector<EventHandlerRef>> event_handlers;
    u64 event_handlers_generation = 0u;
    ankerl::unordered_dense::map<StrID, std::vector<SystemWrapperRef>> system_wrappers;
    ankerl::unordered_dense::map<StrID, FlatWrapChain> flat_wrap_chains;
    core::SmallVector<ActiveWrapFrame, 4> active_wrap_frames;
    u64 next_wrap_token = 1u;
    ankerl::unordered_dense::map<StrID, bool> wrapped_systems;
    ankerl::unordered_dense::map<StrID, bool> wrap_override_systems;
    ankerl::unordered_dense::map<StrID, i32> base_system_priorities;
    ankerl::unordered_dense::map<Str, RemoteInterface> remote_interfaces;
    ankerl::unordered_dense::map<Str, RegisteredCommand> commands;
    std::vector<NthTickHandlerRef> nth_tick_handlers;
    u64 nth_tick_generation = 0u;
    bool timer_system_registered = false;
    u64 next_timer_id = 1u;
    u64 timer_generation = 0u;
    std::vector<TimerEntry> active_timers;
    u64 next_hook_handle = 1u;
    u64 game_hooks_generation = 0u;
    ankerl::unordered_dense::map<StrID, std::vector<GameHookEntry>> game_hooks;
    u64 next_proto_change_handle = 1u;
    u64 proto_change_listeners_generation = 0u;
    std::vector<ProtoChangeListenerRef> proto_change_listeners;
    bool prototype_change_dispatching = false;
    bool prototype_change_pending = false;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, LuauHostFn>> host_functions;
    std::deque<HostFnSlot> host_fn_slots;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, u32>> host_fn_slot_index;
    ankerl::unordered_dense::map<Str, std::shared_ptr<const io::Mount>, ModKeyHash, std::equal_to<>> mod_mounts;
    std::vector<std::pair<Str, LuauScalar>> pending_event_fields;
    std::vector<std::pair<Str, f64>> pending_rule_params;
    ScriptEventHook script_event_hook;
    PrototypeChangeHook prototype_change_hook;
    u64 last_synced_prototype_generation = 0u;
    EventSubscription event_bridge;
    EventSubscription structured_event_bridge;
    EventSubscription script_hook_bridge;
    const LuauRuleContext* active_rule{};
    u64 next_system_order = 1;
    u64 save_revision = 0;
    u32 callback_dispatch_depth = 0;
    std::shared_ptr<std::atomic<bool>> alive_token = std::make_shared<std::atomic<bool>>(true);

    explicit Impl(SimRuntime& w, LuauQuotas q);
    ~Impl();

    ModRuntime& EnsureModRuntime(StrView mod_id);
    lua_State* EnsureModVm(StrView mod_id);
    [[nodiscard]] lua_State* FindModState(StrView mod_id) const noexcept;
    [[nodiscard]] ModVm* FindModVm(StrView mod_id) const noexcept;
    [[nodiscard]] const io::Mount* CurrentModMount() const noexcept;
    [[nodiscard]] usize PackReadLimit() const noexcept;
    [[nodiscard]] u64 DerivedRngSeed(StrView mod_id) const noexcept;
    Expected<void, LuauError> CompileAndLoadChunk(lua_State* th, StrView chunk_name, StrView source) const;
    Expected<void, LuauError> RunLoadedChunk(StrView mod_id, lua_State* th);
    Expected<void, LuauError> CompileAndRun(StrView mod_id, StrView chunk_name, StrView source);
    void LoadModSaveFromWorld(StrView mod_id, ModRuntime& rt);
    bool PersistSingleModSave(StrView mod_id, ModRuntime& rt);
    [[nodiscard]] Expected<std::vector<core::byte>, LuauError> EncodeModSave(StrView mod_id,
                                                                             const ModRuntime& rt) const;
    [[nodiscard]] Expected<void, LuauError> PersistSingleModSaveChecked(StrView mod_id, ModRuntime& rt);
    void SetStorageReadOnly(lua_State* th, int storage_ref, bool readonly) const;
    void SyncNthTickSystem();
    void DispatchNthTick(u64 tick);
    void SyncTimerSystem();
    void AdvanceTimers(f64 dt);
    void AddGameHookEntry(StrID hook_id, GameHookEntry entry);
    void AddProtoChangeListener(ProtoChangeListenerRef listener);
    void DispatchProtoChangeListeners(u64 generation);
    [[nodiscard]] std::pair<f64, bool> InvokeGameHookImpl(StrID hook_id, f64 value, StrView tag);
    void RecomputeIdentity();
    bool CommitLivePrototypeChanges();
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
    void AttachHostTables(lua_State* th);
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

namespace internal {

inline constexpr usize kLuauErrorBufBytes = 512u;
inline constexpr u32 kStorageMagic = 0x4754534Cu; // "LSTG" little-endian
using SaveKvEntries = ankerl::unordered_dense::map<Str, Str, ModKeyHash, std::equal_to<>>;

// Copies error message into a stack buffer before luaL_error longjmps (no C++ destructors skipped on Str).
[[noreturn]] inline void RaiseLuauError(lua_State* state, StrView message) {
    char buf[kLuauErrorBufBytes];
    const usize n = std::min(message.size(), sizeof(buf) - 1u);
    if (n > 0u) message.copy(buf, n);
    buf[n] = '\0';
    luaL_error(state, "%s", buf);
}

void AppendLengthPrefixed(std::vector<core::byte>& out, core::StrView text);

[[nodiscard]] bool ClassifyLuaTable(lua_State* l, int abs_idx, bool empty_is_array, bool check_null_keys, cstr context,
                                    bool& is_array, int& array_len, Str& err_out);

[[nodiscard]] LuauHost::Impl& RegistrationHost(lua_State* state, cstr api);
[[nodiscard]] i32 CheckedPriority(lua_State* state, int index);
void CallOne(LuauHost::Impl& host, StrView mod, int fn_ref, f64 value);
void CallOneStructured(LuauHost::Impl& host, StrView mod, int fn_ref, Span<const std::pair<Str, LuauScalar>> fields);
void PushLuauScalar(lua_State* state, const LuauScalar& value);
void PushEventTable(lua_State* state, Span<const std::pair<Str, LuauScalar>> fields);
void PushEventTableViews(lua_State* state, Span<const std::pair<StrView, LuauScalar>> fields);
[[nodiscard]] int RegistrationResult(lua_State* state, bool ok, int ref = LUA_NOREF);

[[nodiscard]] SystemFn MakeSystem(LuauHost::Impl& host, int ref);
[[nodiscard]] bool ApplySystemOverride(LuauHost::Impl& host, LuauHost::Impl::ModRuntime& rt, StrID id, bool enabled,
                                       int ref = LUA_NOREF);

int LuauSafeRequire(lua_State* l);
[[nodiscard]] bool IsBuiltinCapabilityNamespace(StrView table_name) noexcept;
void RegisterLuauCapabilities(lua_State* l, LuauHost::Impl* host);
void RegisterLuauDataBridge(lua_State* l, LuauHost::Impl* host);
void RegisterLuauGuiBridge(lua_State* l, LuauHost::Impl* host);
void RegisterLuauCommands(lua_State* state, LuauHost::Impl* host);
void RegisterLuauRules(lua_State* state, LuauHost::Impl* host);
void RegisterLuauSystems(lua_State* state, LuauHost::Impl* host);

[[nodiscard]] Str EncodeLegacyKv(const SaveKvEntries& entries);
[[nodiscard]] bool DecodeLegacyKv(ByteSpan blob, SaveKvEntries& output);
[[nodiscard]] bool EncodeVersionedStorage(lua_State* l, int storage_idx, const SaveKvEntries& kv,
                                          std::vector<core::byte>& out, Str& err);
[[nodiscard]] bool DecodeVersionedStorage(lua_State* l, ByteSpan blob, SaveKvEntries& out_kv, int storage_ref);
[[nodiscard]] bool StorageDiffersFromKv(lua_State* l, int abs_idx, const SaveKvEntries& kv);
void ClearLuaTable(lua_State* l, int abs_idx);
void SetTableReadOnlyRecursive(lua_State* l, int abs_idx, bool readonly,
                               ankerl::unordered_dense::set<const void*>& seen);
[[nodiscard]] int PushActiveStorageTable(lua_State* l, const LuauHost::Impl::ModRuntime& rt);

} // namespace internal

} // namespace sim
