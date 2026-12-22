#pragma once

// Game-agnostic achievements host seam with an explicit lifecycle state machine,
// read-only memory peek view, hardcore eligibility gate hook, and unlock callback.
// Implementations stay optional and free of external SDK dependencies.

#include <engine/base/bytes.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <concepts>
#include <functional>
#include <span>
#include <vector>

namespace core {

enum class AchievementsState : u8 {
    Disabled,
    Offline,
    LoggingIn,
    Ready,
    Active,
    Error,
};

[[nodiscard]] bool IsValidAchievementsTransition(AchievementsState from, AchievementsState to) noexcept;
[[nodiscard]] StrView AchievementsStateName(AchievementsState state) noexcept;

// Validated lifecycle FSM for achievements hosts. Illegal transitions leave state unchanged.
class AchievementsStateMachine {
public:
    [[nodiscard]] AchievementsState State() const noexcept { return m_state; }
    [[nodiscard]] StrView LastError() const noexcept { return m_last_error; }
    [[nodiscard]] u64 TransitionCount() const noexcept { return m_transition_count; }
    [[nodiscard]] bool CanTransition(AchievementsState target) const noexcept;

    [[nodiscard]] Expected<AchievementsState, Str> TransitionTo(AchievementsState target, StrView reason = {});

private:
    AchievementsState m_state = AchievementsState::Disabled;
    Str m_last_error;
    u64 m_transition_count = 0;
};

// Read-only view over either a contiguous byte span or a callback-backed sparse address space.
class MemoryPeekView {
public:
    using ReaderFn = std::function<usize(u64 address, MutByteSpan out)>;

    MemoryPeekView() = default;

    [[nodiscard]] static MemoryPeekView FromBytes(ByteSpan bytes) noexcept;
    [[nodiscard]] static MemoryPeekView FromReader(u64 total_size, ReaderFn reader);

    [[nodiscard]] u64 size() const noexcept { return m_size; }
    [[nodiscard]] bool empty() const noexcept { return m_size == 0; }
    [[nodiscard]] usize Peek(u64 address, MutByteSpan out) const noexcept;
    [[nodiscard]] Opt<u8> PeekByte(u64 address) const noexcept;

    template <std::unsigned_integral T> [[nodiscard]] Opt<T> ReadLe(u64 address) const noexcept {
        byte buf[sizeof(T)]{}; // NOLINT(modernize-avoid-c-arrays)
        if (Peek(address, MutByteSpan{buf, sizeof(T)}) != sizeof(T)) return std::nullopt;
        return core::LoadLe<T>(buf);
    }

private:
    u64 m_size = 0;
    ByteSpan m_contiguous;
    ReaderFn m_reader;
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

    [[nodiscard]] virtual State GetState() const noexcept = 0;
    [[nodiscard]] virtual StrView LastError() const noexcept = 0;
    [[nodiscard]] virtual Expected<State, Str> TransitionTo(State target, StrView reason = {}) = 0;

    virtual void SetHardcoreRequested(bool requested) noexcept = 0;
    [[nodiscard]] virtual bool IsHardcoreRequested() const noexcept = 0;
    virtual void SetHardcoreGate(HardcoreGateFn gate) = 0;
    [[nodiscard]] virtual HardcoreStatus EvaluateHardcoreGate() const = 0;
    [[nodiscard]] virtual bool IsHardcoreEffective() const = 0;

    virtual void BindMemory(MemoryPeekView view) = 0;
    [[nodiscard]] virtual const MemoryPeekView& MemoryView() const noexcept = 0;

    virtual void SetUnlockCallback(AchievementUnlockFn callback) = 0;
    [[nodiscard]] virtual Expected<void, Str> LoadGame(const AchievementIdentity& identity) = 0;
    virtual void UnloadGame() = 0;
    virtual void PollFrame(f64 dt_seconds) = 0;
    [[nodiscard]] virtual Span<AchievementAward> UnlockedAwards() const noexcept = 0;
};

// Default offline reference host with validated FSM transitions and unlock deduplication.
class NullAchievementsHost final : public IAchievementsHost {
public:
    [[nodiscard]] State GetState() const noexcept override { return m_fsm.State(); }
    [[nodiscard]] StrView LastError() const noexcept override { return m_fsm.LastError(); }
    [[nodiscard]] Expected<State, Str> TransitionTo(State target, StrView reason = {}) override;

    void SetHardcoreRequested(bool requested) noexcept override { m_hardcore_requested = requested; }
    [[nodiscard]] bool IsHardcoreRequested() const noexcept override { return m_hardcore_requested; }
    void SetHardcoreGate(HardcoreGateFn gate) override { m_hardcore_gate = std::move(gate); }
    [[nodiscard]] HardcoreStatus EvaluateHardcoreGate() const override;
    [[nodiscard]] bool IsHardcoreEffective() const override;

    void BindMemory(MemoryPeekView view) override { m_memory_view = std::move(view); }
    [[nodiscard]] const MemoryPeekView& MemoryView() const noexcept override { return m_memory_view; }

    void SetUnlockCallback(AchievementUnlockFn callback) override { m_unlock_callback = std::move(callback); }
    [[nodiscard]] Expected<void, Str> LoadGame(const AchievementIdentity& identity) override;
    void UnloadGame() override;
    void PollFrame(f64 dt_seconds) override;
    [[nodiscard]] Span<AchievementAward> UnlockedAwards() const noexcept override { return m_unlocked_awards; }

    // Records an unlock while Active; returns false if inactive or already unlocked.
    [[nodiscard]] bool RecordUnlock(AchievementAward award);
    [[nodiscard]] u64 FrameCount() const noexcept { return m_frame_count; }
    [[nodiscard]] const AchievementIdentity& Identity() const noexcept { return m_identity; }

private:
    AchievementsStateMachine m_fsm;
    bool m_hardcore_requested = false;
    HardcoreGateFn m_hardcore_gate;
    MemoryPeekView m_memory_view;
    AchievementUnlockFn m_unlock_callback;
    AchievementIdentity m_identity;
    std::vector<AchievementAward> m_unlocked_awards;
    u64 m_frame_count = 0;
};

} // namespace core
