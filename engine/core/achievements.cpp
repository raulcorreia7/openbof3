#include <engine/core/achievements.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace core {

bool IsValidAchievementsTransition(AchievementsState from, AchievementsState to) noexcept {
    constexpr auto kBit = [](AchievementsState s) constexpr noexcept -> u8 {
        return static_cast<u8>(1U << static_cast<u8>(s));
    };
    constexpr std::array<u8, 6> kAllowed = {
        static_cast<u8>(kBit(AchievementsState::Offline) | kBit(AchievementsState::LoggingIn)),
        static_cast<u8>(kBit(AchievementsState::Disabled) | kBit(AchievementsState::LoggingIn) |
                        kBit(AchievementsState::Ready) | kBit(AchievementsState::Error)),
        static_cast<u8>(kBit(AchievementsState::Ready) | kBit(AchievementsState::Offline) |
                        kBit(AchievementsState::Disabled) | kBit(AchievementsState::Error)),
        static_cast<u8>(kBit(AchievementsState::Active) | kBit(AchievementsState::Offline) |
                        kBit(AchievementsState::Disabled) | kBit(AchievementsState::Error)),
        static_cast<u8>(kBit(AchievementsState::Ready) | kBit(AchievementsState::Offline) |
                        kBit(AchievementsState::Disabled) | kBit(AchievementsState::Error)),
        static_cast<u8>(kBit(AchievementsState::Disabled) | kBit(AchievementsState::Offline) |
                        kBit(AchievementsState::LoggingIn)),
    };
    const auto f = static_cast<usize>(from);
    const auto t = static_cast<usize>(to);
    if (f >= kAllowed.size() || t >= kAllowed.size()) return false;
    return from == to || (kAllowed[f] & kBit(to)) != 0U;
}

StrView AchievementsStateName(AchievementsState state) noexcept {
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

bool AchievementsStateMachine::CanTransition(AchievementsState target) const noexcept {
    return IsValidAchievementsTransition(m_state, target);
}

Expected<AchievementsState, Str> AchievementsStateMachine::TransitionTo(AchievementsState target, StrView reason) {
    if (!CanTransition(target)) {
        return std::unexpected(std::format("illegal achievements state transition: {} -> {}",
                                           AchievementsStateName(m_state), AchievementsStateName(target)));
    }
    if (m_state == target) {
        if (target == AchievementsState::Error && !reason.empty()) m_last_error.assign(reason);
        return m_state;
    }
    if (target == AchievementsState::Error) {
        m_last_error.assign(reason);
    } else if (m_state == AchievementsState::Error) {
        m_last_error.clear();
    }
    m_state = target;
    ++m_transition_count;
    return m_state;
}

MemoryPeekView MemoryPeekView::FromBytes(ByteSpan bytes) noexcept {
    MemoryPeekView view;
    view.m_size = static_cast<u64>(bytes.size());
    view.m_contiguous = bytes;
    return view;
}

MemoryPeekView MemoryPeekView::FromReader(u64 total_size, ReaderFn reader) {
    MemoryPeekView view;
    view.m_size = total_size;
    view.m_reader = std::move(reader);
    return view;
}

usize MemoryPeekView::Peek(u64 address, MutByteSpan out) const noexcept {
    if (out.empty() || address >= m_size) return 0;
    const u64 available = m_size - address;
    const usize count = static_cast<usize>(std::min<u64>(available, static_cast<u64>(out.size())));
    if (m_reader) {
        try {
            return std::min(m_reader(address, out.first(count)), count);
        } catch (...) {
            return 0;
        }
    }
    if (m_contiguous.empty()) return 0;
    std::memcpy(out.data(), m_contiguous.data() + static_cast<usize>(address), count);
    return count;
}

Opt<u8> MemoryPeekView::PeekByte(u64 address) const noexcept {
    byte value{};
    if (Peek(address, MutByteSpan{&value, 1}) != 1) return std::nullopt;
    return std::to_integer<u8>(value);
}

Expected<AchievementsState, Str> NullAchievementsHost::TransitionTo(State target, StrView reason) {
    return m_fsm.TransitionTo(target, reason);
}

HardcoreStatus NullAchievementsHost::EvaluateHardcoreGate() const {
    if (!m_hardcore_gate) return HardcoreStatus{};
    return m_hardcore_gate();
}

bool NullAchievementsHost::IsHardcoreEffective() const {
    return m_hardcore_requested && EvaluateHardcoreGate().allowed;
}

Expected<void, Str> NullAchievementsHost::LoadGame(const AchievementIdentity& identity) {
    const State current = GetState();
    if (current != State::Ready && current != State::Active) {
        return std::unexpected(
            std::format("cannot load game while achievements host is {}", AchievementsStateName(current)));
    }
    m_identity = identity;
    m_unlocked_awards.clear();
    if (current == State::Ready) {
        const auto next = m_fsm.TransitionTo(State::Active);
        if (!next) return std::unexpected(next.error());
    }
    return {};
}

void NullAchievementsHost::UnloadGame() {
    m_identity = {};
    m_unlocked_awards.clear();
    if (GetState() == State::Active) {
        const auto transitioned = m_fsm.TransitionTo(State::Ready);
        if (!transitioned) {
            return;
        }
    }
}

void NullAchievementsHost::PollFrame(f64 dt_seconds) {
    if (GetState() != State::Active || dt_seconds < 0.0) return;
    ++m_frame_count;
}

bool NullAchievementsHost::RecordUnlock(AchievementAward award) {
    if (GetState() != State::Active) return false;
    const auto existing =
        std::ranges::find_if(m_unlocked_awards, [&](const AchievementAward& entry) { return entry.id == award.id; });
    if (existing != m_unlocked_awards.end()) return false;
    award.hardcore = award.hardcore && IsHardcoreEffective();
    m_unlocked_awards.push_back(std::move(award));
    if (m_unlock_callback) m_unlock_callback(m_unlocked_awards.back());
    return true;
}

} // namespace core
