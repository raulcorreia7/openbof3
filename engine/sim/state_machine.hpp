#pragma once

// Deterministic zero-allocation Hierarchical State Machine (HFSM) with nested
// parent/child states, LCA enter/exit ordering, guarded prioritized transitions
// with blend durations, interrupts, and normalized-phase event notifies.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <entt/entity/entity.hpp>
#include <vector>

namespace sim {

using core::Expected;
using core::f32;
using core::i32;
using core::Opt;
using core::Span;
using core::Str;
using core::StrID;
using core::u16;
using core::usize;

inline constexpr u16 kInvalidStateIndex = 0xFFFFu;
inline constexpr usize kMaxHfsmDepth = 16u;

struct StateContext {
    entt::entity entity = entt::null;
    f32 dt = 0.0f;
    f32 state_time = 0.0f;
    f32 normalized_phase = 0.0f;
    void* user_data = nullptr;
    core::StrID state_id{};
    core::StrID event_id{};
};

using StateHookFn = void (*)(const StateContext&);
using StateGuardFn = bool (*)(const StateContext&);

struct StateDesc {
    core::StrID id{};
    core::StrID parent_id{};
    core::StrID default_child_id{};
    f32 duration_sec = 0.0f;
    bool looping = false;
    StateHookFn on_enter = nullptr;
    StateHookFn on_update = nullptr;
    StateHookFn on_exit = nullptr;
};

struct TransitionDesc {
    core::StrID from_id{}; // Empty means any active state (global transition).
    core::StrID to_id{};
    i32 priority = 0;
    f32 blend_duration_sec = 0.0f;
    bool is_interrupt = false;
    core::StrID interrupt_tag{};
    StateGuardFn guard = nullptr;
};

struct PhaseNotifyDesc {
    core::StrID state_id{};
    f32 normalized_phase = 0.0f;
    core::StrID event_id{};
    StateHookFn callback = nullptr;
};

struct CompiledState {
    core::StrID id{};
    u16 parent = kInvalidStateIndex;
    u16 default_child = kInvalidStateIndex;
    u16 depth = 0u;
    f32 duration_sec = 0.0f;
    bool looping = false;
    StateHookFn on_enter = nullptr;
    StateHookFn on_update = nullptr;
    StateHookFn on_exit = nullptr;
};

struct CompiledTransition {
    u16 from = kInvalidStateIndex;
    u16 to = kInvalidStateIndex;
    i32 priority = 0;
    f32 blend_duration_sec = 0.0f;
    u16 from_depth = 0u;
    u16 order = 0u;
    bool is_interrupt = false;
    core::StrID interrupt_tag{};
    StateGuardFn guard = nullptr;
};

struct CompiledNotify {
    u16 state = kInvalidStateIndex;
    f32 normalized_phase = 0.0f;
    u16 order = 0u;
    core::StrID event_id{};
    StateHookFn callback = nullptr;
};

class StateMachineBuilder;

class StateMachineDef {
public:
    StateMachineDef() = default;

    [[nodiscard]] bool Valid() const noexcept { return !m_states.empty() && m_initial_state != kInvalidStateIndex; }
    [[nodiscard]] u16 InitialState() const noexcept { return m_initial_state; }
    [[nodiscard]] Opt<u16> FindState(core::StrID id) const noexcept {
        if (id.empty()) return std::nullopt;
        const auto it = m_lookup.find(id);
        return it == m_lookup.end() ? std::nullopt : Opt<u16>{it->second};
    }
    [[nodiscard]] Span<const CompiledState> States() const noexcept { return m_states; }
    [[nodiscard]] Span<const CompiledTransition> Transitions() const noexcept { return m_transitions; }
    [[nodiscard]] Span<const CompiledNotify> Notifies() const noexcept { return m_notifies; }

    void ResolveChain(u16 target_idx, std::array<u16, kMaxHfsmDepth>& out_chain, usize& out_len) const noexcept;

private:
    friend class StateMachineBuilder;

    u16 m_initial_state = kInvalidStateIndex;
    std::vector<CompiledState> m_states{};
    std::vector<CompiledTransition> m_transitions{};
    std::vector<CompiledNotify> m_notifies{};
    ankerl::unordered_dense::map<core::StrID, u16> m_lookup{};
};

class StateMachineBuilder {
public:
    StateMachineBuilder& AddState(StateDesc desc) {
        m_states.push_back(desc);
        return *this;
    }
    StateMachineBuilder& SetInitialState(core::StrID id) {
        m_initial_state = id;
        return *this;
    }
    StateMachineBuilder& AddTransition(TransitionDesc desc) {
        m_transitions.push_back(desc);
        return *this;
    }
    StateMachineBuilder& AddPhaseNotify(PhaseNotifyDesc desc) {
        m_notifies.push_back(desc);
        return *this;
    }

    [[nodiscard]] Expected<StateMachineDef, Str> Build() const;

private:
    core::StrID m_initial_state{};
    std::vector<StateDesc> m_states{};
    std::vector<TransitionDesc> m_transitions{};
    std::vector<PhaseNotifyDesc> m_notifies{};
};

// Lightweight zero-allocation runtime HFSM instance referencing an immutable StateMachineDef.
class StateMachine {
public:
    StateMachine() = default;

    void Bind(const StateMachineDef& def, entt::entity entity = entt::null, void* user_data = nullptr) noexcept;
    void Update(f32 dt, void* user_data = nullptr) noexcept;
    bool RequestInterrupt(core::StrID tag, void* user_data = nullptr, f32 dt = 0.0f) noexcept;
    bool ForceState(core::StrID target_id, f32 blend_duration_sec = 0.0f, void* user_data = nullptr) noexcept;

    [[nodiscard]] bool Bound() const noexcept { return m_def != nullptr && m_active_len > 0u; }
    [[nodiscard]] core::StrID ActiveStateId() const noexcept {
        return Bound() ? m_def->States()[m_active_chain[m_active_len - 1u]].id : core::StrID{};
    }
    [[nodiscard]] usize ActiveDepth() const noexcept { return m_active_len; }
    [[nodiscard]] Span<const u16> ActiveChain() const noexcept { return {m_active_chain.data(), m_active_len}; }
    [[nodiscard]] bool IsInState(core::StrID id) const noexcept;

    [[nodiscard]] f32 StateTime() const noexcept { return m_state_time; }
    [[nodiscard]] f32 NormalizedPhase() const noexcept { return m_phase; }
    [[nodiscard]] bool IsBlending() const noexcept { return m_blending; }
    [[nodiscard]] f32 BlendAlpha() const noexcept;
    [[nodiscard]] core::StrID BlendFromStateId() const noexcept {
        return (m_def != nullptr && m_blend_from < m_def->States().size()) ? m_def->States()[m_blend_from].id
                                                                           : core::StrID{};
    }
    [[nodiscard]] core::StrID BlendToStateId() const noexcept {
        return (m_def != nullptr && m_blend_to < m_def->States().size()) ? m_def->States()[m_blend_to].id
                                                                         : core::StrID{};
    }

private:
    [[nodiscard]] const CompiledTransition* FindBestTransition(bool interrupt_only, core::StrID tag,
                                                               const StateContext& ctx) const noexcept;
    void ApplyTransition(u16 target_idx, f32 blend_duration_sec, f32 dt, void* user_data) noexcept;
    void FireNotifiesInRange(f32 lo_exclusive, f32 hi_inclusive, bool include_lo, f32 dt, void* user_data) noexcept;
    [[nodiscard]] StateContext MakeContext(u16 state_idx, f32 dt, void* user_data,
                                           core::StrID event_id = {}) const noexcept;

    const StateMachineDef* m_def = nullptr;
    entt::entity m_entity = entt::null;
    std::array<u16, kMaxHfsmDepth> m_active_chain{};
    usize m_active_len = 0u;
    f32 m_state_time = 0.0f;
    f32 m_phase = 0.0f;
    f32 m_blend_elapsed = 0.0f;
    f32 m_blend_duration = 0.0f;
    u16 m_blend_from = kInvalidStateIndex;
    u16 m_blend_to = kInvalidStateIndex;
    bool m_blending = false;
    bool m_first_tick = true;
};

} // namespace sim
