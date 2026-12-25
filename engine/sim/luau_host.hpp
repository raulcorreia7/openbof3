#pragma once

// Persistent sandboxed Luau 0.750 scripting host, zero-alloc ECS/reflection bridge,
// Factorio two-stage mod loader (Stage 1 Data -> Stage 2 Control), and .d.luau emitter.

#include <engine/core/math.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/world.hpp>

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
using core::Opt;
using core::Span;
using core::Str;
using core::StrID;
using core::StrView;
using core::u64;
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

// Zero-alloc inline/FrameArena-backed tag for LuauRuleContext.
class RuleTag {
public:
    static constexpr usize kInlineCapacity = 64u;

    RuleTag() noexcept = default;
    RuleTag(const char* text) noexcept { assign(text ? StrView{text} : StrView{}); }
    RuleTag(StrView text) noexcept { assign(text); }
    RuleTag(const Str& text) noexcept { assign(StrView{text}); }

    void BindArena(core::VirtualArena* arena) noexcept { m_arena = arena; }

    void assign(StrView text) noexcept {
        m_ext = nullptr;
        m_len = 0;
        if (text.empty()) return;
        if (text.size() <= kInlineCapacity) {
            std::memcpy(m_inline.data(), text.data(), text.size());
            m_len = text.size();
            return;
        }
        if (m_arena != nullptr) {
            if (auto* dst = m_arena->AllocNoZero<char>(text.size())) {
                std::memcpy(dst, text.data(), text.size());
                m_ext = dst;
                m_len = text.size();
                return;
            }
        }
        std::memcpy(m_inline.data(), text.data(), kInlineCapacity);
        m_len = kInlineCapacity;
    }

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
    RuleParamList(std::initializer_list<std::pair<StrView, f64>> init) noexcept {
        for (const auto& [k, v] : init) {
            insert_or_assign(k, v);
        }
    }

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

    void insert_or_assign(StrView key, f64 value) noexcept {
        for (usize i = 0; i < m_count; ++i) {
            if (Data()[i].first == key) {
                Data()[i].second = value;
                return;
            }
        }
        const StrView stored_key = StoreKey(key);
        if (m_count < m_capacity) {
            Data()[m_count++] = Entry{stored_key, value};
            return;
        }
        if (m_arena == nullptr) return;
        const usize next_cap = m_capacity * 2u;
        auto* next = m_arena->AllocNoZero<Entry>(next_cap);
        if (next == nullptr) return;
        std::memcpy(next, Data(), m_count * sizeof(Entry));
        m_spill = next;
        m_capacity = next_cap;
        m_spill[m_count++] = Entry{stored_key, value};
    }

    [[nodiscard]] const Entry* Find(StrView key) const noexcept {
        for (usize i = 0; i < m_count; ++i) {
            if (Data()[i].first == key) return &Data()[i];
        }
        return nullptr;
    }

    [[nodiscard]] usize size() const noexcept { return m_count; }
    [[nodiscard]] bool empty() const noexcept { return m_count == 0u; }
    [[nodiscard]] const Entry* begin() const noexcept { return Data(); }
    [[nodiscard]] const Entry* end() const noexcept { return Data() + m_count; }

private:
    [[nodiscard]] Entry* Data() noexcept { return m_spill != nullptr ? m_spill : m_inline.data(); }
    [[nodiscard]] const Entry* Data() const noexcept { return m_spill != nullptr ? m_spill : m_inline.data(); }

    [[nodiscard]] StrView StoreKey(StrView key) noexcept {
        if (key.empty()) return {};
        if (m_key_used + key.size() <= kInlineKeyBytes) {
            char* dst = m_key_buf.data() + m_key_used;
            std::memcpy(dst, key.data(), key.size());
            m_key_used += key.size();
            return StrView{dst, key.size()};
        }
        if (m_arena != nullptr) {
            if (auto* dst = m_arena->AllocNoZero<char>(key.size())) {
                std::memcpy(dst, key.data(), key.size());
                return StrView{dst, key.size()};
            }
        }
        return key;
    }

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
    explicit LuauHost(SimWorld& world, LuauQuotas quotas = {});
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
