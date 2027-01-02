#pragma once

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_gui.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <functional>
#include <initializer_list>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace core::memory {
class Arena;
} // namespace core::memory

namespace core {
using VirtualArena = memory::Arena;
} // namespace core

namespace io {
class Mount;
class Vfs;
} // namespace io

namespace sim {

struct ModSaveStore;
class SimRuntime;
struct SimulationIdentity;

using core::Expected;
using core::f64;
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

inline constexpr usize kDefaultLuauMaxMemoryBytes = 0u;          // 0 = unbounded
inline constexpr u64 kDefaultLuauMaxInterruptTicks = 0u;         // 0 = unbounded (set > 0 for watchdog)
inline constexpr usize kDefaultLuauMaxScriptBytes = 0u;          // 0 = unbounded
inline constexpr u32 kDefaultLuauMaxFailures = 0u;               // 0 = unbounded
inline constexpr usize kDefaultLuauMaxScripts = 0u;              // 0 = unbounded
inline constexpr usize kDefaultLuauMaxAggregateSourceBytes = 0u; // 0 = unbounded
inline constexpr usize kDefaultLuauMaxStorageBytes = 0u;         // 0 = unbounded

struct LuauQuotas {
    usize max_memory_bytes = kDefaultLuauMaxMemoryBytes;
    u64 max_interrupt_ticks = kDefaultLuauMaxInterruptTicks;
    usize max_script_bytes = kDefaultLuauMaxScriptBytes;
    u32 max_failures = kDefaultLuauMaxFailures;
    usize max_scripts = kDefaultLuauMaxScripts;
    usize max_aggregate_source_bytes = kDefaultLuauMaxAggregateSourceBytes;
    usize max_storage_bytes = kDefaultLuauMaxStorageBytes;

    [[nodiscard]] static constexpr LuauQuotas EnhancedCompat() noexcept { return LuauQuotas{}; }
};

using LuauLimits = LuauQuotas;

struct MountedScriptPack {
    Str mod_id;
    std::shared_ptr<const io::Mount> files;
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
    [[nodiscard]] Expected<void, Str> Deserialize(core::ByteSpan encoded);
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
    bool Restore(StrView category, StrView id);
    bool RestoreAll();
    void CaptureBaseline();
    [[nodiscard]] PrototypeDb BeginDataStage() const;
    [[nodiscard]] bool SharesCategory(const PrototypeDb& other, StrView category) const;
    [[nodiscard]] const PrototypeRecord* find(StrView category, StrView id) const noexcept;
    [[nodiscard]] usize Count(StrView category) const noexcept;
    [[nodiscard]] std::vector<Str> Categories() const;
    [[nodiscard]] std::vector<Str> Ids(StrView category) const;
    [[nodiscard]] usize TotalCount() const noexcept;
    [[nodiscard]] u64 Generation() const noexcept;
    [[nodiscard]] Span<const PrototypeCollision> Collisions() const noexcept;
    void Freeze() noexcept;
    void Unfreeze();
    [[nodiscard]] bool Frozen() const noexcept;
    [[nodiscard]] Expected<std::vector<core::byte>, Str> SerializeLiveMutations() const;
    [[nodiscard]] Expected<void, Str> DeserializeLiveMutations(core::ByteSpan encoded);
    void clear();

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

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

struct LuauRuleContext {
    f64 value = 0.0;
    RuleTag tag{};
    RuleParamList params{};
};

struct LuauNamedEvent {
    StrID name{};
    f64 payload = 0.0;
};

using LuauScalar = std::variant<std::monostate, bool, f64, Str>;
using LuauHostFn = std::function<Expected<std::vector<LuauScalar>, Str>(StrView mod_id, Span<const LuauScalar> args)>;
using ScriptEventHook = std::function<void(StrID name, Span<const std::pair<Str, LuauScalar>> fields, bool immediate)>;
using PrototypeChangeHook = std::function<void(const PrototypeDb& prototypes, u64 generation)>;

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

    void Reset();

    void RegisterHostFunction(StrView table_name, StrView fn_name, LuauHostFn fn);

    void SetModMount(StrView mod_id, std::shared_ptr<const io::Mount> mount);

    void SetScriptEventHook(ScriptEventHook hook);
    void SetPrototypesChangedHook(PrototypeChangeHook hook);

    // Does not invoke ScriptEventHook.
    void DispatchEvent(StrID name, Span<const std::pair<StrView, LuauScalar>> fields);

    // Invokes registered game_hooks handlers in deterministic priority/mod order.
    [[nodiscard]] std::pair<f64, bool> InvokeGameHook(StrView hook_name, f64 value = 0.0, StrView tag = {});

    [[nodiscard]] Expected<void, LuauError> EvalModChunk(StrView mod_id, StrView chunk_name, StrView source);

    // Startup settings freeze before Stage 1; reading user values during Stage 0 is forbidden.
    [[nodiscard]] Expected<void, LuauError> RunStage0Settings(Span<const ModScriptSet> ordered_mods,
                                                              const ModSettingValues& user_overrides = {});

    [[nodiscard]] Expected<void, LuauError> RunStage1Data(Span<const ModScriptSet> ordered_mods);
    [[nodiscard]] Expected<void, LuauError> RunStage1Data(const PrototypeDb& base_prototypes,
                                                          Span<const ModScriptSet> ordered_mods);

    [[nodiscard]] Expected<void, LuauError> RunStage2Control(Span<const ModScriptSet> ordered_mods,
                                                             const ControlActivation& activation = {});

    // Atomic: leaves live state untouched on failure.
    [[nodiscard]] Expected<void, LuauError> RunAllStagesAtomic(const PrototypeDb& base_prototypes,
                                                               Span<const ModScriptSet> ordered_mods,
                                                               const ModSettingValues& setting_values = {},
                                                               const ControlActivation& activation = {});

    // Replace the pack mounts, data stages and controls as one generation.
    [[nodiscard]] Expected<void, LuauError> RunMountedStagesAtomic(const PrototypeDb& base_prototypes,
                                                                   Span<const MountedScriptPack> ordered_packs);

    // Transactional single-mod reload preserving saves.mods[mod_id] and world state.
    [[nodiscard]] Expected<void, LuauError> ReloadMod(StrView mod_id, StrView new_control_source);

    [[nodiscard]] Expected<void, LuauError> ReloadModFromFile(StrView mod_id, const io::Vfs& files, StrView path);

    [[nodiscard]] u64 ReloadGeneration(StrView mod_id) const noexcept;

    [[nodiscard]] Expected<void, LuauError> DispatchOnInit();
    [[nodiscard]] Expected<void, LuauError> DispatchOnLoad();
    [[nodiscard]] Expected<void, LuauError> DispatchOnConfigurationChanged(const ConfigurationChangeData& diff);
    [[nodiscard]] const ConfigurationChangeData& LastConfigurationChange() const noexcept;

    [[nodiscard]] u64 CurrentTick() const noexcept;
    void SetCurrentTick(u64 tick) noexcept;

    [[nodiscard]] Expected<Str, LuauError> ExecuteCommand(StrView name, StrView arg = {});
    [[nodiscard]] std::vector<ModCommandInfo> Commands() const;

    [[nodiscard]] const ModGuiTree& GuiTree() const noexcept;
    [[nodiscard]] Expected<bool, LuauError> DispatchGuiEvent(const ModGuiEvent& event);

    [[nodiscard]] const ModSettingsStore& Settings() const noexcept;
    [[nodiscard]] Expected<void, LuauError> SetRuntimeGlobalSetting(StrView id, ModSettingValue value);
    [[nodiscard]] Expected<void, LuauError> SetRuntimePerUserSetting(StrView id, ModSettingValue value);
    [[nodiscard]] const PrototypeRegistryMap& RegistryMap() const noexcept;
    [[nodiscard]] const SimulationIdentity& Identity() const noexcept;

    void SeedRng(u64 seed) noexcept;

    [[nodiscard]] Opt<LuauError> TakeRuleError();

    // A copy keeps menu state independent of registry references across script reload.
    [[nodiscard]] std::vector<LuauOption> Options(StrView mod_id) const;
    [[nodiscard]] Expected<Str, LuauError> ActivateOption(StrView mod_id, StrView id, i32 value = 0);

    void PersistModSaves();
    [[nodiscard]] Expected<void, LuauError> TryPersistModSaves();
    [[nodiscard]] Expected<std::vector<core::byte>, LuauError> SerializeModStorage(StrView mod_id) const;
    // Refresh live saves.get() and storage after restoring a state snapshot.
    void RestoreModSaves();
    [[nodiscard]] u64 SaveRevision() const noexcept;

    [[nodiscard]] PrototypeDb& Prototypes() noexcept;
    [[nodiscard]] const PrototypeDb& Prototypes() const noexcept;
    [[nodiscard]] Expected<std::vector<core::byte>, LuauError> SerializeLiveMutations() const;
    [[nodiscard]] Expected<void, LuauError> DeserializeLiveMutations(core::ByteSpan encoded);
    [[nodiscard]] usize MemoryUsed() const noexcept;
    [[nodiscard]] usize ModMemoryUsed(StrView mod_id) const noexcept;
    void CollectModGarbage(StrView mod_id) noexcept;
    void CollectAllGarbage() noexcept;

    [[nodiscard]] static Str EmitDts(const SimRuntime& runtime, StrView module_title = "Engine SDK");

    [[nodiscard]] static Str EmitScriptDocsMarkdown(const SimRuntime& runtime, StrView module_title = "Engine SDK");

    [[nodiscard]] static Expected<void, LuauError> ValidateLuauSyntax(StrView source);

    // Discovers a pack's control script ("scripts/control.luau" -> "control.luau" ->
    // "scripts/mod.luau" -> "mod.luau") confined strictly to the given pack mount.
    [[nodiscard]] static Expected<Opt<Str>, LuauError>
    DiscoverControlScript(const io::Mount& mount, usize max_script_bytes = kDefaultLuauMaxScriptBytes);

    struct Impl;

private:
    [[nodiscard]] Expected<void, LuauError> RunAtomicStages(const PrototypeDb& base_prototypes,
                                                            Span<const ModScriptSet> ordered_mods,
                                                            const ModSettingValues& setting_values,
                                                            const ControlActivation& activation,
                                                            bool discover_controls);
    core::HeapBox<Impl> m_impl;
};

} // namespace sim
