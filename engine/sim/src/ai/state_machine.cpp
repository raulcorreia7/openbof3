#include <engine/sim/state_machine.hpp>

#include <algorithm>
#include <cmath>

namespace sim {
namespace {

inline constexpr usize kMaxLoopNotifiesPerTick = 8u;

[[nodiscard]] bool TransitionHigherPriority(const CompiledTransition& a, const CompiledTransition& b) noexcept {
    if (a.priority != b.priority) return a.priority > b.priority;
    if (a.from_depth != b.from_depth) return a.from_depth > b.from_depth;
    return a.order < b.order;
}

[[nodiscard]] u16 ComputeDepth(const std::vector<CompiledState>& states, u16 idx) noexcept {
    u16 depth = 0u;
    for (u16 cur = states[idx].parent; cur != kInvalidStateIndex && depth < kMaxHfsmDepth; cur = states[cur].parent) {
        ++depth;
    }
    return depth;
}

[[nodiscard]] Expected<void, Str> CompileTransitions(const StateMachineDef& def, Span<const TransitionDesc> descs,
                                                     std::vector<CompiledTransition>& out) {
    out.reserve(descs.size());
    for (usize i = 0u; i < descs.size(); ++i) {
        const auto& t = descs[i];
        u16 from_idx = kInvalidStateIndex;
        u16 from_depth = 0u;
        if (!t.from_id.empty()) {
            const auto f = def.FindState(t.from_id);
            if (!f.has_value()) return std::unexpected(Str{"HFSM unknown transition source state"});
            from_idx = *f;
            from_depth = static_cast<u16>(def.States()[*f].depth + 1u);
        }
        const auto to = def.FindState(t.to_id);
        if (!to.has_value()) return std::unexpected(Str{"HFSM unknown transition target state"});
        out.push_back(CompiledTransition{from_idx, *to, t.priority, std::max(0.0f, t.blend_duration_sec), from_depth,
                                         static_cast<u16>(i), t.is_interrupt, t.interrupt_tag, t.guard});
    }
    std::ranges::sort(out, TransitionHigherPriority);
    return {};
}

[[nodiscard]] Expected<void, Str> CompileNotifies(const StateMachineDef& def, Span<const PhaseNotifyDesc> descs,
                                                  std::vector<CompiledNotify>& out) {
    out.reserve(descs.size());
    for (usize i = 0u; i < descs.size(); ++i) {
        const auto& n = descs[i];
        const auto st = def.FindState(n.state_id);
        if (!st.has_value()) return std::unexpected(Str{"HFSM unknown notify state"});
        out.push_back(CompiledNotify{*st, std::clamp(n.normalized_phase, 0.0f, 1.0f), static_cast<u16>(i), n.event_id,
                                     n.callback});
    }
    std::ranges::sort(out, [](const CompiledNotify& a, const CompiledNotify& b) {
        if (a.state != b.state) return a.state < b.state;
        if (a.normalized_phase != b.normalized_phase) return a.normalized_phase < b.normalized_phase;
        return a.order < b.order;
    });
    return {};
}

} // namespace

void StateMachineDef::ResolveChain(u16 target_idx, std::array<u16, kMaxHfsmDepth>& out_chain,
                                   usize& out_len) const noexcept {
    out_len = 0u;
    if (target_idx >= m_states.size()) return;
    u16 leaf = target_idx;
    for (usize step = 0u; step < kMaxHfsmDepth && m_states[leaf].default_child != kInvalidStateIndex; ++step) {
        leaf = m_states[leaf].default_child;
    }
    std::array<u16, kMaxHfsmDepth> rev{};
    usize rev_len = 0u;
    for (u16 cur = leaf; cur != kInvalidStateIndex && rev_len < kMaxHfsmDepth; cur = m_states[cur].parent) {
        rev[rev_len++] = cur;
    }
    for (usize i = 0u; i < rev_len; ++i) out_chain[i] = rev[rev_len - 1u - i];
    out_len = rev_len;
}

[[nodiscard]] Expected<void, Str> LinkHierarchy(StateMachineDef& def, Span<const StateDesc> descs,
                                                std::vector<CompiledState>& states) {
    for (usize i = 0u; i < descs.size(); ++i) {
        const auto& s = descs[i];
        if (!s.parent_id.empty()) {
            const auto p = def.FindState(s.parent_id);
            if (!p.has_value()) return std::unexpected(Str{"HFSM unknown parent state"});
            states[i].parent = *p;
        }
        if (!s.default_child_id.empty()) {
            const auto c = def.FindState(s.default_child_id);
            if (!c.has_value()) return std::unexpected(Str{"HFSM unknown default child state"});
            states[i].default_child = *c;
        }
    }
    for (usize i = 0u; i < states.size(); ++i) {
        states[i].depth = ComputeDepth(states, static_cast<u16>(i));
        if (states[i].depth >= kMaxHfsmDepth) return std::unexpected(Str{"HFSM hierarchy exceeds max depth"});
    }
    return {};
}

Expected<StateMachineDef, Str> StateMachineBuilder::Build() const {
    if (m_states.empty()) return std::unexpected(Str{"HFSM requires at least one state"});
    StateMachineDef def{};
    def.m_states.reserve(m_states.size());
    for (usize i = 0u; i < m_states.size(); ++i) {
        const auto& s = m_states[i];
        if (s.id.empty()) return std::unexpected(Str{"HFSM state id cannot be empty"});
        if (def.m_lookup.contains(s.id)) return std::unexpected(Str{"HFSM duplicate state id"});
        def.m_lookup.emplace(s.id, static_cast<u16>(i));
        def.m_states.push_back(CompiledState{.id = s.id,
                                             .duration_sec = std::max(0.0f, s.duration_sec),
                                             .looping = s.looping,
                                             .on_enter = s.on_enter,
                                             .on_update = s.on_update,
                                             .on_exit = s.on_exit});
    }
    if (auto r = LinkHierarchy(def, m_states, def.m_states); !r.has_value()) return std::unexpected(r.error());
    const auto init = m_initial_state.empty() ? Opt<u16>{0u} : def.FindState(m_initial_state);
    if (!init.has_value()) return std::unexpected(Str{"HFSM unknown initial state"});
    def.m_initial_state = *init;
    if (auto r = CompileTransitions(def, m_transitions, def.m_transitions); !r.has_value()) {
        return std::unexpected(std::move(r.error()));
    }
    if (auto r = CompileNotifies(def, m_notifies, def.m_notifies); !r.has_value()) {
        return std::unexpected(std::move(r.error()));
    }
    return def;
}

void StateMachine::Bind(const StateMachineDef& def, entt::entity entity, void* user_data) noexcept {
    m_def = &def;
    m_entity = entity;
    m_active_len = 0u;
    m_state_time = 0.0f;
    m_phase = 0.0f;
    m_blend_elapsed = 0.0f;
    m_blend_duration = 0.0f;
    m_blend_from = kInvalidStateIndex;
    m_blend_to = kInvalidStateIndex;
    m_blending = false;
    m_first_tick = true;
    if (!def.Valid()) return;
    def.ResolveChain(def.InitialState(), m_active_chain, m_active_len);
    for (usize i = 0u; i < m_active_len; ++i) {
        const auto& st = def.States()[m_active_chain[i]];
        if (st.on_enter != nullptr) st.on_enter(MakeContext(m_active_chain[i], 0.0f, user_data));
    }
}

bool StateMachine::IsInState(core::StrID id) const noexcept {
    if (!Bound() || id.empty()) return false;
    for (usize i = 0u; i < m_active_len; ++i) {
        if (m_def->States()[m_active_chain[i]].id == id) return true;
    }
    return false;
}

f32 StateMachine::BlendAlpha() const noexcept {
    return (!m_blending || m_blend_duration <= 0.0f) ? 1.0f
                                                     : std::clamp(m_blend_elapsed / m_blend_duration, 0.0f, 1.0f);
}

StateContext StateMachine::MakeContext(u16 state_idx, f32 dt, void* user_data, core::StrID event_id) const noexcept {
    return StateContext{m_entity, dt, m_state_time, m_phase, user_data, m_def->States()[state_idx].id, event_id};
}

const CompiledTransition* StateMachine::FindBestTransition(bool interrupt_only, core::StrID tag,
                                                           const StateContext& ctx) const noexcept {
    for (const auto& t : m_def->Transitions()) {
        if (interrupt_only ? (!t.is_interrupt || t.interrupt_tag != tag) : !t.interrupt_tag.empty()) continue;
        bool active = (t.from == kInvalidStateIndex);
        for (usize i = 0u; !active && i < m_active_len; ++i) active = (m_active_chain[i] == t.from);
        if (active && (t.guard == nullptr || t.guard(ctx))) return &t;
    }
    return nullptr;
}

void StateMachine::ApplyTransition(u16 target_idx, f32 blend_duration_sec, f32 dt, void* user_data) noexcept {
    std::array<u16, kMaxHfsmDepth> next_chain{};
    usize next_len = 0u;
    m_def->ResolveChain(target_idx, next_chain, next_len);
    if (next_len == 0u) return;

    const u16 prev_leaf = m_active_len > 0u ? m_active_chain[m_active_len - 1u] : kInvalidStateIndex;
    usize lca = 0u;
    while (lca < m_active_len && lca < next_len && m_active_chain[lca] == next_chain[lca]) ++lca;
    for (usize i = m_active_len; i > lca; --i) {
        const u16 sid = m_active_chain[i - 1u];
        if (const auto fn = m_def->States()[sid].on_exit; fn != nullptr) fn(MakeContext(sid, dt, user_data));
    }

    m_active_chain = next_chain;
    m_active_len = next_len;
    m_state_time = 0.0f;
    m_phase = 0.0f;
    m_first_tick = true;
    m_blend_from = prev_leaf;
    m_blend_to = m_active_chain[m_active_len - 1u];
    m_blend_duration = std::max(0.0f, blend_duration_sec);
    m_blend_elapsed = 0.0f;
    m_blending = m_blend_duration > 0.0f;
    for (usize i = lca; i < m_active_len; ++i) {
        const u16 sid = m_active_chain[i];
        if (const auto fn = m_def->States()[sid].on_enter; fn != nullptr) fn(MakeContext(sid, dt, user_data));
    }
}

void StateMachine::FireNotifiesInRange(f32 lo_exclusive, f32 hi_inclusive, bool include_lo, f32 dt,
                                       void* user_data) noexcept {
    for (const auto& n : m_def->Notifies()) {
        bool active = false;
        for (usize i = 0u; !active && i < m_active_len; ++i) active = (m_active_chain[i] == n.state);
        if (!active || n.callback == nullptr) continue;
        const bool after_lo = include_lo ? (n.normalized_phase >= lo_exclusive) : (n.normalized_phase > lo_exclusive);
        if (after_lo && n.normalized_phase <= hi_inclusive) {
            n.callback(MakeContext(n.state, dt, user_data, n.event_id));
        }
    }
}

void StateMachine::Update(f32 dt, void* user_data) noexcept {
    if (!Bound()) return;
    const f32 step = std::max(0.0f, dt);
    if (m_blending) {
        m_blend_elapsed += step;
        if (m_blend_elapsed >= m_blend_duration) {
            m_blend_elapsed = m_blend_duration;
            m_blending = false;
        }
    }
    const auto ctx_before = MakeContext(m_active_chain[m_active_len - 1u], step, user_data);
    if (const auto* tr = FindBestTransition(false, {}, ctx_before); tr != nullptr) {
        ApplyTransition(tr->to, tr->blend_duration_sec, step, user_data);
    }
    const auto& leaf_state = m_def->States()[m_active_chain[m_active_len - 1u]];
    const f32 prev_phase = m_phase;
    m_state_time += step;
    if (leaf_state.duration_sec > 0.0f) {
        const f32 raw_phase = m_state_time / leaf_state.duration_sec;
        if (leaf_state.looping && raw_phase > 1.0f) {
            const auto loops = std::min<usize>(static_cast<usize>(std::floor(raw_phase)), kMaxLoopNotifiesPerTick);
            FireNotifiesInRange(prev_phase, 1.0f, m_first_tick, step, user_data);
            for (usize l = 1u; l < loops; ++l) FireNotifiesInRange(0.0f, 1.0f, true, step, user_data);
            m_state_time = std::fmod(m_state_time, leaf_state.duration_sec);
            m_phase = std::clamp(m_state_time / leaf_state.duration_sec, 0.0f, 1.0f);
            FireNotifiesInRange(0.0f, m_phase, true, step, user_data);
        } else {
            m_phase = std::clamp(raw_phase, 0.0f, 1.0f);
            FireNotifiesInRange(prev_phase, m_phase, m_first_tick, step, user_data);
        }
    }
    m_first_tick = false;
    for (usize i = 0u; i < m_active_len; ++i) {
        const u16 sid = m_active_chain[i];
        if (const auto fn = m_def->States()[sid].on_update; fn != nullptr) fn(MakeContext(sid, step, user_data));
    }
}

bool StateMachine::RequestInterrupt(core::StrID tag, void* user_data, f32 dt) noexcept {
    if (!Bound() || tag.empty()) return false;
    const f32 step = std::max(0.0f, dt);
    const auto* tr = FindBestTransition(true, tag, MakeContext(m_active_chain[m_active_len - 1u], step, user_data));
    if (tr == nullptr) return false;
    ApplyTransition(tr->to, tr->blend_duration_sec, step, user_data);
    return true;
}

bool StateMachine::ForceState(core::StrID target_id, f32 blend_duration_sec, void* user_data) noexcept {
    if (!Bound()) return false;
    const auto target = m_def->FindState(target_id);
    if (!target.has_value()) return false;
    ApplyTransition(*target, blend_duration_sec, 0.0f, user_data);
    return true;
}

} // namespace sim
