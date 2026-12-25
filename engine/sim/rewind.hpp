#pragma once

// Game-agnostic bounded LZ4 rewind ring buffer (sim).
// Strictly enforces max_bytes by evicting oldest frames automatically (potato 512 MiB -> desktop).
// Zero public third-party header leak (liblz4 linked PRIVATE in engine_sim).

#include <engine/core/math.hpp>

#include <deque>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::f64;
using core::u32;
using core::u64;
using core::usize;

inline constexpr usize kDefaultRewindMaxBytes = 8u * 1024u * 1024u;

class RewindBuffer {
public:
    explicit RewindBuffer(usize max_bytes = kDefaultRewindMaxBytes) noexcept;

    // Compresses `raw_bytes` with LZ4 and appends to the ring, evicting oldest frames to stay <= max_bytes().
    // Returns false if `raw_bytes` is empty or its compressed representation alone exceeds max_bytes().
    [[nodiscard]] bool PushFrame(u64 tick, ByteSpan raw_bytes);

    // Pops the newest frame and decompresses it into `out_bytes`.
    [[nodiscard]] bool StepBack(std::vector<byte>& out_bytes, u64* out_tick = nullptr);

    // Decompresses frame at `index` (0 = oldest, frame_count() - 1 = newest) without removing it.
    [[nodiscard]] bool RewindTo(usize index, std::vector<byte>& out_bytes, u64* out_tick = nullptr) const;

    void SetMaxBytes(usize new_max_bytes);
    void clear() noexcept;

    [[nodiscard]] usize CompressedBytes() const noexcept { return m_compressed_bytes; }
    [[nodiscard]] usize AllocatedBytes() const noexcept;
    [[nodiscard]] usize RawBytesTotal() const noexcept { return m_raw_bytes_total; }
    [[nodiscard]] usize MaxBytes() const noexcept { return m_max_bytes; }
    [[nodiscard]] usize FrameCount() const noexcept { return m_frames.size(); }
    [[nodiscard]] f64 CompressionRatio() const noexcept;

private:
    struct FrameEntry {
        u64 tick = 0;
        u32 raw_size = 0;
        std::vector<byte> compressed;
    };

    void EvictToFit(usize incoming_bytes) noexcept;

    std::deque<FrameEntry> m_frames;
    std::vector<byte> m_scratch;
    usize m_max_bytes = 0;
    usize m_compressed_bytes = 0;
    usize m_raw_bytes_total = 0;
};

} // namespace sim
