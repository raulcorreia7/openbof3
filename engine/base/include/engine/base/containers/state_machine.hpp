#pragma once

// Zero-allocation explicit finite state machine with compile-time validated transitions.

#include <engine/base/types.hpp>

#include <type_traits>

namespace core {

template <class State> struct AllowAllTransitions {
    [[nodiscard]] constexpr bool operator()(State, State) const noexcept { return true; }
};

template <class StateT, class Validator = AllowAllTransitions<StateT>>
    requires std::is_enum_v<StateT> || std::is_integral_v<StateT>
class StateMachine {
public:
    using state_type = StateT;
    using validator_type = Validator;

    constexpr explicit StateMachine(StateT initial = StateT{}, Validator validator = Validator{}) noexcept
        : m_state(initial), m_previous(initial), m_validator(validator) {}

    [[nodiscard]] constexpr StateT State() const noexcept { return m_state; }
    [[nodiscard]] constexpr StateT Previous() const noexcept { return m_previous; }
    [[nodiscard]] constexpr u64 TransitionCount() const noexcept { return m_transition_count; }

    [[nodiscard]] constexpr bool CanTransition(StateT target) const noexcept { return m_validator(m_state, target); }

    constexpr bool TransitionTo(StateT target) noexcept {
        if (!CanTransition(target)) return false;
        m_previous = m_state;
        m_state = target;
        ++m_transition_count;
        return true;
    }

    constexpr void Reset(StateT initial) noexcept {
        m_state = initial;
        m_previous = initial;
        m_transition_count = 0u;
    }

    [[nodiscard]] constexpr bool operator==(const StateMachine& rhs) const noexcept {
        return m_state == rhs.m_state && m_previous == rhs.m_previous && m_transition_count == rhs.m_transition_count;
    }

private:
    StateT m_state{};
    StateT m_previous{};
    u64 m_transition_count = 0u;
    [[no_unique_address]] Validator m_validator{};
};

} // namespace core
