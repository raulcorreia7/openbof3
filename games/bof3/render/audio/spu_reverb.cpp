// [bof3:spu-reverb] PS1 SPU 22.05 kHz hardware reverb with dedicated growable i16 delay buffer.
#include <bof3/extras/studio_hd_reverb.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/hardware_caps.hpp>
#include <engine/core/memory/arena.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  #include <immintrin.h>
  #define BOF3_REV_SIMD_X86_ATTR 1
#else
  #define BOF3_REV_SIMD_X86_ATTR 0
#endif

#if defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
  #include <immintrin.h>
  #define BOF3_REV_SIMD_MSVC 1
#else
  #define BOF3_REV_SIMD_MSVC 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
  #include <arm_neon.h>
  #define BOF3_REV_SIMD_NEON 1
#else
  #define BOF3_REV_SIMD_NEON 0
#endif

#if defined(__wasm_simd128__)
  #include <wasm_simd128.h>
  #define BOF3_REV_SIMD_WASM 1
#else
  #define BOF3_REV_SIMD_WASM 0
#endif

namespace bof3::audio {

namespace {

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr u32 kSpuRamMask = static_cast<u32>(kSpuRamBytes - 1u);
constexpr u32 kAddrShift = 3u;
constexpr u32 kReverbHalfSize = 32u;
constexpr u32 kReverbHalfMask = kReverbHalfSize - 1u;
constexpr u32 kReverbOutMask = static_cast<u32>(kReverbOutputRingSize - 1u);
constexpr u32 kReverbDownDelay = 19u;
constexpr u32 kReverbUpDelay = 10u;
constexpr u32 kFractionBits = 15u;
constexpr u32 kRmulShift = 14u;
constexpr u32 kIirComplementBase = 0x8000u;
constexpr u32 kIirEvenMask = 0xFFFEu;
constexpr usize kCombCount = 4u;
constexpr usize kCombLastIdx = 3u;

alignas(64) constexpr std::array<i16, kReverbFirTapCount> kRevChunkFirTaps = {
    -2, 4, -20, 70, -206, 532, -1232, 2664, -5920, 20492, 20492, -5920, 2664, -1232, 532, -206, 70, -20, 4, -2,
};

// Reverb register indices relative to dAPF1 (0x1C0).
constexpr usize kRevDApf1 = 0u;
constexpr usize kRevDApf2 = 1u;
constexpr usize kRevVIir = 2u;
constexpr usize kRevVComb1 = 3u;
constexpr usize kRevVComb2 = 4u;
constexpr usize kRevVComb3 = 5u;
constexpr usize kRevVComb4 = 6u;
constexpr usize kRevVWall = 7u;
constexpr usize kRevVApf1 = 8u;
constexpr usize kRevVApf2 = 9u;
constexpr usize kRevMLSame = 10u;
constexpr usize kRevMRSame = 11u;
constexpr usize kRevMLComb1 = 12u;
constexpr usize kRevMRComb1 = 13u;
constexpr usize kRevMLComb2 = 14u;
constexpr usize kRevMRComb2 = 15u;
constexpr usize kRevDLSame = 16u;
constexpr usize kRevDRSame = 17u;
constexpr usize kRevMLDiff = 18u;
constexpr usize kRevMRDiff = 19u;
constexpr usize kRevMLComb3 = 20u;
constexpr usize kRevMRComb3 = 21u;
constexpr usize kRevMLComb4 = 22u;
constexpr usize kRevMRComb4 = 23u;
constexpr usize kRevDLDiff = 24u;
constexpr usize kRevDRDiff = 25u;
constexpr usize kRevMLApf1 = 26u;
constexpr usize kRevMRApf1 = 27u;
constexpr usize kRevMLApf2 = 28u;
constexpr usize kRevMRApf2 = 29u;
constexpr usize kRevVLIn = 30u;
constexpr usize kRevVRIn = 31u;

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return ::core::ClampTo<i16>(value, kI16Min, kI16Max);
}

[[nodiscard]] constexpr i32 SpuS16(u16 value) noexcept {
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i32 Rmul(i32 x, i32 coeff) noexcept {
    return (x * coeff) >> kRmulShift;
}

[[nodiscard]] u32 ReverbAddress(u32 cursor, u32 base, u16 raw_offset, i32 extra_bytes) noexcept {
    const u32 span = static_cast<u32>(kSpuRamBytes) - base;
    if (span == 0u) return base & kSpuRamMask;
    const i64 rel = static_cast<i64>(cursor >= base ? (cursor - base) : 0u);
    const i64 off = rel + (static_cast<i64>(raw_offset) << kAddrShift) + static_cast<i64>(extra_bytes);
    i64 wrapped = off % static_cast<i64>(span);
    if (wrapped < 0) wrapped += static_cast<i64>(span);
    return base + static_cast<u32>(wrapped);
}

[[nodiscard]] i16 ReadDelayS16(const std::vector<i16>& buf, u32 byte_addr) noexcept {
    const auto idx = static_cast<usize>(byte_addr >> 1u);
    return idx < buf.size() ? buf[idx] : static_cast<i16>(0);
}

void WriteDelayS16(std::vector<i16>& buf, u32 byte_addr, i32 value) noexcept {
    const auto idx = static_cast<usize>(byte_addr >> 1u);
    if (idx < buf.size()) buf[idx] = Clamp16(value);
}

void WriteInputHalfMirror(std::array<std::array<i16, kReverbInputRingSize>, 2>& halves, u32 parity, u32 half_idx,
                          i16 sample) noexcept {
    halves[parity][half_idx] = sample;
    halves[parity][half_idx + kReverbHalfSize] = sample;
}

void WriteOutputRingMirror(i16* ring, u32 out_idx, i16 value) noexcept {
    ring[out_idx] = value;
    ring[out_idx + kReverbOutputRingSize] = value;
}

template <i32 (*FirFn)(const i16*) noexcept>
[[nodiscard]] i32 DownsampleFromHalf(const std::array<std::array<i16, kReverbInputRingSize>, 2>& halves,
                                     u32 center) noexcept {
    const u32 center_parity = center & 1u;
    const u32 tap_parity = center_parity ^ 1u;
    const u32 center_slot = (center >> 1u) & kReverbHalfMask;
    const u32 first_tap = center - static_cast<u32>(kReverbFirTapCount - 1u);
    const u32 start = (first_tap >> 1u) & kReverbHalfMask;
    const i32 fir_acc = FirFn(&halves[tap_parity][start]);
    const i64 acc = (static_cast<i64>(halves[center_parity][center_slot]) << kFractionBits) + static_cast<i64>(fir_acc);
    return Clamp16(static_cast<i32>(acc >> (kFractionBits + 1u)));
}

template <i32 (*FirFn)(const i16*) noexcept>
[[nodiscard]] i32 UpsampleFromRing(const i16* ring, u32 t, bool on_output_frame) noexcept {
    if (on_output_frame) return ring[(t - kReverbUpDelay) & kReverbOutMask];
    const u32 start = (t - static_cast<u32>(kReverbFirTapCount)) & kReverbOutMask;
    return Clamp16(FirFn(ring + start) >> kFractionBits);
}

struct ReverbTapPtrs {
    i16* m_same = nullptr;
    i16* m_same_prev = nullptr;
    i16* d_same = nullptr;
    i16* m_diff = nullptr;
    i16* m_diff_prev = nullptr;
    i16* d_diff = nullptr;
    std::array<i16*, kCombCount> m_comb{};
    i16* d_apf1 = nullptr;
    i16* m_apf1 = nullptr;
    i16* d_apf2 = nullptr;
    i16* m_apf2 = nullptr;
};

[[nodiscard]] i16* ComputeTapPtr(i16* delay_base, u32 cursor, u32 base, u32 span, u16 raw_offset, i32 extra_bytes,
                                 u32& safe_pairs) noexcept {
    const u32 addr = ReverbAddress(cursor, base, raw_offset, extra_bytes);
    const u32 rel = addr - base;
    const u32 rem_pairs = (span - rel) >> 1u;
    safe_pairs = std::min(safe_pairs, rem_pairs);
    return delay_base + (rel >> 1u);
}

void PrepareChannelPtrs(i16* delay_base, u32 cursor, u32 base, u32 span, u32 ch,
                        const std::array<u16, kReverbRegisterCount>& r, ReverbTapPtrs& p, u32& safe_pairs) noexcept {
    const u16 same = (ch == 0u) ? r[kRevMLSame] : r[kRevMRSame];
    const u16 diff = (ch == 0u) ? r[kRevMLDiff] : r[kRevMRDiff];
    const u16 d_same = (ch == 0u) ? r[kRevDLSame] : r[kRevDRSame];
    const u16 d_diff = (ch == 0u) ? r[kRevDRDiff] : r[kRevDLDiff];
    const u16 apf1 = (ch == 0u) ? r[kRevMLApf1] : r[kRevMRApf1];
    const u16 apf2 = (ch == 0u) ? r[kRevMLApf2] : r[kRevMRApf2];

    p.m_same = ComputeTapPtr(delay_base, cursor, base, span, same, 0, safe_pairs);
    p.m_same_prev = ComputeTapPtr(delay_base, cursor, base, span, same, -2, safe_pairs);
    p.d_same = ComputeTapPtr(delay_base, cursor, base, span, d_same, 0, safe_pairs);
    p.m_diff = ComputeTapPtr(delay_base, cursor, base, span, diff, 0, safe_pairs);
    p.m_diff_prev = ComputeTapPtr(delay_base, cursor, base, span, diff, -2, safe_pairs);
    p.d_diff = ComputeTapPtr(delay_base, cursor, base, span, d_diff, 0, safe_pairs);
    p.m_comb[0] =
        ComputeTapPtr(delay_base, cursor, base, span, (ch == 0u) ? r[kRevMLComb1] : r[kRevMRComb1], 0, safe_pairs);
    p.m_comb[1] =
        ComputeTapPtr(delay_base, cursor, base, span, (ch == 0u) ? r[kRevMLComb2] : r[kRevMRComb2], 0, safe_pairs);
    p.m_comb[2] =
        ComputeTapPtr(delay_base, cursor, base, span, (ch == 0u) ? r[kRevMLComb3] : r[kRevMRComb3], 0, safe_pairs);
    p.m_comb[kCombLastIdx] =
        ComputeTapPtr(delay_base, cursor, base, span, (ch == 0u) ? r[kRevMLComb4] : r[kRevMRComb4], 0, safe_pairs);
    p.d_apf1 = ComputeTapPtr(delay_base, cursor, base, span, static_cast<u16>(apf1 - r[kRevDApf1]), 0, safe_pairs);
    p.m_apf1 = ComputeTapPtr(delay_base, cursor, base, span, apf1, 0, safe_pairs);
    p.d_apf2 = ComputeTapPtr(delay_base, cursor, base, span, static_cast<u16>(apf2 - r[kRevDApf2]), 0, safe_pairs);
    p.m_apf2 = ComputeTapPtr(delay_base, cursor, base, span, apf2, 0, safe_pairs);
}

struct ReverbCoeffs {
    i32 v_in_l = 0;
    i32 v_in_r = 0;
    i32 v_wall = 0;
    i32 v_iir = 0;
    i32 v_iir_prev = 0;
    i32 v_apf1 = 0;
    i32 v_apf2 = 0;
    std::array<i32, kCombCount> v_comb{};
};

[[nodiscard]] ReverbCoeffs MakeReverbCoeffs(const std::array<u16, kReverbRegisterCount>& r) noexcept {
    return ReverbCoeffs{
        .v_in_l = SpuS16(r[kRevVLIn]),
        .v_in_r = SpuS16(r[kRevVRIn]),
        .v_wall = SpuS16(r[kRevVWall]),
        .v_iir = SpuS16(r[kRevVIir]),
        .v_iir_prev = static_cast<i16>((kIirComplementBase - r[kRevVIir]) & kIirEvenMask),
        .v_apf1 = SpuS16(r[kRevVApf1]),
        .v_apf2 = SpuS16(r[kRevVApf2]),
        .v_comb = {SpuS16(r[kRevVComb1]), SpuS16(r[kRevVComb2]), SpuS16(r[kRevVComb3]), SpuS16(r[kRevVComb4])},
    };
}

[[nodiscard]] i16 StepNetworkPtrs(const ReverbTapPtrs& p, const ReverbCoeffs& k, u32 ch, i32 in_sample,
                                  usize sample_off, bool write_enabled) noexcept {
    const i32 vin = Rmul(in_sample, (ch == 0u) ? k.v_in_l : k.v_in_r);

    if (write_enabled) {
        const i32 a = Clamp16((vin + Rmul(p.d_same[sample_off], k.v_wall)) >> 1);
        p.m_same[sample_off] = Clamp16((Rmul(a, k.v_iir) + Rmul(p.m_same_prev[sample_off], k.v_iir_prev)) >> 1);
        const i32 b = Clamp16((vin + Rmul(p.d_diff[sample_off], k.v_wall)) >> 1);
        p.m_diff[sample_off] = Clamp16((Rmul(b, k.v_iir) + Rmul(p.m_diff_prev[sample_off], k.v_iir_prev)) >> 1);
    }

    const i32 fa = p.d_apf1[sample_off];
    const i32 comb_sum = Rmul(p.m_comb[0][sample_off], k.v_comb[0]) + Rmul(p.m_comb[1][sample_off], k.v_comb[1]) +
                         Rmul(p.m_comb[2][sample_off], k.v_comb[2]) +
                         Rmul(p.m_comb[kCombLastIdx][sample_off], k.v_comb[kCombLastIdx]);
    const i32 ma = Clamp16((comb_sum + Rmul(fa, -k.v_apf1)) >> 1);
    if (write_enabled) p.m_apf1[sample_off] = static_cast<i16>(ma);

    const i32 fb = p.d_apf2[sample_off];
    const i32 mb = Clamp16((2 * fa + Rmul(ma, k.v_apf1) + Rmul(fb, -k.v_apf2)) >> 1);
    if (write_enabled) p.m_apf2[sample_off] = static_cast<i16>(mb);
    return Clamp16((2 * fb + Rmul(mb, k.v_apf2)) >> 1);
}

void AdvanceCursor(u32& cursor, u32 base, u32 pairs) noexcept {
    const u32 span = static_cast<u32>(kSpuRamBytes) - base;
    if (span == 0u) return;
    const u32 rel = (cursor >= base) ? (cursor - base) : 0u;
    const u32 adv = (pairs * 2u) % span;
    const u32 next = rel + adv;
    cursor = base + ((next >= span) ? (next - span) : next);
}

} // namespace

void SPUSynth::StudioHdDeleter::operator()(extras::StudioHdReverb* ptr) const noexcept {
    if (ptr == nullptr) return;
    std::destroy_at(ptr);
    core::HeapFree(ptr);
}

void SPUSynth::DeleteStudioHd(void* ptr) noexcept {
    StudioHdDeleter{}(static_cast<extras::StudioHdReverb*>(ptr));
}

SPUSynth::SPUSynth() : m_rt_sample_bank(new SampleBank()), m_voices(kSpuVoiceCount), m_voice_eon(kSpuVoiceCount, 0u) {
    m_rev.delay_buf.assign(kSpuRamBytes / 2u, static_cast<i16>(0));
    ResetUnlocked();
}

SPUSynth::~SPUSynth() {
    SpuCommand cmd{};
    while (m_cmd_ring.Pop(cmd)) {
        if (cmd.payload != nullptr && cmd.deleter != nullptr) {
            cmd.deleter(cmd.payload);
        }
    }
    ReclaimRetiredResources();
    delete m_rt_sample_bank;
    m_rt_sample_bank = nullptr;
}

void SPUSynth::ReserveReverbDelaySamples(usize sample_count) {
    const usize target = std::max(sample_count, kSpuRamBytes / 2u);
    if (target <= m_producer_reverb_delay_samples) return;
    auto* payload = new (std::nothrow) ReverbDelayPayload{};
    if (payload == nullptr) {
        m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    payload->delay_buf.resize(target, static_cast<i16>(0));
    m_producer_reverb_delay_samples = target;
    SpuCommand cmd{};
    cmd.kind = CmdKind::ResizeReverbDelay;
    cmd.payload = payload;
    cmd.deleter = &SPUSynth::DeleteReverbDelay;
    (void)PushAllocatingCommand(cmd);
}

void SPUSynth::SetReverbQuality(ReverbQuality quality) {
    m_producer_reverb_quality = quality;
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetReverbQuality;
    cmd.arg_a = static_cast<u32>(quality);
    if (quality == ReverbQuality::StudioHd && !m_studio_hd_allocated.load(std::memory_order_acquire)) {
        void* raw = core::HeapAlloc(sizeof(extras::StudioHdReverb), alignof(extras::StudioHdReverb));
        if (raw != nullptr) {
            auto* hd = std::construct_at(static_cast<extras::StudioHdReverb*>(raw));
            cmd.payload = hd;
            cmd.deleter = &SPUSynth::DeleteStudioHd;
            if (PushAllocatingCommand(cmd)) {
                m_studio_hd_allocated.store(true, std::memory_order_release);
            }
            return;
        }
    }
    (void)PushCommand(cmd);
}

void SPUSynth::ResetStudioHd() noexcept {
    if (m_studio_hd) m_studio_hd->Reset();
}

i16 SPUSynth::StepReverbNetworkScalar(u32 ch, i32 input) noexcept {
    const auto& r = m_hw.reverb_regs;
    const u32 base = (static_cast<u32>(m_hw.reverb_work_addr) << kAddrShift) & kSpuRamMask;
    const u16 same = (ch == 0u) ? r[kRevMLSame] : r[kRevMRSame];
    const u16 diff = (ch == 0u) ? r[kRevMLDiff] : r[kRevMRDiff];
    const u16 d_same = (ch == 0u) ? r[kRevDLSame] : r[kRevDRSame];
    const u16 d_diff = (ch == 0u) ? r[kRevDRDiff] : r[kRevDLDiff];
    const u16 apf1 = (ch == 0u) ? r[kRevMLApf1] : r[kRevMRApf1];
    const u16 apf2 = (ch == 0u) ? r[kRevMLApf2] : r[kRevMRApf2];

    const auto rd = [&](u16 off, i32 extra) noexcept -> i32 {
        return ReadDelayS16(m_rev.delay_buf, ReverbAddress(m_hw.reverb_cursor, base, off, extra));
    };
    const auto wr = [&](u16 off, i32 val) noexcept {
        if (m_hw.reverb_master_enable) {
            WriteDelayS16(m_rev.delay_buf, ReverbAddress(m_hw.reverb_cursor, base, off, 0), val);
        }
    };

    const i32 vin = Rmul(input, SpuS16((ch == 0u) ? r[kRevVLIn] : r[kRevVRIn]));
    const i32 vwall = SpuS16(r[kRevVWall]);
    const i32 iir = SpuS16(r[kRevVIir]);
    const i32 iir_prev = static_cast<i16>((kIirComplementBase - r[kRevVIir]) & kIirEvenMask);
    const i32 vapf1 = SpuS16(r[kRevVApf1]);
    const i32 vapf2 = SpuS16(r[kRevVApf2]);

    const i32 a = Clamp16((vin + Rmul(rd(d_same, 0), vwall)) >> 1);
    wr(same, (Rmul(a, iir) + Rmul(rd(same, -2), iir_prev)) >> 1);
    const i32 b = Clamp16((vin + Rmul(rd(d_diff, 0), vwall)) >> 1);
    wr(diff, (Rmul(b, iir) + Rmul(rd(diff, -2), iir_prev)) >> 1);

    const i32 fa = rd(static_cast<u16>(apf1 - r[kRevDApf1]), 0);
    const i32 comb = Rmul(rd((ch == 0u) ? r[kRevMLComb1] : r[kRevMRComb1], 0), SpuS16(r[kRevVComb1])) +
                     Rmul(rd((ch == 0u) ? r[kRevMLComb2] : r[kRevMRComb2], 0), SpuS16(r[kRevVComb2])) +
                     Rmul(rd((ch == 0u) ? r[kRevMLComb3] : r[kRevMRComb3], 0), SpuS16(r[kRevVComb3])) +
                     Rmul(rd((ch == 0u) ? r[kRevMLComb4] : r[kRevMRComb4], 0), SpuS16(r[kRevVComb4]));
    const i32 ma = Clamp16((comb + Rmul(fa, -vapf1)) >> 1);
    wr(apf1, ma);

    const i32 fb = rd(static_cast<u16>(apf2 - r[kRevDApf2]), 0);
    const i32 mb = Clamp16((2 * fa + Rmul(ma, vapf1) + Rmul(fb, -vapf2)) >> 1);
    wr(apf2, mb);
    return Clamp16((2 * fb + Rmul(mb, vapf2)) >> 1);
}

void SPUSynth::ProcessHardwareReverbBlockReferenceDrained(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                                          u32 frames) noexcept {
    const u32 base = (static_cast<u32>(m_hw.reverb_work_addr) << kAddrShift) & kSpuRamMask;
    for (u32 i = 0u; i < frames; ++i) {
        const u32 n = m_hw.ticks;
        const u32 ch = n & 1u;
        const u32 half_idx = (n >> 1u) & kReverbHalfMask;
        WriteInputHalfMirror(m_rev.in_half_l, ch, half_idx, in_l[i]);
        WriteInputHalfMirror(m_rev.in_half_r, ch, half_idx, in_r[i]);

        const i32 ds = DownsampleFromHalf<&ReverbFirDot20Scalar>((ch == 0u) ? m_rev.in_half_l : m_rev.in_half_r,
                                                                 n - kReverbDownDelay);
        const i16 rev_val = StepReverbNetworkScalar(ch, ds);
        WriteOutputRingMirror(m_rev.out_ring[ch].data(), (m_rev.out_ticks[ch]++) & kReverbOutMask, rev_val);

        if (ch == 1u) AdvanceCursor(m_hw.reverb_cursor, base, 1u);
        out_l[i] = UpsampleFromRing<&ReverbFirDot20Scalar>(m_rev.out_ring[0].data(), m_rev.out_ticks[0], ch == 1u);
        out_r[i] = UpsampleFromRing<&ReverbFirDot20Scalar>(m_rev.out_ring[1].data(), m_rev.out_ticks[1], ch == 0u);
        ++m_hw.ticks;
    }
}

void SPUSynth::ProcessHardwareReverbBlockReference(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                                   u32 frames) noexcept {
    DrainCommandsRt();
    ProcessHardwareReverbBlockReferenceDrained(in_l, in_r, out_l, out_r, frames);
}

namespace {

struct ReverbChunkContext {
    std::array<std::array<i16, kReverbInputRingSize>, 2>* in_half_l = nullptr;
    std::array<std::array<i16, kReverbInputRingSize>, 2>* in_half_r = nullptr;
    std::array<std::array<i16, kReverbOutputRingSize * 2u>, 2>* out_ring = nullptr;
    std::array<u32, 2>* out_ticks = nullptr;
    ReverbCoeffs coeffs{};
    const std::array<ReverbTapPtrs, 2>* ptrs = nullptr;
    const i16* in_l = nullptr;
    const i16* in_r = nullptr;
    i32* out_l = nullptr;
    i32* out_r = nullptr;
    u32 safe_pairs = 0u;
    u32 ticks = 0u;
    bool write_enabled = false;
};

template <i32 (*FirFn)(const i16*) noexcept>
__attribute__((always_inline)) inline u32 RunReverbChunkLoop(ReverbChunkContext& c) noexcept {
    u32 n = c.ticks;
    for (u32 p = 0u; p < c.safe_pairs; ++p) {
        const usize i0 = static_cast<usize>(p) * 2u;
        const usize i1 = i0 + 1u;
        const u32 h0 = (n >> 1u) & kReverbHalfMask;

        WriteInputHalfMirror(*c.in_half_l, 0u, h0, c.in_l[i0]);
        WriteInputHalfMirror(*c.in_half_r, 0u, h0, c.in_r[i0]);
        const u32 c0 = n - kReverbDownDelay;
        const i32 ds0 = Clamp16(static_cast<i32>(
            ((static_cast<i64>((*c.in_half_l)[c0 & 1u][(c0 >> 1u) & kReverbHalfMask]) << kFractionBits) +
             static_cast<i64>(
                 FirFn(&(*c.in_half_l)[(c0 & 1u) ^ 1u][((c0 - (kReverbFirTapCount - 1u)) >> 1u) & kReverbHalfMask]))) >>
            (kFractionBits + 1u)));
        const i16 rev0 = StepNetworkPtrs((*c.ptrs)[0], c.coeffs, 0u, ds0, p, c.write_enabled);
        WriteOutputRingMirror((*c.out_ring)[0].data(), ((*c.out_ticks)[0]++) & kReverbOutMask, rev0);
        c.out_l[i0] =
            Clamp16(FirFn((*c.out_ring)[0].data() + (((*c.out_ticks)[0] - kReverbFirTapCount) & kReverbOutMask)) >>
                    kFractionBits);
        c.out_r[i0] = (*c.out_ring)[1][((*c.out_ticks)[1] - kReverbUpDelay) & kReverbOutMask];
        ++n;

        WriteInputHalfMirror(*c.in_half_l, 1u, h0, c.in_l[i1]);
        WriteInputHalfMirror(*c.in_half_r, 1u, h0, c.in_r[i1]);
        const u32 c1 = n - kReverbDownDelay;
        const i32 ds1 = Clamp16(static_cast<i32>(
            ((static_cast<i64>((*c.in_half_r)[c1 & 1u][(c1 >> 1u) & kReverbHalfMask]) << kFractionBits) +
             static_cast<i64>(
                 FirFn(&(*c.in_half_r)[(c1 & 1u) ^ 1u][((c1 - (kReverbFirTapCount - 1u)) >> 1u) & kReverbHalfMask]))) >>
            (kFractionBits + 1u)));
        const i16 rev1 = StepNetworkPtrs((*c.ptrs)[1], c.coeffs, 1u, ds1, p, c.write_enabled);
        WriteOutputRingMirror((*c.out_ring)[1].data(), ((*c.out_ticks)[1]++) & kReverbOutMask, rev1);
        c.out_l[i1] = (*c.out_ring)[0][((*c.out_ticks)[0] - kReverbUpDelay) & kReverbOutMask];
        c.out_r[i1] =
            Clamp16(FirFn((*c.out_ring)[1].data() + (((*c.out_ticks)[1] - kReverbFirTapCount) & kReverbOutMask)) >>
                    kFractionBits);
        ++n;
    }
    return n;
}

u32 ReverbChunkScalar(ReverbChunkContext& c) noexcept {
    return RunReverbChunkLoop<&ReverbFirDot20Scalar>(c);
}

#if BOF3_REV_SIMD_X86_ATTR || BOF3_REV_SIMD_MSVC
  #if BOF3_REV_SIMD_X86_ATTR
__attribute__((target("sse2"), always_inline)) inline
  #endif
    i32 FirDot20InlineSse2(const i16* s) noexcept {
    const __m128i t0 = _mm_load_si128(reinterpret_cast<const __m128i*>(kRevChunkFirTaps.data()));
    const __m128i t1 = _mm_load_si128(reinterpret_cast<const __m128i*>(kRevChunkFirTaps.data() + 8u));
    const __m128i t2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(kRevChunkFirTaps.data() + 16u));
    const __m128i s0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s));
    const __m128i s1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 8u));
    const __m128i s2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(s + 16u));
    __m128i acc = _mm_add_epi32(_mm_madd_epi16(s0, t0), _mm_madd_epi16(s1, t1));
    acc = _mm_add_epi32(acc, _mm_madd_epi16(s2, t2));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(1, 0, 3, 2)));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_cvtsi128_si32(acc);
}

  #if BOF3_REV_SIMD_X86_ATTR
__attribute__((target("sse2")))
  #endif
u32 ReverbChunkSse2(ReverbChunkContext& c) noexcept {
    u32 n = c.ticks;
    for (u32 p = 0u; p < c.safe_pairs; ++p) {
        const usize i0 = static_cast<usize>(p) * 2u;
        const usize i1 = i0 + 1u;
        const u32 h0 = (n >> 1u) & kReverbHalfMask;
        WriteInputHalfMirror(*c.in_half_l, 0u, h0, c.in_l[i0]);
        WriteInputHalfMirror(*c.in_half_r, 0u, h0, c.in_r[i0]);
        const u32 c0 = n - kReverbDownDelay;
        const i32 ds0 = Clamp16(static_cast<i32>(
            ((static_cast<i64>((*c.in_half_l)[c0 & 1u][(c0 >> 1u) & kReverbHalfMask]) << kFractionBits) +
             static_cast<i64>(FirDot20InlineSse2(
                 &(*c.in_half_l)[(c0 & 1u) ^ 1u][((c0 - (kReverbFirTapCount - 1u)) >> 1u) & kReverbHalfMask]))) >>
            (kFractionBits + 1u)));
        const i16 rev0 = StepNetworkPtrs((*c.ptrs)[0], c.coeffs, 0u, ds0, p, c.write_enabled);
        WriteOutputRingMirror((*c.out_ring)[0].data(), ((*c.out_ticks)[0]++) & kReverbOutMask, rev0);
        c.out_l[i0] = Clamp16(
            FirDot20InlineSse2((*c.out_ring)[0].data() + (((*c.out_ticks)[0] - kReverbFirTapCount) & kReverbOutMask)) >>
            kFractionBits);
        c.out_r[i0] = (*c.out_ring)[1][((*c.out_ticks)[1] - kReverbUpDelay) & kReverbOutMask];
        ++n;

        WriteInputHalfMirror(*c.in_half_l, 1u, h0, c.in_l[i1]);
        WriteInputHalfMirror(*c.in_half_r, 1u, h0, c.in_r[i1]);
        const u32 c1 = n - kReverbDownDelay;
        const i32 ds1 = Clamp16(static_cast<i32>(
            ((static_cast<i64>((*c.in_half_r)[c1 & 1u][(c1 >> 1u) & kReverbHalfMask]) << kFractionBits) +
             static_cast<i64>(FirDot20InlineSse2(
                 &(*c.in_half_r)[(c1 & 1u) ^ 1u][((c1 - (kReverbFirTapCount - 1u)) >> 1u) & kReverbHalfMask]))) >>
            (kFractionBits + 1u)));
        const i16 rev1 = StepNetworkPtrs((*c.ptrs)[1], c.coeffs, 1u, ds1, p, c.write_enabled);
        WriteOutputRingMirror((*c.out_ring)[1].data(), ((*c.out_ticks)[1]++) & kReverbOutMask, rev1);
        c.out_l[i1] = (*c.out_ring)[0][((*c.out_ticks)[0] - kReverbUpDelay) & kReverbOutMask];
        c.out_r[i1] = Clamp16(
            FirDot20InlineSse2((*c.out_ring)[1].data() + (((*c.out_ticks)[1] - kReverbFirTapCount) & kReverbOutMask)) >>
            kFractionBits);
        ++n;
    }
    return n;
}

  #if BOF3_REV_SIMD_X86_ATTR
__attribute__((target("avx2"), always_inline)) inline
  #endif
    i32 FirDot20InlineAvx2(const i16* s, __m256i t01, __m128i t2) noexcept {
    const __m256i prod = _mm256_madd_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(s)), t01);
    const __m128i s2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(s + 16u));
    __m128i acc = _mm_add_epi32(_mm_add_epi32(_mm256_castsi256_si128(prod), _mm256_extracti128_si256(prod, 1)),
                                _mm_madd_epi16(s2, t2));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(1, 0, 3, 2)));
    acc = _mm_add_epi32(acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_cvtsi128_si32(acc);
}

  #if BOF3_REV_SIMD_X86_ATTR
__attribute__((target("avx2")))
  #endif
u32 ReverbChunkAvx2(ReverbChunkContext& c) noexcept {
    const __m256i t01 = _mm256_load_si256(reinterpret_cast<const __m256i*>(kRevChunkFirTaps.data()));
    const __m128i t2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(kRevChunkFirTaps.data() + 16u));
    u32 n = c.ticks;
    for (u32 p = 0u; p < c.safe_pairs; ++p) {
        const usize i0 = static_cast<usize>(p) * 2u;
        const usize i1 = i0 + 1u;
        const u32 h0 = (n >> 1u) & kReverbHalfMask;
        WriteInputHalfMirror(*c.in_half_l, 0u, h0, c.in_l[i0]);
        WriteInputHalfMirror(*c.in_half_r, 0u, h0, c.in_r[i0]);
        const u32 c0 = n - kReverbDownDelay;
        const i32 ds0 = Clamp16(static_cast<i32>(
            ((static_cast<i64>((*c.in_half_l)[c0 & 1u][(c0 >> 1u) & kReverbHalfMask]) << kFractionBits) +
             static_cast<i64>(FirDot20InlineAvx2(
                 &(*c.in_half_l)[(c0 & 1u) ^ 1u][((c0 - (kReverbFirTapCount - 1u)) >> 1u) & kReverbHalfMask], t01,
                 t2))) >>
            (kFractionBits + 1u)));
        const i16 rev0 = StepNetworkPtrs((*c.ptrs)[0], c.coeffs, 0u, ds0, p, c.write_enabled);
        WriteOutputRingMirror((*c.out_ring)[0].data(), ((*c.out_ticks)[0]++) & kReverbOutMask, rev0);
        c.out_l[i0] = Clamp16(
            FirDot20InlineAvx2((*c.out_ring)[0].data() + (((*c.out_ticks)[0] - kReverbFirTapCount) & kReverbOutMask),
                               t01, t2) >>
            kFractionBits);
        c.out_r[i0] = (*c.out_ring)[1][((*c.out_ticks)[1] - kReverbUpDelay) & kReverbOutMask];
        ++n;

        WriteInputHalfMirror(*c.in_half_l, 1u, h0, c.in_l[i1]);
        WriteInputHalfMirror(*c.in_half_r, 1u, h0, c.in_r[i1]);
        const u32 c1 = n - kReverbDownDelay;
        const i32 ds1 = Clamp16(static_cast<i32>(
            ((static_cast<i64>((*c.in_half_r)[c1 & 1u][(c1 >> 1u) & kReverbHalfMask]) << kFractionBits) +
             static_cast<i64>(FirDot20InlineAvx2(
                 &(*c.in_half_r)[(c1 & 1u) ^ 1u][((c1 - (kReverbFirTapCount - 1u)) >> 1u) & kReverbHalfMask], t01,
                 t2))) >>
            (kFractionBits + 1u)));
        const i16 rev1 = StepNetworkPtrs((*c.ptrs)[1], c.coeffs, 1u, ds1, p, c.write_enabled);
        WriteOutputRingMirror((*c.out_ring)[1].data(), ((*c.out_ticks)[1]++) & kReverbOutMask, rev1);
        c.out_l[i1] = (*c.out_ring)[0][((*c.out_ticks)[0] - kReverbUpDelay) & kReverbOutMask];
        c.out_r[i1] = Clamp16(
            FirDot20InlineAvx2((*c.out_ring)[1].data() + (((*c.out_ticks)[1] - kReverbFirTapCount) & kReverbOutMask),
                               t01, t2) >>
            kFractionBits);
        ++n;
    }
    return n;
}
#endif

#if BOF3_REV_SIMD_NEON
inline i32 FirDot20InlineNeon(const i16* s) noexcept {
    const int16x8_t t0 = vld1q_s16(kRevChunkFirTaps.data());
    const int16x8_t t1 = vld1q_s16(kRevChunkFirTaps.data() + 8u);
    const int16x4_t t2 = vld1_s16(kRevChunkFirTaps.data() + 16u);
    const int16x8_t s0 = vld1q_s16(s);
    const int16x8_t s1 = vld1q_s16(s + 8u);
    const int16x4_t s2 = vld1_s16(s + 16u);
    int32x4_t acc = vmull_s16(vget_low_s16(s0), vget_low_s16(t0));
    acc = vmlal_s16(acc, vget_high_s16(s0), vget_high_s16(t0));
    acc = vmlal_s16(acc, vget_low_s16(s1), vget_low_s16(t1));
    acc = vmlal_s16(acc, vget_high_s16(s1), vget_high_s16(t1));
    acc = vmlal_s16(acc, s2, t2);
  #if defined(__aarch64__) || defined(_M_ARM64)
    return vaddvq_s32(acc);
  #else
    const int32x2_t sum = vadd_s32(vget_low_s32(acc), vget_high_s32(acc));
    return vget_lane_s32(vpadd_s32(sum, sum), 0);
  #endif
}

u32 ReverbChunkNeon(ReverbChunkContext& c) noexcept {
    return RunReverbChunkLoop<&FirDot20InlineNeon>(c);
}
#endif

using ReverbChunkFn = u32 (*)(ReverbChunkContext&) noexcept;

ReverbChunkFn SelectReverbChunkFn() noexcept {
#if BOF3_REV_SIMD_X86_ATTR || BOF3_REV_SIMD_MSVC
    const ::core::CpuCapabilities& caps = ::core::CpuFeatures();
    if (caps.has_avx2) return &ReverbChunkAvx2;
    if (caps.has_sse2) return &ReverbChunkSse2;
#elif BOF3_REV_SIMD_NEON
    return &ReverbChunkNeon;
#endif
    return &ReverbChunkScalar;
}

} // namespace

u32 SPUSynth::ReverbProcessChunk(u32 pairs, const i16* in_l, const i16* in_r, i32* out_l, i32* out_r) noexcept {
    const u32 base = (static_cast<u32>(m_hw.reverb_work_addr) << kAddrShift) & kSpuRamMask;
    const u32 span = static_cast<u32>(kSpuRamBytes) - base;
    if (span < 2u || m_hw.reverb_cursor < base) return 0u;

    u32 safe_pairs = std::min(pairs, (span - (m_hw.reverb_cursor - base)) >> 1u);
    std::array<ReverbTapPtrs, 2> ptrs{};
    i16* const delay_base = m_rev.delay_buf.data() + (base >> 1u);
    PrepareChannelPtrs(delay_base, m_hw.reverb_cursor, base, span, 0u, m_hw.reverb_regs, ptrs[0], safe_pairs);
    PrepareChannelPtrs(delay_base, m_hw.reverb_cursor, base, span, 1u, m_hw.reverb_regs, ptrs[1], safe_pairs);
    if (safe_pairs == 0u) return 0u;

    ReverbChunkContext ctx{
        .in_half_l = &m_rev.in_half_l,
        .in_half_r = &m_rev.in_half_r,
        .out_ring = &m_rev.out_ring,
        .out_ticks = &m_rev.out_ticks,
        .coeffs = MakeReverbCoeffs(m_hw.reverb_regs),
        .ptrs = &ptrs,
        .in_l = in_l,
        .in_r = in_r,
        .out_l = out_l,
        .out_r = out_r,
        .safe_pairs = safe_pairs,
        .ticks = m_hw.ticks,
        .write_enabled = m_hw.reverb_master_enable,
    };
    static const ReverbChunkFn k_fn = SelectReverbChunkFn();
    m_hw.ticks = k_fn(ctx);
    AdvanceCursor(m_hw.reverb_cursor, base, safe_pairs);
    return safe_pairs;
}

void SPUSynth::ProcessHardwareReverbBlockDrained(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                                 u32 frames) noexcept {
    u32 pos = 0u;
    if ((m_hw.ticks & 1u) != 0u && pos < frames) {
        ProcessHardwareReverbBlockReferenceDrained(in_l + pos, in_r + pos, out_l + pos, out_r + pos, 1u);
        ++pos;
    }
    while (pos + 2u <= frames) {
        const u32 rem_pairs = (frames - pos) >> 1u;
        const u32 done_pairs = ReverbProcessChunk(rem_pairs, in_l + pos, in_r + pos, out_l + pos, out_r + pos);
        if (done_pairs == 0u) {
            ProcessHardwareReverbBlockReferenceDrained(in_l + pos, in_r + pos, out_l + pos, out_r + pos, 2u);
            pos += 2u;
        } else {
            pos += done_pairs * 2u;
        }
    }
    if (pos < frames) {
        ProcessHardwareReverbBlockReferenceDrained(in_l + pos, in_r + pos, out_l + pos, out_r + pos, frames - pos);
    }
}

void SPUSynth::ProcessHardwareReverbBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                          u32 frames) noexcept {
    DrainCommandsRt();
    ProcessHardwareReverbBlockDrained(in_l, in_r, out_l, out_r, frames);
}

void SPUSynth::ProcessReverbStudioHd(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames) noexcept {
    if (!m_studio_hd) {
        std::fill_n(out_l, frames, 0);
        std::fill_n(out_r, frames, 0);
        return;
    }
    m_studio_hd->ProcessBlock(in_l, in_r, out_l, out_r, frames, static_cast<i16>(m_hw.reverb_regs[kRevVWall]),
                              static_cast<i16>(m_hw.reverb_regs[kRevVIir]));
    m_hw.ticks += frames;
}

} // namespace bof3::audio
