#pragma once

// Zero-allocation explicit finite state machine with compile-time validated transitions.

#include <engine/base/types.hpp>

#include <type_traits>

namespace core {

template <class State> struct AllowAllTransitions {
    [[nodiscard]] constexpr bool operator()(State, State) const noexcept { return true; }
};

template <class State, class Validator = AllowAllTransitions<State>>
    requires std::is_enum_v<State> || std::is_integral_v<State>
class StateMachine {
public:
    using state_type = State;
    using validator_type = Validator;

    constexpr explicit StateMachine(State initial = State{}, Validator validator = Validator{}) noexcept
        : state_(initial), previous_(initial), validator_(validator) {}

    [[nodiscard]] constexpr State state() const noexcept { return state_; }
    [[nodiscard]] constexpr State previous() const noexcept { return previous_; }
    [[nodiscard]] constexpr u64 transition_count() const noexcept { return transition_count_; }

    [[nodiscard]] constexpr bool can_transition(State target) const noexcept { return validator_(state_, target); }

    constexpr bool transition_to(State target) noexcept {
        if (!can_transition(target)) return false;
        previous_ = state_;
        state_ = target;
        ++transition_count_;
        return true;
    }

    constexpr void reset(State initial) noexcept {
        state_ = initial;
        previous_ = initial;
        transition_count_ = 0u;
    }

    [[nodiscard]] constexpr bool operator==(const StateMachine& rhs) const noexcept {
        return state_ == rhs.state_ && previous_ == rhs.previous_ && transition_count_ == rhs.transition_count_;
    }

private:
    State state_{};
    State previous_{};
    u64 transition_count_ = 0u;
    [[no_unique_address]] Validator validator_{};
};

} // namespace core
