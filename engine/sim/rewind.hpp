#pragma once

// Generic zstd-compressed ring buffer of SimWorld binary snapshots for
// deterministic rewind / step-back and replay diagnostics.

#include <engine/core/scalars.hpp>
#include <engine/sim/snapshot.hpp>

#include <deque>
#include <optional>

namespace sim {

class SimWorld;

struct RewindConfig {
    core::usize capacity = 600u; // 10 seconds at 60 Hz
    int compression_level = -2;  // Fast zstd negative level for real-time capture
};

struct RewindEntry {
    core::u64 tick = 0u;
    WorldSnapshotBinary compressed{};
};

class RewindBuffer {
public:
    explicit RewindBuffer(RewindConfig config = {}) noexcept;

    [[nodiscard]] bool Push(core::u64 tick, const SimWorld& world);
    [[nodiscard]] bool RewindTo(core::u64 tick, SimWorld& world);
    [[nodiscard]] bool StepBack(SimWorld& world);

    void Clear() noexcept;

    [[nodiscard]] core::usize Size() const noexcept { return m_entries.size(); }
    [[nodiscard]] core::usize Capacity() const noexcept { return m_config.capacity; }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }
    [[nodiscard]] core::usize TotalCompressedBytes() const noexcept { return m_total_bytes; }

    [[nodiscard]] std::optional<core::u64> OldestTick() const noexcept;
    [[nodiscard]] std::optional<core::u64> LatestTick() const noexcept;

private:
    RewindConfig m_config{};
    std::deque<RewindEntry> m_entries{};
    core::usize m_total_bytes = 0u;
};

} // namespace sim
