#pragma once

// Game-agnostic achievements host seam with an explicit lifecycle state machine,
// read-only memory peek view, hardcore eligibility gate hook, and unlock callback.
// Implementations stay optional and free of external SDK dependencies.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <foundation/base/bytes.hpp>

#include <concepts>
#include <functional>
#include <span>
#include <vector>

namespace engine::core {

enum class AchievementsState : u8 {
    Disabled,
    Offline,
    LoggingIn,
    Ready,
    Active,
    Error,
};

[[nodiscard]] bool is_valid_achievements_transition(AchievementsState from, AchievementsState to) noexcept;
[[nodiscard]] StrView achievements_state_name(AchievementsState state) noexcept;

// Validated lifecycle FSM for achievements hosts. Illegal transitions leave state unchanged.
class AchievementsStateMachine {
public:
    [[nodiscard]] AchievementsState state() const noexcept { return state_; }
    [[nodiscard]] StrView last_error() const noexcept { return last_error_; }
    [[nodiscard]] u64 transition_count() const noexcept { return transition_count_; }
    [[nodiscard]] bool can_transition(AchievementsState target) const noexcept;

    [[nodiscard]] Expected<AchievementsState, Str> transition_to(AchievementsState target, StrView reason = {});

private:
    AchievementsState state_ = AchievementsState::Disabled;
    Str last_error_;
    u64 transition_count_ = 0;
};

// Read-only view over either a contiguous byte span or a callback-backed sparse address space.
class MemoryPeekView {
public:
    using ReaderFn = std::function<usize(u64 address, MutByteSpan out)>;

    MemoryPeekView() = default;

    [[nodiscard]] static MemoryPeekView from_bytes(ByteSpan bytes) noexcept;
    [[nodiscard]] static MemoryPeekView from_reader(u64 total_size, ReaderFn reader);

    [[nodiscard]] u64 size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] usize peek(u64 address, MutByteSpan out) const noexcept;
    [[nodiscard]] Opt<u8> peek_byte(u64 address) const noexcept;

    template <std::unsigned_integral T> [[nodiscard]] Opt<T> read_le(u64 address) const noexcept {
        byte buf[sizeof(T)]{}; // NOLINT(modernize-avoid-c-arrays)
        if (peek(address, MutByteSpan{buf, sizeof(T)}) != sizeof(T)) return std::nullopt;
        return foundation::base::load_le<T>(buf);
    }

private:
    u64 size_ = 0;
    ByteSpan contiguous_;
    ReaderFn reader_;
};

enum class HardcoreBlockReason : u8 {
    None,
    CheatsEnabled,
    SavestateLoaded,
    RewindUsed,
    ModDisallowed,
    Custom,
};

struct HardcoreStatus {
    bool allowed = true;
    HardcoreBlockReason reason = HardcoreBlockReason::None;
    Str detail;
};

using HardcoreGateFn = std::function<HardcoreStatus()>;

struct AchievementIdentity {
    Str content_hash;
    Str title;
    u64 content_id = 0;
};

struct AchievementAward {
    u64 id = 0;
    Str title;
    Str description;
    u32 points = 0;
    bool hardcore = false;
    u64 unlocked_epoch_s = 0;
};

using AchievementUnlockFn = std::function<void(const AchievementAward&)>;

// Narrow backend seam for achievement tracking providers.
class IAchievementsHost {
public:
    using State = AchievementsState;

    virtual ~IAchievementsHost() = default;

    [[nodiscard]] virtual State state() const noexcept = 0;
    [[nodiscard]] virtual StrView last_error() const noexcept = 0;
    [[nodiscard]] virtual Expected<State, Str> transition_to(State target, StrView reason = {}) = 0;

    virtual void set_hardcore_requested(bool requested) noexcept = 0;
    [[nodiscard]] virtual bool is_hardcore_requested() const noexcept = 0;
    virtual void set_hardcore_gate(HardcoreGateFn gate) = 0;
    [[nodiscard]] virtual HardcoreStatus evaluate_hardcore_gate() const = 0;
    [[nodiscard]] virtual bool is_hardcore_effective() const = 0;

    virtual void bind_memory(MemoryPeekView view) = 0;
    [[nodiscard]] virtual const MemoryPeekView& memory_view() const noexcept = 0;

    virtual void set_unlock_callback(AchievementUnlockFn callback) = 0;
    [[nodiscard]] virtual Expected<void, Str> load_game(const AchievementIdentity& identity) = 0;
    virtual void unload_game() = 0;
    virtual void poll_frame(f64 dt_seconds) = 0;
    [[nodiscard]] virtual Span<AchievementAward> unlocked_awards() const noexcept = 0;
};

// Default offline reference host with validated FSM transitions and unlock deduplication.
class NullAchievementsHost final : public IAchievementsHost {
public:
    [[nodiscard]] State state() const noexcept override { return fsm_.state(); }
    [[nodiscard]] StrView last_error() const noexcept override { return fsm_.last_error(); }
    [[nodiscard]] Expected<State, Str> transition_to(State target, StrView reason = {}) override;

    void set_hardcore_requested(bool requested) noexcept override { hardcore_requested_ = requested; }
    [[nodiscard]] bool is_hardcore_requested() const noexcept override { return hardcore_requested_; }
    void set_hardcore_gate(HardcoreGateFn gate) override { hardcore_gate_ = std::move(gate); }
    [[nodiscard]] HardcoreStatus evaluate_hardcore_gate() const override;
    [[nodiscard]] bool is_hardcore_effective() const override;

    void bind_memory(MemoryPeekView view) override { memory_view_ = std::move(view); }
    [[nodiscard]] const MemoryPeekView& memory_view() const noexcept override { return memory_view_; }

    void set_unlock_callback(AchievementUnlockFn callback) override { unlock_callback_ = std::move(callback); }
    [[nodiscard]] Expected<void, Str> load_game(const AchievementIdentity& identity) override;
    void unload_game() override;
    void poll_frame(f64 dt_seconds) override;
    [[nodiscard]] Span<AchievementAward> unlocked_awards() const noexcept override { return unlocked_awards_; }

    // Records an unlock while Active; returns false if inactive or already unlocked.
    [[nodiscard]] bool record_unlock(AchievementAward award);
    [[nodiscard]] u64 frame_count() const noexcept { return frame_count_; }
    [[nodiscard]] const AchievementIdentity& identity() const noexcept { return identity_; }

private:
    AchievementsStateMachine fsm_;
    bool hardcore_requested_ = false;
    HardcoreGateFn hardcore_gate_;
    MemoryPeekView memory_view_;
    AchievementUnlockFn unlock_callback_;
    AchievementIdentity identity_;
    std::vector<AchievementAward> unlocked_awards_;
    u64 frame_count_ = 0;
};

} // namespace engine::core
