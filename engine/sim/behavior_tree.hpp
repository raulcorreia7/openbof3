#pragma once

// Deterministic zero-allocation Behavior Trees with typed EnTT-friendly Blackboard,
// flat contiguous node arena, JSON loader, and live trace buffer.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/rng_modes.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>
#include <variant>
#include <vector>

namespace sim {

using core::Expected;
using core::f32;
using core::f64;
using core::i64;
using core::MutSpan;
using core::Opt;
using core::Span;
using core::Str;
using core::StrID;
using core::StrView;
using core::u16;
using core::u32;
using core::u8;
using core::usize;
using core::Vec3;

inline constexpr u16 kInvalidBtCallback = 0xFFFFu;
inline constexpr u32 kInvalidBtNode = 0xFFFF'FFFFu;
inline constexpr usize kMaxBtDepth = 64u;
inline constexpr usize kDefaultTraceCapacity = 128u;
inline constexpr u8 kBtFlagRandomStart = 1u << 0u;

enum class BtStatus : u8 {
    Idle = 0u,
    Success = 1u,
    Failure = 2u,
    Running = 3u,
};

enum class BtNodeType : u8 {
    Sequence = 0u,
    Selector = 1u,
    Parallel = 2u,
    Inverter = 3u,
    Repeat = 4u,
    Cooldown = 5u,
    Guard = 6u,
    Condition = 7u,
    Action = 8u,
};

[[nodiscard]] StrView BtNodeTypeName(BtNodeType type) noexcept;
[[nodiscard]] StrView BtStatusName(BtStatus status) noexcept;
[[nodiscard]] Opt<BtNodeType> ParseBtNodeType(StrView name) noexcept;

// Typed, EnTT-friendly per-entity blackboard. Updates to existing or pre-reserved keys
// never allocate on the heap.
class Blackboard {
public:
    using Value = std::variant<std::monostate, bool, i64, f64, core::StrID, core::Vec3, entt::entity>;

    struct Entry {
        core::StrID key{};
        Value value{};
    };

    Blackboard() = default;
    explicit Blackboard(usize reserve_count);

    void Reserve(usize capacity);
    void clear() noexcept;
    [[nodiscard]] bool empty() const noexcept { return m_entries.empty(); }
    [[nodiscard]] usize size() const noexcept { return m_entries.size(); }
    [[nodiscard]] usize capacity() const noexcept { return m_entries.capacity(); }
    [[nodiscard]] Span<const Entry> Entries() const noexcept { return m_entries; }

    [[nodiscard]] bool Contains(core::StrID key) const noexcept;
    bool Erase(core::StrID key) noexcept;

    void SetBool(core::StrID key, bool val) { SetRaw(key, val); }
    void SetI64(core::StrID key, i64 val) { SetRaw(key, val); }
    void SetF64(core::StrID key, f64 val) { SetRaw(key, val); }
    void SetId(core::StrID key, core::StrID val) { SetRaw(key, val); }
    void SetVec3(core::StrID key, core::Vec3 val) { SetRaw(key, val); }
    void SetEntity(core::StrID key, entt::entity val) { SetRaw(key, val); }
    void SetRaw(core::StrID key, Value val);

    [[nodiscard]] Opt<bool> GetBool(core::StrID key) const noexcept { return GetAs<bool>(key); }
    [[nodiscard]] Opt<i64> GetI64(core::StrID key) const noexcept { return GetAs<i64>(key); }
    [[nodiscard]] Opt<f64> GetF64(core::StrID key) const noexcept { return GetAs<f64>(key); }
    [[nodiscard]] Opt<core::StrID> GetId(core::StrID key) const noexcept { return GetAs<core::StrID>(key); }
    [[nodiscard]] Opt<core::Vec3> GetVec3(core::StrID key) const noexcept { return GetAs<core::Vec3>(key); }
    [[nodiscard]] Opt<entt::entity> GetEntity(core::StrID key) const noexcept { return GetAs<entt::entity>(key); }
    [[nodiscard]] const Value* FindRaw(core::StrID key) const noexcept;

private:
    template <typename T> [[nodiscard]] Opt<T> GetAs(core::StrID key) const noexcept {
        const auto* v = FindRaw(key);
        return (v != nullptr && std::holds_alternative<T>(*v)) ? Opt<T>{std::get<T>(*v)} : std::nullopt;
    }

    [[nodiscard]] usize LowerBound(core::StrID key) const noexcept;

    std::vector<Entry> m_entries{};
};

struct BtTraceEntry {
    u32 node_index = 0u;
    core::StrID name_id{};
    BtNodeType type = BtNodeType::Action;
    BtStatus status = BtStatus::Idle;
    u8 depth = 0u;
};

class BtTraceBuffer {
public:
    explicit BtTraceBuffer(usize max_entries = kDefaultTraceCapacity);

    void Reserve(usize max_entries);
    void clear() noexcept { m_entries.clear(); }
    void Push(const BtTraceEntry& entry) noexcept;

    [[nodiscard]] Span<const BtTraceEntry> Entries() const noexcept { return m_entries; }
    [[nodiscard]] usize size() const noexcept { return m_entries.size(); }
    [[nodiscard]] usize MaxEntries() const noexcept { return m_max_entries; }

private:
    std::vector<BtTraceEntry> m_entries{};
    usize m_max_entries = kDefaultTraceCapacity;
};

struct BtContext {
    entt::entity entity = entt::null;
    Blackboard* blackboard = nullptr;
    DeterministicRng* rng = nullptr;
    f32 dt = 0.0f;
    void* user_data = nullptr;
    BtTraceBuffer* trace = nullptr;
};

using BtConditionFn = bool (*)(const BtContext&);
using BtActionFn = BtStatus (*)(BtContext&);

class BtCallbackTable {
public:
    u16 RegisterCondition(core::StrID id, BtConditionFn fn);
    u16 RegisterAction(core::StrID id, BtActionFn fn);

    [[nodiscard]] Opt<u16> FindCondition(core::StrID id) const noexcept;
    [[nodiscard]] Opt<u16> FindAction(core::StrID id) const noexcept;
    [[nodiscard]] BtConditionFn ConditionAt(u16 index) const noexcept;
    [[nodiscard]] BtActionFn ActionAt(u16 index) const noexcept;

private:
    std::vector<BtConditionFn> m_conditions{};
    std::vector<BtActionFn> m_actions{};
    ankerl::unordered_dense::map<core::StrID, u16> m_condition_lookup{};
    ankerl::unordered_dense::map<core::StrID, u16> m_action_lookup{};
};

struct BtNode {
    u32 first_child = kInvalidBtNode;
    u16 child_count = 0u;
    BtNodeType type = BtNodeType::Action;
    u8 flags = 0u;
    u16 callback_index = kInvalidBtCallback;
    u16 repeat_count = 0u;
    u16 success_threshold = 0u;
    u16 failure_threshold = 1u;
    f32 cooldown_sec = 0.0f;
    core::StrID name_id{};
    core::StrID callback_id{};
};

struct BtNodeDesc {
    BtNodeType type = BtNodeType::Action;
    Str name{};
    Str callback{};
    u16 repeat_count = 0u;
    u16 success_threshold = 0u;
    u16 failure_threshold = 1u;
    f32 cooldown_sec = 0.0f;
    bool random_start = false;
    std::vector<BtNodeDesc> children{};
};

struct BtNodeRuntime {
    f32 timer = 0.0f;
    u16 counter = 0u;
    u16 active_child = 0u;
    BtStatus last_status = BtStatus::Idle;
    bool was_running = false;
};

class BehaviorTree;

class BtInstance {
public:
    BtInstance() = default;

    void Bind(const BehaviorTree& tree);
    void Reset() noexcept;
    [[nodiscard]] bool empty() const noexcept { return m_states.empty(); }
    [[nodiscard]] usize size() const noexcept { return m_states.size(); }
    [[nodiscard]] MutSpan<BtNodeRuntime> States() noexcept { return m_states; }
    [[nodiscard]] Span<const BtNodeRuntime> States() const noexcept { return m_states; }
    [[nodiscard]] BtStatus RootStatus() const noexcept {
        return m_states.empty() ? BtStatus::Idle : m_states[0u].last_status;
    }

private:
    std::vector<BtNodeRuntime> m_states{};
};

class BehaviorTree {
public:
    BehaviorTree() = default;

    // Compiles a descriptor tree into a flat contiguous arena with BFS child layout.
    [[nodiscard]] static Expected<BehaviorTree, Str> Build(const BtNodeDesc& root,
                                                           const BtCallbackTable& callbacks = {});

    // Parses a JSON behavior tree definition using core::json and compiles it.
    [[nodiscard]] static Expected<BehaviorTree, Str> LoadJson(StrView json_text, const BtCallbackTable& callbacks = {});

    [[nodiscard]] bool Valid() const noexcept { return !m_nodes.empty(); }
    [[nodiscard]] usize NodeCount() const noexcept { return m_nodes.size(); }
    [[nodiscard]] Span<const BtNode> Nodes() const noexcept { return m_nodes; }

    // Executes one deterministic, zero-allocation tick over `instance`.
    BtStatus Tick(BtInstance& instance, BtContext& ctx) const noexcept;

private:
    BtStatus TickNode(u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    BtStatus TickSequence(const BtNode& node, u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    BtStatus TickSelector(const BtNode& node, u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    BtStatus TickParallel(const BtNode& node, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    BtStatus TickRepeat(const BtNode& node, u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    BtStatus TickCooldown(const BtNode& node, u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    BtStatus TickGuard(const BtNode& node, u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept;
    void ResetSubtree(u32 index, BtInstance& instance) const noexcept;
    void TickCooldownTimers(BtInstance& instance, f32 dt) const noexcept;
    static void RecordTrace(const BtNode& node, u32 index, u8 depth, BtStatus status, BtContext& ctx) noexcept;

    std::vector<BtNode> m_nodes{};
    std::vector<BtConditionFn> m_conditions{};
    std::vector<BtActionFn> m_actions{};
};

} // namespace sim
