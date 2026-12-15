#include <engine/sim/rewind.hpp>

#include <cstring>
#include <limits>
#include <lz4.h>
#include <utility>

namespace engine::sim {

RewindBuffer::RewindBuffer(usize max_bytes) noexcept : max_bytes_(max_bytes) {}

bool RewindBuffer::push_frame(u64 tick, ByteSpan raw_bytes) {
    if (raw_bytes.empty() || max_bytes_ == 0u) return false;
    if (raw_bytes.size() > static_cast<usize>(LZ4_MAX_INPUT_SIZE)) return false;

    const auto src_size = static_cast<int>(raw_bytes.size());
    const int bound = LZ4_compressBound(src_size);
    if (bound <= 0) return false;

    const auto bound_sz = static_cast<usize>(bound);
    if (scratch_.size() < bound_sz) {
        scratch_.resize(bound_sz);
    }
    const int written = LZ4_compress_default(reinterpret_cast<const char*>(raw_bytes.data()),
                                             reinterpret_cast<char*>(scratch_.data()), src_size, bound);
    if (written <= 0) return false;

    const auto written_sz = static_cast<usize>(written);
    if (written_sz > max_bytes_) return false;

    // Allocate an exact-sized buffer so heap capacity matches accounted compressed_bytes_ (no 5-20x cap bypass).
    std::vector<byte> compressed(written_sz);
    std::memcpy(compressed.data(), scratch_.data(), written_sz);

    evict_to_fit(compressed.size());
    compressed_bytes_ += compressed.size();
    raw_bytes_total_ += raw_bytes.size();
    frames_.push_back(FrameEntry{tick, static_cast<u32>(raw_bytes.size()), std::move(compressed)});
    return true;
}

bool RewindBuffer::step_back(std::vector<byte>& out_bytes, u64* out_tick) {
    if (frames_.empty()) return false;
    const bool ok = rewind_to(frames_.size() - 1u, out_bytes, out_tick);
    if (!ok) return false;

    const FrameEntry& back = frames_.back();
    compressed_bytes_ -= back.compressed.size();
    raw_bytes_total_ -= back.raw_size;
    frames_.pop_back();
    return true;
}

bool RewindBuffer::rewind_to(usize index, std::vector<byte>& out_bytes, u64* out_tick) const {
    if (index >= frames_.size()) return false;
    const FrameEntry& entry = frames_[index];
    if (entry.raw_size > static_cast<u32>(std::numeric_limits<int>::max())) return false;

    out_bytes.resize(entry.raw_size);
    const int decoded = LZ4_decompress_safe(
        reinterpret_cast<const char*>(entry.compressed.data()), reinterpret_cast<char*>(out_bytes.data()),
        static_cast<int>(entry.compressed.size()), static_cast<int>(entry.raw_size));
    if (decoded < 0 || std::cmp_not_equal(decoded, entry.raw_size)) {
        out_bytes.clear();
        return false;
    }
    if (out_tick != nullptr) *out_tick = entry.tick;
    return true;
}

void RewindBuffer::set_max_bytes(usize new_max_bytes) {
    max_bytes_ = new_max_bytes;
    evict_to_fit(0u);
}

void RewindBuffer::clear() noexcept {
    frames_.clear();
    scratch_.clear();
    scratch_.shrink_to_fit();
    compressed_bytes_ = 0u;
    raw_bytes_total_ = 0u;
}

usize RewindBuffer::allocated_bytes() const noexcept {
    usize total = 0u;
    for (const FrameEntry& entry : frames_) {
        total += entry.compressed.capacity();
    }
    return total;
}

f64 RewindBuffer::compression_ratio() const noexcept {
    if (compressed_bytes_ == 0u) return 1.0;
    return static_cast<f64>(raw_bytes_total_) / static_cast<f64>(compressed_bytes_);
}

void RewindBuffer::evict_to_fit(usize incoming_bytes) noexcept {
    while (!frames_.empty() && compressed_bytes_ + incoming_bytes > max_bytes_) {
        const FrameEntry& front = frames_.front();
        compressed_bytes_ -= front.compressed.size();
        raw_bytes_total_ -= front.raw_size;
        frames_.pop_front();
    }
}

} // namespace engine::sim
