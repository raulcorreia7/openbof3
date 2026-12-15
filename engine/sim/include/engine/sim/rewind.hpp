#pragma once

// Game-agnostic bounded LZ4 rewind ring buffer (engine::sim).
// Strictly enforces max_bytes by evicting oldest frames automatically (potato 512 MiB -> desktop).
// Zero public third-party header leak (liblz4 linked PRIVATE in engine_sim).

#include <engine/core/types.hpp>

#include <deque>
#include <vector>

namespace engine::sim {

using namespace engine::types;

class RewindBuffer {
public:
    explicit RewindBuffer(usize max_bytes = 8u * 1024u * 1024u) noexcept;

    // Compresses `raw_bytes` with LZ4 and appends to the ring, evicting oldest frames to stay <= max_bytes().
    // Returns false if `raw_bytes` is empty or its compressed representation alone exceeds max_bytes().
    [[nodiscard]] bool push_frame(u64 tick, ByteSpan raw_bytes);

    // Pops the newest frame and decompresses it into `out_bytes`.
    [[nodiscard]] bool step_back(std::vector<byte>& out_bytes, u64* out_tick = nullptr);

    // Decompresses frame at `index` (0 = oldest, frame_count() - 1 = newest) without removing it.
    [[nodiscard]] bool rewind_to(usize index, std::vector<byte>& out_bytes, u64* out_tick = nullptr) const;

    void set_max_bytes(usize new_max_bytes);
    void clear() noexcept;

    [[nodiscard]] usize compressed_bytes() const noexcept { return compressed_bytes_; }
    [[nodiscard]] usize allocated_bytes() const noexcept;
    [[nodiscard]] usize raw_bytes_total() const noexcept { return raw_bytes_total_; }
    [[nodiscard]] usize max_bytes() const noexcept { return max_bytes_; }
    [[nodiscard]] usize frame_count() const noexcept { return frames_.size(); }
    [[nodiscard]] f64 compression_ratio() const noexcept;

private:
    struct FrameEntry {
        u64 tick = 0;
        u32 raw_size = 0;
        std::vector<byte> compressed;
    };

    void evict_to_fit(usize incoming_bytes) noexcept;

    std::deque<FrameEntry> frames_;
    std::vector<byte> scratch_;
    usize max_bytes_ = 0;
    usize compressed_bytes_ = 0;
    usize raw_bytes_total_ = 0;
};

} // namespace engine::sim
