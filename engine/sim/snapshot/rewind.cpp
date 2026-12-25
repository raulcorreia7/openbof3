#include <engine/sim/rewind.hpp>

#include "rewind_codec.hpp"

#include <cstring>
#include <utility>

namespace sim {

RewindBuffer::RewindBuffer(usize max_bytes) noexcept : m_max_bytes(max_bytes) {}

bool RewindBuffer::PushFrame(u64 tick, ByteSpan raw_bytes) {
    if (raw_bytes.empty() || m_max_bytes == 0u) return false;

    usize written_sz = 0u;
    if (!detail::RewindCompress(raw_bytes, m_scratch, written_sz)) return false;
    if (written_sz > m_max_bytes) return false;

    // Allocate an exact-sized buffer so heap capacity matches accounted compressed_bytes_ (no 5-20x cap bypass).
    std::vector<byte> compressed(written_sz);
    std::memcpy(compressed.data(), m_scratch.data(), written_sz);

    EvictToFit(compressed.size());
    m_compressed_bytes += compressed.size();
    m_raw_bytes_total += raw_bytes.size();
    m_frames.push_back(FrameEntry{tick, static_cast<u32>(raw_bytes.size()), std::move(compressed)});
    return true;
}

bool RewindBuffer::StepBack(std::vector<byte>& out_bytes, u64* out_tick) {
    if (m_frames.empty()) return false;
    const bool ok = RewindTo(m_frames.size() - 1u, out_bytes, out_tick);
    if (!ok) return false;

    const FrameEntry& back = m_frames.back();
    m_compressed_bytes -= back.compressed.size();
    m_raw_bytes_total -= back.raw_size;
    m_frames.pop_back();
    return true;
}

bool RewindBuffer::RewindTo(usize index, std::vector<byte>& out_bytes, u64* out_tick) const {
    if (index >= m_frames.size()) return false;
    const FrameEntry& entry = m_frames[index];
    if (!detail::RewindDecompress(ByteSpan{entry.compressed}, entry.raw_size, out_bytes)) {
        return false;
    }
    if (out_tick != nullptr) *out_tick = entry.tick;
    return true;
}

void RewindBuffer::SetMaxBytes(usize new_max_bytes) {
    m_max_bytes = new_max_bytes;
    EvictToFit(0u);
}

void RewindBuffer::clear() noexcept {
    m_frames.clear();
    m_scratch.clear();
    m_scratch.shrink_to_fit();
    m_compressed_bytes = 0u;
    m_raw_bytes_total = 0u;
}

usize RewindBuffer::AllocatedBytes() const noexcept {
    usize total = 0u;
    for (const FrameEntry& entry : m_frames) {
        total += entry.compressed.capacity();
    }
    return total;
}

f64 RewindBuffer::CompressionRatio() const noexcept {
    if (m_compressed_bytes == 0u) return 1.0;
    return static_cast<f64>(m_raw_bytes_total) / static_cast<f64>(m_compressed_bytes);
}

void RewindBuffer::EvictToFit(usize incoming_bytes) noexcept {
    while (!m_frames.empty() && m_compressed_bytes + incoming_bytes > m_max_bytes) {
        const FrameEntry& front = m_frames.front();
        m_compressed_bytes -= front.compressed.size();
        m_raw_bytes_total -= front.raw_size;
        m_frames.pop_front();
    }
}

} // namespace sim
