#pragma once

// Generic zstd-compressed ring buffer of versioned module state snapshots for
// deterministic rewind / step-back and replay diagnostics.

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <deque>
#include <optional>
#include <vector>

namespace sim {

class GameHost;

struct RewindConfig {
    core::usize capacity = 600u; // 10 seconds at 60 Hz
    int compression_level = -2;  // Fast zstd negative level for real-time capture
};

struct RewindEntry {
    core::u64 tick = 0u;
    core::u32 schema_version = 0u;
    std::vector<core::byte> compressed{};
};

class RewindBuffer {
public:
    explicit RewindBuffer(RewindConfig config = {}) noexcept;

    [[nodiscard]] bool PushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw);
    [[nodiscard]] bool RestoreBytes(core::u64 tick, core::u32& out_schema_version, std::vector<core::byte>& out_raw);
    [[nodiscard]] bool StepBackBytes(core::u32& out_schema_version, std::vector<core::byte>& out_raw);

    [[nodiscard]] bool Push(core::u64 tick, const GameHost& host);
    [[nodiscard]] bool RewindTo(core::u64 tick, GameHost& host);
    [[nodiscard]] bool StepBack(GameHost& host);

    void Clear() noexcept;

    [[nodiscard]] core::usize Size() const noexcept { return m_entries.size(); }
    [[nodiscard]] core::usize Capacity() const noexcept { return m_config.capacity; }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }
    [[nodiscard]] core::usize TotalCompressedBytes() const noexcept { return m_total_bytes; }

    [[nodiscard]] std::optional<core::u64> OldestTick() const noexcept;
    [[nodiscard]] std::optional<core::u64> LatestTick() const noexcept;

private:
    [[nodiscard]] bool PeekEntry(core::u64 tick, core::usize& out_index, core::u32& out_schema_version,
                                 std::vector<core::byte>& out_raw) const;
    void TrimAfter(core::usize keep_index) noexcept;

    RewindConfig m_config{};
    std::deque<RewindEntry> m_entries{};
    core::usize m_total_bytes = 0u;
};

} // namespace sim
