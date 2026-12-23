#include <engine/sim/behavior_tree.hpp>

#include <algorithm>
#include <array>

namespace sim {
namespace {

inline constexpr usize kDefaultMaxRepeatLoops = 64u;
inline constexpr usize kBtTypeCount = 9u;
inline constexpr usize kBtStatusCount = 4u;

[[nodiscard]] BtStatus InvertStatus(BtStatus s) noexcept {
    if (s == BtStatus::Success) return BtStatus::Failure;
    return s == BtStatus::Failure ? BtStatus::Success : s;
}

[[nodiscard]] BtStatus EvalCondition(Span<const BtConditionFn> fns, u16 idx, const BtContext& ctx) noexcept {
    return (idx < fns.size() && fns[idx] != nullptr && fns[idx](ctx)) ? BtStatus::Success : BtStatus::Failure;
}

[[nodiscard]] BtStatus EvalAction(Span<const BtActionFn> fns, u16 idx, BtContext& ctx) noexcept {
    return (idx < fns.size() && fns[idx] != nullptr) ? fns[idx](ctx) : BtStatus::Failure;
}

} // namespace

StrView BtNodeTypeName(BtNodeType type) noexcept {
    constexpr std::array<StrView, kBtTypeCount> kNames = {
        "Sequence", "Selector", "Parallel", "Inverter", "Repeat", "Cooldown", "Guard", "Condition", "Action",
    };
    const auto idx = static_cast<usize>(type);
    return idx < kNames.size() ? kNames[idx] : StrView{"Unknown"};
}

StrView BtStatusName(BtStatus status) noexcept {
    constexpr std::array<StrView, kBtStatusCount> kNames = {"Idle", "Success", "Failure", "Running"};
    const auto idx = static_cast<usize>(status);
    return idx < kNames.size() ? kNames[idx] : StrView{"Unknown"};
}

Opt<BtNodeType> ParseBtNodeType(StrView name) noexcept {
    for (usize i = 0u; i < kBtTypeCount; ++i) {
        const auto type = static_cast<BtNodeType>(i);
        if (BtNodeTypeName(type) == name) return type;
    }
    return std::nullopt;
}

Blackboard::Blackboard(usize reserve_count) {
    m_entries.reserve(reserve_count);
}
void Blackboard::Reserve(usize capacity) {
    m_entries.reserve(capacity);
}
void Blackboard::clear() noexcept {
    m_entries.clear();
}
bool Blackboard::Contains(core::StrID key) const noexcept {
    return FindRaw(key) != nullptr;
}

usize Blackboard::LowerBound(core::StrID key) const noexcept {
    usize lo = 0u;
    usize hi = m_entries.size();
    while (lo < hi) {
        const usize mid = lo + ((hi - lo) / 2u);
        if (m_entries[mid].key.hash < key.hash)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo;
}

bool Blackboard::Erase(core::StrID key) noexcept {
    const usize idx = LowerBound(key);
    if (idx >= m_entries.size() || m_entries[idx].key != key) return false;
    m_entries.erase(m_entries.begin() + static_cast<isize>(idx));
    return true;
}

void Blackboard::SetRaw(core::StrID key, Value val) {
    const usize idx = LowerBound(key);
    if (idx < m_entries.size() && m_entries[idx].key == key) {
        m_entries[idx].value = val;
        return;
    }
    m_entries.insert(m_entries.begin() + static_cast<isize>(idx), Entry{key, val});
}

const Blackboard::Value* Blackboard::FindRaw(core::StrID key) const noexcept {
    const usize idx = LowerBound(key);
    return (idx < m_entries.size() && m_entries[idx].key == key) ? &m_entries[idx].value : nullptr;
}

BtTraceBuffer::BtTraceBuffer(usize max_entries) : m_max_entries(max_entries) {
    m_entries.reserve(max_entries);
}
void BtTraceBuffer::Reserve(usize max_entries) {
    m_max_entries = max_entries;
    m_entries.reserve(max_entries);
}
void BtTraceBuffer::Push(const BtTraceEntry& entry) noexcept {
    if (m_entries.size() < m_max_entries) m_entries.push_back(entry);
}

void BtInstance::Bind(const BehaviorTree& tree) {
    m_states.assign(tree.NodeCount(), BtNodeRuntime{});
}
void BtInstance::Reset() noexcept {
    for (auto& st : m_states) st = BtNodeRuntime{};
}

void BehaviorTree::RecordTrace(const BtNode& node, u32 index, u8 depth, BtStatus status, BtContext& ctx) noexcept {
    if (ctx.trace != nullptr) ctx.trace->Push(BtTraceEntry{index, node.name_id, node.type, status, depth});
}

void BehaviorTree::TickCooldownTimers(BtInstance& instance, f32 dt) const noexcept {
    const f32 step = std::max(0.0f, dt);
    auto states = instance.States();
    for (usize i = 0u; i < m_nodes.size(); ++i) {
        if (m_nodes[i].type == BtNodeType::Cooldown && states[i].timer > 0.0f) {
            states[i].timer = std::max(0.0f, states[i].timer - step);
        }
    }
}

void BehaviorTree::ResetSubtree(u32 index, BtInstance& instance) const noexcept {
    auto states = instance.States();
    std::array<u32, kMaxBtDepth> stack{index};
    usize top = 1u;
    while (top > 0u) {
        const u32 cur = stack[--top];
        const f32 timer = states[cur].timer;
        states[cur] = BtNodeRuntime{.timer = timer};
        const BtNode& node = m_nodes[cur];
        for (u16 c = 0u; c < node.child_count && top < stack.size(); ++c) stack[top++] = node.first_child + c;
    }
}

BtStatus BehaviorTree::Tick(BtInstance& instance, BtContext& ctx) const noexcept {
    if (m_nodes.empty() || instance.size() != m_nodes.size()) return BtStatus::Failure;
    if (ctx.trace != nullptr) ctx.trace->clear();
    TickCooldownTimers(instance, ctx.dt);
    return TickNode(0u, 0u, instance, ctx);
}

BtStatus BehaviorTree::TickNode(u32 index, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept {
    const BtNode& n = m_nodes[index];
    BtStatus s = BtStatus::Failure;
    switch (n.type) {
    case BtNodeType::Sequence:
        s = TickSequence(n, index, depth, instance, ctx);
        break;
    case BtNodeType::Selector:
        s = TickSelector(n, index, depth, instance, ctx);
        break;
    case BtNodeType::Parallel:
        s = TickParallel(n, depth, instance, ctx);
        break;
    case BtNodeType::Inverter:
        s = InvertStatus(TickNode(n.first_child, static_cast<u8>(depth + 1u), instance, ctx));
        break;
    case BtNodeType::Repeat:
        s = TickRepeat(n, index, depth, instance, ctx);
        break;
    case BtNodeType::Cooldown:
        s = TickCooldown(n, index, depth, instance, ctx);
        break;
    case BtNodeType::Guard:
        s = TickGuard(n, index, depth, instance, ctx);
        break;
    case BtNodeType::Condition:
        s = EvalCondition(m_conditions, n.callback_index, ctx);
        break;
    case BtNodeType::Action:
        s = EvalAction(m_actions, n.callback_index, ctx);
        break;
    }
    auto& st = instance.States()[index];
    st.last_status = s;
    st.was_running = (s == BtStatus::Running);
    RecordTrace(n, index, depth, s, ctx);
    return s;
}

BtStatus BehaviorTree::TickSequence(const BtNode& node, u32 index, u8 depth, BtInstance& instance,
                                    BtContext& ctx) const noexcept {
    auto& st = instance.States()[index];
    for (u16 i = st.was_running ? st.active_child : 0u; i < node.child_count; ++i) {
        const BtStatus s = TickNode(node.first_child + i, static_cast<u8>(depth + 1u), instance, ctx);
        if (s == BtStatus::Running) {
            st.active_child = i;
            return s;
        }
        if (s == BtStatus::Failure) {
            st.active_child = 0u;
            return s;
        }
    }
    st.active_child = 0u;
    return BtStatus::Success;
}

BtStatus BehaviorTree::TickSelector(const BtNode& node, u32 index, u8 depth, BtInstance& instance,
                                    BtContext& ctx) const noexcept {
    if (node.child_count == 0u) return BtStatus::Failure;
    auto& st = instance.States()[index];
    u16 offset = st.was_running ? st.active_child : 0u;
    if (!st.was_running && (node.flags & kBtFlagRandomStart) != 0u && ctx.rng != nullptr && node.child_count > 1u) {
        offset = static_cast<u16>(ctx.rng->Range(0u, static_cast<u64>(node.child_count - 1u)));
    }
    for (u16 step = 0u; step < node.child_count; ++step) {
        const auto i = static_cast<u16>((offset + step) % node.child_count);
        const BtStatus s = TickNode(node.first_child + i, static_cast<u8>(depth + 1u), instance, ctx);
        if (s == BtStatus::Running) {
            st.active_child = i;
            return s;
        }
        if (s == BtStatus::Success) {
            st.active_child = 0u;
            return s;
        }
    }
    st.active_child = 0u;
    return BtStatus::Failure;
}

BtStatus BehaviorTree::TickParallel(const BtNode& node, u8 depth, BtInstance& instance, BtContext& ctx) const noexcept {
    u16 ok = 0u;
    u16 fail = 0u;
    for (u16 i = 0u; i < node.child_count; ++i) {
        const BtStatus s = TickNode(node.first_child + i, static_cast<u8>(depth + 1u), instance, ctx);
        if (s == BtStatus::Success)
            ++ok;
        else if (s == BtStatus::Failure)
            ++fail;
    }
    const u16 req_ok = node.success_threshold == 0u ? node.child_count : node.success_threshold;
    const u16 req_fail = node.failure_threshold == 0u ? node.child_count : node.failure_threshold;
    if (fail >= req_fail) return BtStatus::Failure;
    return ok >= req_ok ? BtStatus::Success : BtStatus::Running;
}

BtStatus BehaviorTree::TickRepeat(const BtNode& node, u32 index, u8 depth, BtInstance& instance,
                                  BtContext& ctx) const noexcept {
    auto& st = instance.States()[index];
    for (usize iter = 0u; iter < kDefaultMaxRepeatLoops; ++iter) {
        const BtStatus s = TickNode(node.first_child, static_cast<u8>(depth + 1u), instance, ctx);
        if (s == BtStatus::Running) return s;
        if (s == BtStatus::Failure) {
            st.counter = 0u;
            return s;
        }
        if (node.repeat_count == 0u) return BtStatus::Running;
        if (++st.counter >= node.repeat_count) {
            st.counter = 0u;
            return BtStatus::Success;
        }
    }
    return BtStatus::Running;
}

BtStatus BehaviorTree::TickCooldown(const BtNode& node, u32 index, u8 depth, BtInstance& instance,
                                    BtContext& ctx) const noexcept {
    auto& st = instance.States()[index];
    if (!st.was_running && st.timer > 0.0f) return BtStatus::Failure;
    const BtStatus s = TickNode(node.first_child, static_cast<u8>(depth + 1u), instance, ctx);
    if (s == BtStatus::Success || s == BtStatus::Failure) st.timer = node.cooldown_sec;
    return s;
}

BtStatus BehaviorTree::TickGuard(const BtNode& node, u32 index, u8 depth, BtInstance& instance,
                                 BtContext& ctx) const noexcept {
    const auto fn = (node.callback_index < m_conditions.size()) ? m_conditions[node.callback_index] : nullptr;
    if (fn == nullptr || !fn(ctx)) {
        if (instance.States()[index].was_running) ResetSubtree(node.first_child, instance);
        return BtStatus::Failure;
    }
    return TickNode(node.first_child, static_cast<u8>(depth + 1u), instance, ctx);
}

} // namespace sim
