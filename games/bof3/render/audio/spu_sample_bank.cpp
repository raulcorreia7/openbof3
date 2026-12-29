// [bof3:spu-sample-bank] Growable PS1 SPU ADPCM sample bank.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <cstring>
#include <span>

namespace bof3::audio {

SampleBank::SampleBank() : m_bytes(kSpuRamBytes, 0u) {}

void SampleBank::Reset() noexcept {
    std::ranges::fill(m_bytes, static_cast<u8>(0u));
    m_next_append_addr = static_cast<u32>(kSpuRamBytes);
}

void SampleBank::Upload(u32 byte_addr, ByteSpan data) {
    if (data.empty()) return;
    constexpr u64 kMaxBankBytes = u64{256} * 1024u * 1024u;
    const u64 end = static_cast<u64>(byte_addr) + static_cast<u64>(data.size());
    if (end > kMaxBankBytes) return;
    if (end > m_bytes.size()) {
        const u64 aligned_end = (end + kAdpcmBlockBytes - 1u) & ~(static_cast<u64>(kAdpcmBlockBytes) - 1u);
        m_bytes.resize(static_cast<usize>(aligned_end), 0u);
    }
    std::memcpy(m_bytes.data() + byte_addr, data.data(), data.size());
    if (end > m_next_append_addr) {
        const u64 aligned_next = (end + kAdpcmBlockBytes - 1u) & ~(static_cast<u64>(kAdpcmBlockBytes) - 1u);
        m_next_append_addr = static_cast<u32>(aligned_next);
    }
}

u32 SampleBank::AddSample(ByteSpan adpcm_bytes) {
    const u32 addr = m_next_append_addr;
    if (!adpcm_bytes.empty()) {
        Upload(addr, adpcm_bytes);
    }
    return addr;
}

void SampleBank::ReadBlock(u32 byte_addr, u8 out[kAdpcmBlockBytes]) const noexcept {
    std::memset(out, 0, kAdpcmBlockBytes);
    const u64 sz = m_bytes.size();
    const u64 start = static_cast<u64>(byte_addr);
    if (start >= sz) return;
    const u64 avail = std::min<u64>(static_cast<u64>(kAdpcmBlockBytes), sz - start);
    std::memcpy(out, m_bytes.data() + static_cast<usize>(start), static_cast<usize>(avail));
}

ByteSpan SampleBank::Bytes() const noexcept {
    return std::as_bytes(std::span<const u8>{m_bytes});
}

} // namespace bof3::audio
