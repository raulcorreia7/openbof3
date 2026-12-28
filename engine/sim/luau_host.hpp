#pragma once

// Persistent sandboxed Luau 0.751 scripting host, Factorio three-stage mod loader
// (Stage 0 Settings -> Stage 1 Data -> Stage 2 Control), atomic publication, and .d.luau emitter.

#include <engine/core/math.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_gui.hpp>
#include <engine/sim/runtime.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace io {
class Mount;
class Vfs;
} // namespace io

namespace sim {

using core::Expected;
using core::f64;
using core::FrameArena;
using core::i32;
using core::i64;
using core::Opt;
using core::Span;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::VirtualArena;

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
    Str version;
    core::SHA256Digest content_sha256{};
    Str settings_luau;
    Str settings_updates_luau;
    Str settings_final_fixes_luau;
    Str data_luau;
    Str data_updates_luau;
    Str data_final_fixes_luau;
    Str control_luau;
};

enum class ModSettingScope : u8 {
    Startup = 0,
    RuntimeGlobal = 1,
    RuntimePerUser = 2,
};

enum class ModSettingKind : u8 {
    Bool = 0,
    Int = 1,
    Double = 2,
    String = 3,
};

using ModSettingValue = std::variant<bool, i64, f64, Str>;
using ModSettingValues = ankerl::unordered_dense::map<Str, ModSettingValue>;

struct ModSettingSpec {
    Str id;
    Str owner_mod;
    ModSettingScope scope = ModSettingScope::Startup;
    ModSettingKind kind = ModSettingKind::Bool;
    ModSettingValue default_value{false};
    Opt<f64> min_value{};
    Opt<f64> max_value{};
    std::vector<Str> allowed_values{};
    Str order{};
};

struct ModSettingsStore {
    std::vector<ModSettingSpec> specs{};
    ModSettingValues startup_values{};
    ModSettingValues runtime_global_values{};
    ModSettingValues runtime_per_user_values{};
    bool startup_frozen = false;

    [[nodiscard]] const ModSettingSpec* FindSpec(StrView id) const noexcept;
    [[nodiscard]] const ModSettingValue* FindStartup(StrView id) const noexcept;
    [[nodiscard]] const ModSettingValue* FindRuntimeGlobal(StrView id) const noexcept;
    [[nodiscard]] const ModSettingValue* FindRuntimePerUser(StrView id) const noexcept;
    [[nodiscard]] std::vector<core::byte> CanonicalStartupBytes() const;
    [[nodiscard]] std::vector<core::byte> CanonicalRuntimeGlobalBytes() const;
    void Clear() noexcept;
};

struct PrototypeCollision {
    Str category;
    Str id;
    Str previous_owner;
    Str new_owner;
};

struct PrototypeRegistryEntry {
    Str category;
    Str string_id;
    u32 numeric_id = 0u;
    bool active = true;
};

class PrototypeDb;

// Stable string-ID -> numeric-ID mapping preserved across mod additions and removals.
class PrototypeRegistryMap {
public:
    void SyncFromPrototypes(const PrototypeDb& db);

    [[nodiscard]] Opt<u32> FindNumericId(StrView category, StrView string_id) const noexcept;
    [[nodiscard]] Opt<StrView> FindStringId(StrView category, u32 numeric_id) const noexcept;
    [[nodiscard]] bool IsActive(StrView category, StrView string_id) const noexcept;
    [[nodiscard]] usize ActiveCount() const noexcept;
    [[nodiscard]] usize TotalCount() const noexcept;
    [[nodiscard]] std::vector<PrototypeRegistryEntry> Entries() const;
    [[nodiscard]] std::vector<core::byte> CanonicalBytes() const;
    [[nodiscard]] core::SHA256Digest Digest() const;
    void Clear() noexcept;

private:
    struct CategoryTable {
        u32 next_id = 1u;
        ankerl::unordered_dense::map<Str, u32> str_to_num{};
        ankerl::unordered_dense::map<u32, Str> num_to_str{};
        ankerl::unordered_dense::map<Str, bool> active{};
    };

    ankerl::unordered_dense::map<Str, CategoryTable> m_categories{};
};

struct ModChangeEntry {
    Str mod_id;
    Opt<Str> old_version{};
    Opt<Str> new_version{};
};

struct ConfigurationChangeData {
    std::vector<ModChangeEntry> mod_changes{};
    bool startup_settings_changed = false;
};

struct ModCommandInfo {
    Str name;
    Str help;
    Str owner_mod;
};

enum class PrototypeNodeKind : u8 {
    Nil = 0,
    Bool,
    Number,
    String,
    Array,
    Table,
};

struct PrototypeNode {
    PrototypeNodeKind kind = PrototypeNodeKind::Nil;
    bool bool_value = false;
    f64 number_value = 0.0;
    // Byte slice into PrototypeTree::string_pool for String nodes.
    u32 str_offset = 0u;
    u32 str_length = 0u;
    // Element slice into PrototypeTree::array_items (Array) or PrototypeTree::table_entries (Table).
    u32 child_offset = 0u;
    u32 child_count = 0u;
};

struct PrototypeTableEntry {
    u32 key_offset = 0u;
    u32 key_length = 0u;
    u32 value_node = 0u;
};

// Contiguous flat arena storing nested tables and arrays inside a PrototypeRecord without node-based maps.
struct PrototypeTree {
    std::vector<PrototypeNode> nodes{};
    std::vector<u32> array_items{};
    std::vector<PrototypeTableEntry> table_entries{};
    Str string_pool{};

    void Clear() noexcept {
        nodes.clear();
        array_items.clear();
        table_entries.clear();
        string_pool.clear();
    }

    [[nodiscard]] bool Empty() const noexcept { return nodes.empty(); }
    [[nodiscard]] StrView ReadString(u32 offset, u32 length) const noexcept;
    [[nodiscard]] StrView NodeString(const PrototypeNode& node) const noexcept;
    [[nodiscard]] StrView EntryKey(const PrototypeTableEntry& entry) const noexcept;
    [[nodiscard]] const PrototypeNode* NodeAt(u32 index) const noexcept;
    [[nodiscard]] Span<const u32> ArrayItems(const PrototypeNode& node) const noexcept;
    [[nodiscard]] Span<const PrototypeTableEntry> TableEntries(const PrototypeNode& node) const noexcept;
    [[nodiscard]] const PrototypeNode* FindField(u32 table_node_index, StrView key) const noexcept;
    [[nodiscard]] Opt<u32> FindFieldIndex(u32 table_node_index, StrView key) const noexcept;
    void AppendString(StrView text, u32& out_offset, u32& out_length);
    [[nodiscard]] u32 CloneSubtreeFrom(const PrototypeTree& src, u32 src_node_index);
};

struct PrototypeRecord {
    Str category;
    Str id;
    ankerl::unordered_dense::map<Str, f64> numbers;
    ankerl::unordered_dense::map<Str, Str> strings;
    ankerl::unordered_dense::map<Str, bool> flags;
    // Top-level nested table/array fields map field name -> root node index in `tree`.
    ankerl::unordered_dense::map<Str, u32> nested;
    PrototypeTree tree{};

    // Indices into writers record the last pack that replaced this row or patched a field.
    std::vector<Str> writers;
    Opt<usize> replacement;
    ankerl::unordered_dense::map<Str, usize> edits;
    [[nodiscard]] StrView Writer(StrView field) const;
    [[nodiscard]] Opt<u32> FindNestedIndex(StrView field) const noexcept;
    [[nodiscard]] const PrototypeNode* FindNested(StrView field) const noexcept;
};

// Uncapped Stage-1 prototype database populated by data.luau -> data-updates.luau -> data-final-fixes.luau.
class PrototypeDb {
public:
    PrototypeDb();
    ~PrototypeDb();
    PrototypeDb(const PrototypeDb&);
    PrototypeDb& operator=(const PrototypeDb&);
    PrototypeDb(PrototypeDb&&) noexcept;
    PrototypeDb& operator=(PrototypeDb&&) noexcept;

    void Upsert(PrototypeRecord record, StrView writer = {});
    bool Patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer = {});
    bool Remove(StrView category, StrView id);
    [[nodiscard]] const PrototypeRecord* find(StrView category, StrView id) const noexcept;
    [[nodiscard]] usize Count(StrView category) const noexcept;
    [[nodiscard]] std::vector<Str> Categories() const;
    [[nodiscard]] std::vector<Str> Ids(StrView category) const;
    [[nodiscard]] usize TotalCount() const noexcept;
    [[nodiscard]] Span<const PrototypeCollision> Collisions() const noexcept;
    void Freeze() noexcept;
    [[nodiscard]] bool Frozen() const noexcept;
    void clear();

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

// Zero-alloc inline/FrameArena-backed tag for LuauRuleContext.
class RuleTag {
public:
    static constexpr usize kInlineCapacity = 64u;

    RuleTag() noexcept = default;
    RuleTag(const char* text) noexcept;
    RuleTag(StrView text) noexcept;
    RuleTag(const Str& text) noexcept;

    void BindArena(core::VirtualArena* arena) noexcept { m_arena = arena; }

    void assign(StrView text) noexcept;

    [[nodiscard]] const char* data() const noexcept { return m_ext != nullptr ? m_ext : m_inline.data(); }
    [[nodiscard]] usize size() const noexcept { return m_len; }
    [[nodiscard]] bool empty() const noexcept { return m_len == 0u; }
    [[nodiscard]] StrView View() const noexcept { return StrView{data(), m_len}; }
    operator StrView() const noexcept { return View(); }

private:
    std::array<char, kInlineCapacity> m_inline{};
    const char* m_ext = nullptr;
    usize m_len = 0;
    core::VirtualArena* m_arena = nullptr;
};

// Zero-alloc inline/FrameArena-backed key/value parameter list for LuauRuleContext.
class RuleParamList {
public:
    static constexpr usize kInlineEntries = 16u;
    static constexpr usize kInlineKeyBytes = 384u;

    struct Entry {
        StrView first;
        f64 second = 0.0;
    };

    RuleParamList() noexcept = default;
    RuleParamList(std::initializer_list<std::pair<StrView, f64>> init) noexcept;

    RuleParamList(const RuleParamList&) = delete;
    RuleParamList& operator=(const RuleParamList&) = delete;
    RuleParamList(RuleParamList&&) = delete;
    RuleParamList& operator=(RuleParamList&&) = delete;

    void BindArena(core::VirtualArena* arena) noexcept { m_arena = arena; }
    void reserve(usize /*capacity*/) noexcept {}
    void clear() noexcept {
        m_count = 0;
        m_key_used = 0;
    }

    void insert_or_assign(StrView key, f64 value) noexcept;
    [[nodiscard]] const Entry* Find(StrView key) const noexcept;

    [[nodiscard]] usize size() const noexcept { return m_count; }
    [[nodiscard]] bool empty() const noexcept { return m_count == 0u; }
    [[nodiscard]] const Entry* begin() const noexcept { return Data(); }
    [[nodiscard]] const Entry* end() const noexcept { return Data() + m_count; }

private:
    [[nodiscard]] Entry* Data() noexcept { return m_spill != nullptr ? m_spill : m_inline.data(); }
    [[nodiscard]] const Entry* Data() const noexcept { return m_spill != nullptr ? m_spill : m_inline.data(); }
    [[nodiscard]] StrView StoreKey(StrView key) noexcept;

    std::array<Entry, kInlineEntries> m_inline{};
    std::array<char, kInlineKeyBytes> m_key_buf{};
    Entry* m_spill = nullptr;
    core::VirtualArena* m_arena = nullptr;
    usize m_count = 0;
    usize m_capacity = kInlineEntries;
    usize m_key_used = 0;
};

// Shared C++/Luau rule context for RulePipeline<LuauRuleContext> (zero heap allocations).
struct LuauRuleContext {
    f64 value = 0.0;
    RuleTag tag{};
    RuleParamList params{};
};

// Generic named event for EventQueue <-> Luau bridge.
struct LuauNamedEvent {
    StrID name{};
    f64 payload = 0.0;
};

using LuauScalar = std::variant<std::monostate, bool, f64, Str>;
using LuauHostFn = std::function<Expected<std::vector<LuauScalar>, Str>(StrView mod_id, Span<const LuauScalar> args)>;
using ScriptEventHook = std::function<void(StrID name, Span<const std::pair<Str, LuauScalar>> fields, bool immediate)>;

class LuauHost;

struct ControlActivation {
    LuauHost* previous{};
    const ModSaveStore* restored{};
    // Called after all scripts succeed, before any changes reach the world.
    std::function<Expected<void, LuauError>()> validate;
};

class LuauHost {
public:
    explicit LuauHost(SimRuntime& runtime, LuauQuotas quotas = {});
    ~LuauHost();

    LuauHost(const LuauHost&) = delete;
    LuauHost& operator=(const LuauHost&) = delete;

    // Discard script environments and their registrations, keeping the world and quotas.
    void Reset();

    // Exposes a sandboxed host function inside every mod environment under table_name.fn_name.
    void RegisterHostFunction(StrView table_name, StrView fn_name, LuauHostFn fn);

    // Associates a read-only VFS mount with a mod_id for cycle-checked intra-pack require().
    void SetModMount(StrView mod_id, std::shared_ptr<const io::Mount> mount);

    // Observes events emitted or triggered by scripts via events.emit / events.trigger.
    void SetScriptEventHook(ScriptEventHook hook);

    // Dispatches a structured event immediately to all Luau subscribers without invoking ScriptEventHook.
    void DispatchEvent(StrID name, Span<const std::pair<StrView, LuauScalar>> fields);

    // Evaluates a sandboxed Luau chunk inside a mod's isolated environment.
    [[nodiscard]] Expected<void, LuauError> EvalModChunk(StrView mod_id, StrView chunk_name, StrView source);

    // Factorio Stage 0 (Settings): runs settings.luau -> settings-updates.luau -> settings-final-fixes.luau.
    // Reading user setting values during Stage 0 is forbidden. Startup settings freeze before Stage 1.
    [[nodiscard]] Expected<void, LuauError> RunStage0Settings(Span<const ModScriptSet> ordered_mods,
                                                              const ModSettingValues& user_overrides = {});

    // Factorio Stage 1 (Data): runs data.luau -> data-updates.luau -> data-final-fixes.luau in pack order.
    [[nodiscard]] Expected<void, LuauError> RunStage1Data(Span<const ModScriptSet> ordered_mods);
    [[nodiscard]] Expected<void, LuauError> RunStage1Data(const PrototypeDb& base_prototypes,
                                                          Span<const ModScriptSet> ordered_mods);

    // Factorio Stage 2 (Runtime): runs control.luau per pack with isolated saves.mods[mod_id].
    [[nodiscard]] Expected<void, LuauError> RunStage2Control(Span<const ModScriptSet> ordered_mods,
                                                             const ControlActivation& activation = {});

    // Runs Stage 0 Settings -> Stage 1 Data -> Registry ID mapping -> Stage 2 Control validation and
    // atomically publishes settings, frozen prototypes, registry map, SimulationIdentity, and control scripts.
    // On any failure, leaves previous live state 100% untouched.
    [[nodiscard]] Expected<void, LuauError> RunAllStagesAtomic(const PrototypeDb& base_prototypes,
                                                               Span<const ModScriptSet> ordered_mods,
                                                               const ModSettingValues& setting_values = {},
                                                               const ControlActivation& activation = {});

    // Live hot-reload (< 5 ms) of a single mod's control script preserving saves.mods[mod_id] and world state.
    // Transactional: safely rolls back to the previous live environment, hooks, rules, and saves on syntax or runtime
    // error.
    [[nodiscard]] Expected<void, LuauError> ReloadMod(StrView mod_id, StrView new_control_source);

    // Reload from an explicit mount table. No host paths or persistent I/O state.
    [[nodiscard]] Expected<void, LuauError> ReloadModFromFile(StrView mod_id, const io::Vfs& files, StrView path);

    [[nodiscard]] u64 ReloadGeneration(StrView mod_id) const noexcept;

    // Lifecycle hooks for Stage 2 control scripts.
    [[nodiscard]] Expected<void, LuauError> DispatchOnInit();
    [[nodiscard]] Expected<void, LuauError> DispatchOnLoad();
    [[nodiscard]] Expected<void, LuauError> DispatchOnConfigurationChanged(const ConfigurationChangeData& diff);
    [[nodiscard]] const ConfigurationChangeData& LastConfigurationChange() const noexcept;

    [[nodiscard]] u64 CurrentTick() const noexcept;
    void SetCurrentTick(u64 tick) noexcept;

    // Command execution and introspection.
    [[nodiscard]] Expected<Str, LuauError> ExecuteCommand(StrView name, StrView arg = {});
    [[nodiscard]] std::vector<ModCommandInfo> Commands() const;

    // Pure-data ModGuiTree access and generation-checked event dispatch.
    [[nodiscard]] const ModGuiTree& GuiTree() const noexcept;
    [[nodiscard]] Expected<bool, LuauError> DispatchGuiEvent(const ModGuiEvent& event);

    // Settings, registry map, and SimulationIdentity accessors.
    [[nodiscard]] const ModSettingsStore& Settings() const noexcept;
    [[nodiscard]] Expected<void, LuauError> SetRuntimeGlobalSetting(StrView id, ModSettingValue value);
    [[nodiscard]] Expected<void, LuauError> SetRuntimePerUserSetting(StrView id, ModSettingValue value);
    [[nodiscard]] const PrototypeRegistryMap& RegistryMap() const noexcept;
    [[nodiscard]] const SimulationIdentity& Identity() const noexcept;

    // Seeds the deterministic sandbox math.random stream.
    void SeedRng(u64 seed) noexcept;

    // Returns and clears the oldest diagnostic from a failed or quarantined Luau rule.
    [[nodiscard]] Opt<LuauError> TakeRuleError();

    // A copy keeps menu state independent of registry references across script reload.
    [[nodiscard]] std::vector<LuauOption> Options(StrView mod_id) const;
    [[nodiscard]] Expected<Str, LuauError> ActivateOption(StrView mod_id, StrView id, i32 value = 0);

    // Flushes all live mod save tables and structured storage into SimRuntime::ModSaves().
    void PersistModSaves();
    [[nodiscard]] Expected<void, LuauError> TryPersistModSaves();
    [[nodiscard]] Expected<std::vector<core::byte>, LuauError> SerializeModStorage(StrView mod_id) const;
    // Refresh live saves.get() and storage after restoring a state snapshot.
    void RestoreModSaves();
    // Monotonic count of committed live save changes since construction.
    [[nodiscard]] u64 SaveRevision() const noexcept;

    [[nodiscard]] PrototypeDb& Prototypes() noexcept;
    [[nodiscard]] const PrototypeDb& Prototypes() const noexcept;
    [[nodiscard]] usize MemoryUsed() const noexcept;

    // Emits strict .d.luau definitions for the sandbox API.
    [[nodiscard]] static Str EmitDts(const SimRuntime& runtime, StrView module_title = "Engine SDK");

    // Emits Markdown scripting documentation covering sandbox APIs.
    [[nodiscard]] static Str EmitScriptDocsMarkdown(const SimRuntime& runtime, StrView module_title = "Engine SDK");

    // Validates Luau source syntax using Luau's Ast parser.
    [[nodiscard]] static Expected<void, LuauError> ValidateLuauSyntax(StrView source);

    struct Impl;

private:
    core::HeapBox<Impl> m_impl;
};

} // namespace sim
