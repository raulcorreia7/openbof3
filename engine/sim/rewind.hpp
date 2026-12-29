#pragma once

// Authoritative zstd-compressed ring buffer of simulation state snapshots for
// deterministic rewind, rollback replay, and identity-checked state restoration.

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/identity.hpp>

#include <deque>
#include <memory>
#include <optional>
#include <vector>

namespace core {
class JobSystem;
class RNGHub;
} // namespace core

namespace sim {

class GameHost;

struct RewindConfig {
    core::usize capacity = 600u;           // 10 seconds at 60 Hz (0 disables capture)
    int compression_level = -2;            // Fast zstd negative level for real-time capture
    core::usize max_total_bytes = 0u;      // 0 = unlimited by compressed byte budget
    core::JobSystem* job_system = nullptr; // Optional worker pool for async zstd compression
};

struct RepeatState {
    core::u32 last_held = 0u;
    core::u64 hold_ticks_q16 = 0u;
    core::u8 phase = 0u;

    [[nodiscard]] constexpr bool operator==(const RepeatState&) const noexcept = default;
};

struct HostRewindMetadata {
    core::u64 frame_index = 0u;
    core::u64 clock_phase = 0u;
    core::u32 prev_buttons = 0u;
    RepeatState repeat_state{};
    core::u32 pending_edges = 0u;
    std::vector<core::byte> host_rng_state{};
    std::vector<core::byte> mod_storage_bytes{};
    SimulationIdentity identity{};
};

struct RestoredSnapshot {
    core::u64 restored_tick = 0u;
    core::u32 schema_version = 0u;
    std::vector<core::byte> module_bytes{};
    std::vector<core::byte> host_rng_state{};
    core::u64 frame_index = 0u;
    core::u64 clock_phase = 0u;
    core::u32 prev_buttons = 0u;
    RepeatState repeat_state{};
    core::u32 pending_edges = 0u;
    std::vector<core::byte> mod_storage_bytes{};
    SimulationIdentity identity{};
};

struct RewindEntry {
    core::u64 tick = 0u;
    core::u32 schema_version = 0u;
    SimulationIdentity identity{};
    std::vector<core::byte> compressed{};
};

// Deterministic canonical codecs for host RNGHub stream state.
[[nodiscard]] std::vector<core::byte> EncodeHostRngState(const core::RNGHub& rng);
[[nodiscard]] bool DecodeHostRngState(core::ByteSpan bytes, core::RNGHub& rng);

// Thread-local side-effect suppression helper for rollback deterministic replay
// (restored_tick -> target_tick) so audio, particles, and UI toasts do not double-fire.
[[nodiscard]] bool IsResimulating() noexcept;
[[nodiscard]] inline bool ShouldSuppressSideEffects() noexcept {
    return IsResimulating();
}

class RewindBuffer;

class ScopedResimulation {
public:
    explicit ScopedResimulation(RewindBuffer* buffer = nullptr) noexcept;
    ~ScopedResimulation() noexcept;

    ScopedResimulation(const ScopedResimulation&) = delete;
    ScopedResimulation& operator=(const ScopedResimulation&) = delete;
    ScopedResimulation(ScopedResimulation&&) = delete;
    ScopedResimulation& operator=(ScopedResimulation&&) = delete;

private:
    RewindBuffer* m_buffer = nullptr;
    bool m_prev_buffer_flag = false;
};

class RewindBuffer {
public:
    explicit RewindBuffer(RewindConfig config = {}) noexcept;
    RewindBuffer(RewindConfig config, core::JobSystem* job_system) noexcept;
    ~RewindBuffer();

    RewindBuffer(const RewindBuffer&) = delete;
    RewindBuffer& operator=(const RewindBuffer&) = delete;
    RewindBuffer(RewindBuffer&&) noexcept;
    RewindBuffer& operator=(RewindBuffer&&) noexcept;

    void SetJobSystem(core::JobSystem* job_system) noexcept { m_config.job_system = job_system; }
    [[nodiscard]] core::JobSystem* JobSystem() const noexcept { return m_config.job_system; }

    void SetSimulationIdentity(const SimulationIdentity& identity) noexcept { m_identity = identity; }
    [[nodiscard]] const SimulationIdentity& Identity() const noexcept { return m_identity; }

    // Invalidates all buffered history (required on editor prototype commits or ReloadMods).
    void InvalidateHistory() noexcept;
    [[nodiscard]] core::u64 HistoryGeneration() const noexcept { return m_history_generation; }

    [[nodiscard]] bool IsResimulating() const noexcept { return m_resimulating; }
    void SetResimulating(bool active) noexcept { m_resimulating = active; }

    // Non-blocking async push using double-buffered staging when JobSystem* is set;
    // falls back synchronously when JobSystem* is nullptr. Returns false if both staging slots are busy.
    [[nodiscard]] bool TryPushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw);
    [[nodiscard]] bool TryPushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw,
                                    const HostRewindMetadata& meta);

    // Synchronous when JobSystem* is nullptr; submits asynchronously when JobSystem* is set
    // (waiting only if both double-buffered staging slots are saturated).
    [[nodiscard]] bool PushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw);
    [[nodiscard]] bool PushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw,
                                 const HostRewindMetadata& meta);

    // Drains already-completed async entries in submission order without blocking.
    void PollCompleted();
    // Waits for all in-flight async compressions to complete and commits them in submission order.
    void FlushPending();
    [[nodiscard]] core::usize PendingCount() const noexcept;

    [[nodiscard]] std::optional<RestoredSnapshot> RestoreTo(core::u64 target_tick);
    [[nodiscard]] std::optional<RestoredSnapshot> RestoreTo(core::u64 target_tick,
                                                            const SimulationIdentity& expected_identity);
    [[nodiscard]] std::optional<RestoredSnapshot> RestoreExactOrEarlier(core::u64 target_tick);
    [[nodiscard]] std::optional<RestoredSnapshot> RestoreExactOrEarlier(core::u64 target_tick,
                                                                        const SimulationIdentity& expected_identity);

    [[nodiscard]] bool RestoreBytes(core::u64 tick, core::u32& out_schema_version, std::vector<core::byte>& out_raw);
    [[nodiscard]] bool StepBackBytes(core::u32& out_schema_version, std::vector<core::byte>& out_raw);

    [[nodiscard]] bool TryPush(core::u64 tick, const GameHost& host);
    [[nodiscard]] bool TryPush(core::u64 tick, const GameHost& host, const HostRewindMetadata& meta);

    [[nodiscard]] bool Push(core::u64 tick, const GameHost& host);
    [[nodiscard]] bool Push(core::u64 tick, const GameHost& host, const HostRewindMetadata& meta);

    [[nodiscard]] std::optional<RestoredSnapshot> RestoreTo(core::u64 target_tick, GameHost& host);
    [[nodiscard]] std::optional<RestoredSnapshot> RestoreTo(core::u64 target_tick, GameHost& host,
                                                            const SimulationIdentity& expected_identity);
    [[nodiscard]] std::optional<RestoredSnapshot> RestoreExactOrEarlier(core::u64 target_tick, GameHost& host);
    [[nodiscard]] std::optional<RestoredSnapshot> RestoreExactOrEarlier(core::u64 target_tick, GameHost& host,
                                                                        const SimulationIdentity& expected_identity);

    [[nodiscard]] bool RewindTo(core::u64 tick, GameHost& host);
    [[nodiscard]] bool StepBack(GameHost& host);

    // Deterministically replays ticks [from_tick, target_tick) under ScopedResimulation
    // so side-effect emitters (audio, particles, toasts) remain suppressed during catch-up.
    template <typename StepFn> core::u64 ReplayRange(core::u64 from_tick, core::u64 target_tick, StepFn&& step_fn) {
        if (from_tick >= target_tick) return 0u;
        ScopedResimulation guard{this};
        core::u64 replayed = 0u;
        for (core::u64 tick = from_tick; tick < target_tick; ++tick) {
            step_fn(tick);
            ++replayed;
        }
        return replayed;
    }

    void Clear() noexcept;

    [[nodiscard]] core::usize Size() const noexcept { return m_entries.size(); }
    [[nodiscard]] core::usize Capacity() const noexcept { return m_config.capacity; }
    [[nodiscard]] core::usize MaxTotalBytes() const noexcept { return m_config.max_total_bytes; }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }
    [[nodiscard]] core::usize TotalCompressedBytes() const noexcept { return m_total_bytes; }

    [[nodiscard]] std::optional<core::u64> OldestTick() const noexcept;
    [[nodiscard]] std::optional<core::u64> LatestTick() const noexcept;

private:
    struct AsyncState;

    [[nodiscard]] bool PushHostImpl(core::u64 tick, const GameHost& host, const HostRewindMetadata& meta,
                                    bool non_blocking);
    [[nodiscard]] bool PushBytesAsync(core::u64 tick, core::u32 schema_version, core::ByteSpan raw,
                                      const HostRewindMetadata& meta, bool wait_for_slot);
    [[nodiscard]] bool HasFreeStagingSlot() const noexcept;
    void CommitEntry(core::u64 tick, core::u32 schema_version, const SimulationIdentity& identity,
                     std::vector<core::byte> compressed);
    void DrainCompleted();
    [[nodiscard]] bool PeekSnapshot(core::u64 target_tick, const SimulationIdentity& expected_identity,
                                    core::usize& out_index, RestoredSnapshot& out_snapshot) const;
    void TrimAfter(core::usize keep_index) noexcept;

    RewindConfig m_config{};
    SimulationIdentity m_identity{};
    std::deque<RewindEntry> m_entries{};
    std::vector<core::byte> m_envelope_scratch{};
    std::shared_ptr<AsyncState> m_async{};
    core::usize m_total_bytes = 0u;
    core::u64 m_history_generation = 0u;
    core::u64 m_async_epoch = 0u;
    core::u64 m_next_submit_seq = 0u;
    core::u64 m_next_commit_seq = 0u;
    bool m_resimulating = false;
};

} // namespace sim
