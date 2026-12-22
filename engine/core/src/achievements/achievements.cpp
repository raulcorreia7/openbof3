#include <engine/core/achievements.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace engine::core {

bool is_valid_achievements_transition(AchievementsState from, AchievementsState to) noexcept {
    constexpr auto bit = [](AchievementsState s) constexpr noexcept -> u8 {
        return static_cast<u8>(1U << static_cast<u8>(s));
    };
    constexpr std::array<u8, 6> kAllowed = {
        static_cast<u8>(bit(AchievementsState::Offline) | bit(AchievementsState::LoggingIn)),
        static_cast<u8>(bit(AchievementsState::Disabled) | bit(AchievementsState::LoggingIn) |
                        bit(AchievementsState::Ready) | bit(AchievementsState::Error)),
        static_cast<u8>(bit(AchievementsState::Ready) | bit(AchievementsState::Offline) |
                        bit(AchievementsState::Disabled) | bit(AchievementsState::Error)),
        static_cast<u8>(bit(AchievementsState::Active) | bit(AchievementsState::Offline) |
                        bit(AchievementsState::Disabled) | bit(AchievementsState::Error)),
        static_cast<u8>(bit(AchievementsState::Ready) | bit(AchievementsState::Offline) |
                        bit(AchievementsState::Disabled) | bit(AchievementsState::Error)),
        static_cast<u8>(bit(AchievementsState::Disabled) | bit(AchievementsState::Offline) |
                        bit(AchievementsState::LoggingIn)),
    };
    const auto f = static_cast<usize>(from);
    const auto t = static_cast<usize>(to);
    if (f >= kAllowed.size() || t >= kAllowed.size()) return false;
    return from == to || (kAllowed[f] & bit(to)) != 0U;
}

StrView achievements_state_name(AchievementsState state) noexcept {
    switch (state) {
    case AchievementsState::Disabled:
        return "Disabled";
    case AchievementsState::Offline:
        return "Offline";
    case AchievementsState::LoggingIn:
        return "LoggingIn";
    case AchievementsState::Ready:
        return "Ready";
    case AchievementsState::Active:
        return "Active";
    case AchievementsState::Error:
        return "Error";
    }
    return "Unknown";
}

bool AchievementsStateMachine::can_transition(AchievementsState target) const noexcept {
    return is_valid_achievements_transition(state_, target);
}

Expected<AchievementsState, Str> AchievementsStateMachine::transition_to(AchievementsState target, StrView reason) {
    if (!can_transition(target)) {
        return std::unexpected(std::format("illegal achievements state transition: {} -> {}",
                                           achievements_state_name(state_), achievements_state_name(target)));
    }
    if (state_ == target) {
        if (target == AchievementsState::Error && !reason.empty()) last_error_.assign(reason);
        return state_;
    }
    if (target == AchievementsState::Error) {
        last_error_.assign(reason);
    } else if (state_ == AchievementsState::Error) {
        last_error_.clear();
    }
    state_ = target;
    ++transition_count_;
    return state_;
}

MemoryPeekView MemoryPeekView::from_bytes(ByteSpan bytes) noexcept {
    MemoryPeekView view;
    view.size_ = static_cast<u64>(bytes.size());
    view.contiguous_ = bytes;
    return view;
}

MemoryPeekView MemoryPeekView::from_reader(u64 total_size, ReaderFn reader) {
    MemoryPeekView view;
    view.size_ = total_size;
    view.reader_ = std::move(reader);
    return view;
}

usize MemoryPeekView::peek(u64 address, MutByteSpan out) const noexcept {
    if (out.empty() || address >= size_) return 0;
    const u64 available = size_ - address;
    const usize count = static_cast<usize>(std::min<u64>(available, static_cast<u64>(out.size())));
    if (reader_) {
        try {
            return std::min(reader_(address, out.first(count)), count);
        } catch (...) {
            return 0;
        }
    }
    if (contiguous_.empty()) return 0;
    std::memcpy(out.data(), contiguous_.data() + static_cast<usize>(address), count);
    return count;
}

Opt<u8> MemoryPeekView::peek_byte(u64 address) const noexcept {
    byte value{};
    if (peek(address, MutByteSpan{&value, 1}) != 1) return std::nullopt;
    return std::to_integer<u8>(value);
}

Expected<AchievementsState, Str> NullAchievementsHost::transition_to(State target, StrView reason) {
    return fsm_.transition_to(target, reason);
}

HardcoreStatus NullAchievementsHost::evaluate_hardcore_gate() const {
    if (!hardcore_gate_) return HardcoreStatus{};
    return hardcore_gate_();
}

bool NullAchievementsHost::is_hardcore_effective() const {
    return hardcore_requested_ && evaluate_hardcore_gate().allowed;
}

Expected<void, Str> NullAchievementsHost::load_game(const AchievementIdentity& identity) {
    const State current = state();
    if (current != State::Ready && current != State::Active) {
        return std::unexpected(
            std::format("cannot load game while achievements host is {}", achievements_state_name(current)));
    }
    identity_ = identity;
    unlocked_awards_.clear();
    if (current == State::Ready) {
        const auto next = fsm_.transition_to(State::Active);
        if (!next) return std::unexpected(next.error());
    }
    return {};
}

void NullAchievementsHost::unload_game() {
    identity_ = {};
    unlocked_awards_.clear();
    if (state() == State::Active) {
        const auto transitioned = fsm_.transition_to(State::Ready);
        if (!transitioned) {
            return;
        }
    }
}

void NullAchievementsHost::poll_frame(f64 dt_seconds) {
    if (state() != State::Active || dt_seconds < 0.0) return;
    ++frame_count_;
}

bool NullAchievementsHost::record_unlock(AchievementAward award) {
    if (state() != State::Active) return false;
    const auto existing =
        std::ranges::find_if(unlocked_awards_, [&](const AchievementAward& entry) { return entry.id == award.id; });
    if (existing != unlocked_awards_.end()) return false;
    award.hardcore = award.hardcore && is_hardcore_effective();
    unlocked_awards_.push_back(std::move(award));
    if (unlock_callback_) unlock_callback_(unlocked_awards_.back());
    return true;
}

} // namespace engine::core
