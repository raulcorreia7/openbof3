// [bof3:spu-reverb] Source: PS1 SPU 22.05 kHz hardware reverb with dedicated growable i16 delay buffer.
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/memory/arena.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>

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
constexpr u32 kByteShift = 8u;
constexpr u16 kByteMask = 0xFFu;
constexpr usize kCombCount = 4u;
constexpr usize kCombLastIdx = 3u;
constexpr f32 kHdFeedbackMin = 0.1f;
constexpr f32 kHdFeedbackMax = 0.92f;
constexpr f32 kHdDampScale = 0.4f;
constexpr f32 kHdDampMin = 0.05f;
constexpr f32 kHdDampMax = 0.85f;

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
    return static_cast<i16>(std::clamp(value, kI16Min, kI16Max));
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
    const usize idx = static_cast<usize>(byte_addr >> 1u);
    return idx < buf.size() ? buf[idx] : static_cast<i16>(0);
}

void WriteDelayS16(std::vector<i16>& buf, u32 byte_addr, i32 value) noexcept {
    const usize idx = static_cast<usize>(byte_addr >> 1u);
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

[[nodiscard]] i16 StepNetworkPtrs(const ReverbTapPtrs& p, const std::array<u16, kReverbRegisterCount>& r, u32 ch,
                                  i32 in_sample, usize sample_off, bool write_enabled) noexcept {
    const i32 vin = Rmul(in_sample, SpuS16((ch == 0u) ? r[kRevVLIn] : r[kRevVRIn]));
    const i32 vwall = SpuS16(r[kRevVWall]);
    const i32 iir = SpuS16(r[kRevVIir]);
    const i32 iir_prev = static_cast<i16>((kIirComplementBase - r[kRevVIir]) & kIirEvenMask);
    const i32 vapf1 = SpuS16(r[kRevVApf1]);
    const i32 vapf2 = SpuS16(r[kRevVApf2]);

    if (write_enabled) {
        const i32 a = Clamp16((vin + Rmul(p.d_same[sample_off], vwall)) >> 1);
        p.m_same[sample_off] = Clamp16((Rmul(a, iir) + Rmul(p.m_same_prev[sample_off], iir_prev)) >> 1);
        const i32 b = Clamp16((vin + Rmul(p.d_diff[sample_off], vwall)) >> 1);
        p.m_diff[sample_off] = Clamp16((Rmul(b, iir) + Rmul(p.m_diff_prev[sample_off], iir_prev)) >> 1);
    }

    const i32 fa = p.d_apf1[sample_off];
    const i32 comb_sum = Rmul(p.m_comb[0][sample_off], SpuS16(r[kRevVComb1])) +
                         Rmul(p.m_comb[1][sample_off], SpuS16(r[kRevVComb2])) +
                         Rmul(p.m_comb[2][sample_off], SpuS16(r[kRevVComb3])) +
                         Rmul(p.m_comb[kCombLastIdx][sample_off], SpuS16(r[kRevVComb4]));
    const i32 ma = Clamp16((comb_sum + Rmul(fa, -vapf1)) >> 1);
    if (write_enabled) p.m_apf1[sample_off] = static_cast<i16>(ma);

    const i32 fb = p.d_apf2[sample_off];
    const i32 mb = Clamp16((2 * fa + Rmul(ma, vapf1) + Rmul(fb, -vapf2)) >> 1);
    if (write_enabled) p.m_apf2[sample_off] = static_cast<i16>(mb);
    return Clamp16((2 * fb + Rmul(mb, vapf2)) >> 1);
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

// Opt-in lazy-allocated 8x8 Hadamard FDN + Dark Velvet Noise StudioHd reverb.
// Strictly outside SpuHardwareSnapshot (zero overhead when ReverbQuality::Hardware is active).
struct SPUSynth::StudioHdReverbState {
    static constexpr usize kLines = 8u;
    static constexpr usize kMaxDelay = 4096u;
    static constexpr usize kVelvetTaps = 8u;
    static constexpr f32 kHadamardNorm = 0.35355339f; // 1 / sqrt(8)
    static constexpr f32 kInvInt16 = 1.0f / 32768.0f;
    static constexpr f32 kInt16Scale = 32768.0f;
    static constexpr f32 kBaseFeedback = 0.72f;
    static constexpr f32 kBaseDamp = 0.32f;
    static constexpr f32 kVelvetGain = 0.12f;
    static constexpr f32 kOutputGain = 0.35f;
    static constexpr u32 kFloatExpMask = 0x7F800000u;

    // Mutually prime delay line lengths for metallic-free 8x8 FDN diffusion at 44.1 kHz.
    static constexpr std::array<usize, kLines> kDelayLens = {
        1187u, 1399u, 1621u, 1877u, 2143u, 2447u, 2791u, 3169u,
    };
    // Dark Velvet Noise sparse early-reflection tap offsets and signs.
    static constexpr std::array<usize, kVelvetTaps> kVelvetOffsets = {
        37u, 113u, 229u, 389u, 571u, 769u, 991u, 1237u,
    };
    static constexpr std::array<f32, kVelvetTaps> kVelvetSigns = {
        1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f, 1.0f,
    };

    std::array<std::array<f32, kMaxDelay>, kLines> delay_buf{};
    std::array<usize, kLines> write_pos{};
    std::array<f32, kLines> damp_state{};
    std::array<f32, kMaxDelay> velvet_buf{};
    usize velvet_pos = 0u;
    f32 velvet_lp = 0.0f;

    void Reset() noexcept {
        for (auto& buf : delay_buf) buf.fill(0.0f);
        write_pos.fill(0u);
        damp_state.fill(0.0f);
        velvet_buf.fill(0.0f);
        velvet_pos = 0u;
        velvet_lp = 0.0f;
    }

    [[nodiscard]] static f32 FlushDenormal(f32 x) noexcept {
        return (std::bit_cast<u32>(x) & kFloatExpMask) == 0u ? 0.0f : x;
    }

    // Fast orthogonal 8x8 Walsh-Hadamard transform (in-place).
    static void Hadamard8(std::array<f32, kLines>& v) noexcept {
        for (usize step = 1u; step < kLines; step <<= 1u) {
            for (usize i = 0u; i < kLines; i += step * 2u) {
                for (usize j = 0u; j < step; ++j) {
                    const f32 a = v[i + j];
                    const f32 b = v[i + j + step];
                    v[i + j] = a + b;
                    v[i + j + step] = a - b;
                }
            }
        }
        for (f32& x : v) x *= kHadamardNorm;
    }

    void StepStereo(f32 in_l, f32 in_r, f32 feedback, f32 damp, f32& out_l, f32& out_r) noexcept {
        // Dark Velvet Noise early reflection diffuser.
        const f32 mono_in = 0.5f * (in_l + in_r);
        velvet_lp = FlushDenormal(velvet_lp * damp + mono_in * (1.0f - damp));
        velvet_buf[velvet_pos] = velvet_lp;
        f32 er_l = 0.0f;
        f32 er_r = 0.0f;
        for (usize t = 0u; t < kVelvetTaps; ++t) {
            const usize idx = (velvet_pos + kMaxDelay - kVelvetOffsets[t]) & (kMaxDelay - 1u);
            const f32 tap = velvet_buf[idx] * kVelvetSigns[t];
            if ((t & 1u) == 0u) {
                er_l += tap;
            } else {
                er_r += tap;
            }
        }
        velvet_pos = (velvet_pos + 1u) & (kMaxDelay - 1u);

        // 8x8 Hadamard FDN late reverb tail.
        std::array<f32, kLines> read{};
        for (usize i = 0u; i < kLines; ++i) {
            read[i] = delay_buf[i][write_pos[i]];
        }
        std::array<f32, kLines> mixed = read;
        Hadamard8(mixed);

        const f32 damp_inv = 1.0f - damp;
        for (usize i = 0u; i < kLines; ++i) {
            const f32 inject = ((i & 1u) == 0u ? in_l : in_r) + ((i & 1u) == 0u ? er_l : er_r) * kVelvetGain;
            const f32 damped = FlushDenormal(mixed[i] * damp_inv + damp_state[i] * damp);
            damp_state[i] = damped;
            delay_buf[i][write_pos[i]] = FlushDenormal(inject + damped * feedback);
            usize next = write_pos[i] + 1u;
            if (next >= kDelayLens[i]) next = 0u;
            write_pos[i] = next;
        }

        f32 sum_l = 0.0f;
        f32 sum_r = 0.0f;
        for (usize i = 0u; i < kLines; i += 2u) {
            sum_l += read[i];
            sum_r += read[i + 1u];
        }
        out_l = (sum_l + er_l * kVelvetGain) * kOutputGain;
        out_r = (sum_r + er_r * kVelvetGain) * kOutputGain;
    }
};

void SPUSynth::StudioHdDeleter::operator()(StudioHdReverbState* ptr) const noexcept {
    if (ptr == nullptr) return;
    std::destroy_at(ptr);
    core::HeapFree(ptr);
}

SPUSynth::SPUSynth() : m_voices(kSpuVoiceCount), m_voice_eon(kSpuVoiceCount, 0u) {
    m_rev.delay_buf.assign(kSpuRamBytes / 2u, static_cast<i16>(0));
    ResetUnlocked();
}

SPUSynth::~SPUSynth() = default;

void SPUSynth::ReserveReverbDelaySamples(usize sample_count) {
    RtSpinLock lock{m_rt_lock};
    const usize target = std::max(sample_count, kSpuRamBytes / 2u);
    if (target > m_rev.delay_buf.size()) {
        m_rev.delay_buf.resize(target, static_cast<i16>(0));
    }
}

void SPUSynth::SetReverbQuality(ReverbQuality quality) {
    RtSpinLock lock{m_rt_lock};
    m_reverb_quality = quality;
    if (quality == ReverbQuality::StudioHd && !m_studio_hd) {
        void* raw = core::HeapAlloc(sizeof(StudioHdReverbState), alignof(StudioHdReverbState));
        if (raw != nullptr) {
            m_studio_hd.reset(std::construct_at(static_cast<StudioHdReverbState*>(raw)));
        }
    }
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

void SPUSynth::ProcessHardwareReverbBlockReference(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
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

    u32 n = m_hw.ticks;
    for (u32 p = 0u; p < safe_pairs; ++p) {
        const usize i0 = static_cast<usize>(p) * 2u;
        const usize i1 = i0 + 1u;
        const u32 h0 = (n >> 1u) & kReverbHalfMask;

        WriteInputHalfMirror(m_rev.in_half_l, 0u, h0, in_l[i0]);
        WriteInputHalfMirror(m_rev.in_half_r, 0u, h0, in_r[i0]);
        const i32 ds0 = DownsampleFromHalf<&ReverbFirDot20Simd>(m_rev.in_half_l, n - kReverbDownDelay);
        const i16 rev0 = StepNetworkPtrs(ptrs[0], m_hw.reverb_regs, 0u, ds0, p, m_hw.reverb_master_enable);
        WriteOutputRingMirror(m_rev.out_ring[0].data(), (m_rev.out_ticks[0]++) & kReverbOutMask, rev0);
        out_l[i0] = UpsampleFromRing<&ReverbFirDot20Simd>(m_rev.out_ring[0].data(), m_rev.out_ticks[0], false);
        out_r[i0] = UpsampleFromRing<&ReverbFirDot20Simd>(m_rev.out_ring[1].data(), m_rev.out_ticks[1], true);
        ++n;

        WriteInputHalfMirror(m_rev.in_half_l, 1u, h0, in_l[i1]);
        WriteInputHalfMirror(m_rev.in_half_r, 1u, h0, in_r[i1]);
        const i32 ds1 = DownsampleFromHalf<&ReverbFirDot20Simd>(m_rev.in_half_r, n - kReverbDownDelay);
        const i16 rev1 = StepNetworkPtrs(ptrs[1], m_hw.reverb_regs, 1u, ds1, p, m_hw.reverb_master_enable);
        WriteOutputRingMirror(m_rev.out_ring[1].data(), (m_rev.out_ticks[1]++) & kReverbOutMask, rev1);
        out_l[i1] = UpsampleFromRing<&ReverbFirDot20Simd>(m_rev.out_ring[0].data(), m_rev.out_ticks[0], true);
        out_r[i1] = UpsampleFromRing<&ReverbFirDot20Simd>(m_rev.out_ring[1].data(), m_rev.out_ticks[1], false);
        ++n;
    }

    m_hw.ticks = n;
    AdvanceCursor(m_hw.reverb_cursor, base, safe_pairs);
    return safe_pairs;
}

void SPUSynth::ProcessHardwareReverbBlock(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r,
                                          u32 frames) noexcept {
    u32 pos = 0u;
    if ((m_hw.ticks & 1u) != 0u && pos < frames) {
        ProcessHardwareReverbBlockReference(in_l + pos, in_r + pos, out_l + pos, out_r + pos, 1u);
        ++pos;
    }
    while (pos + 2u <= frames) {
        const u32 rem_pairs = (frames - pos) >> 1u;
        const u32 done_pairs = ReverbProcessChunk(rem_pairs, in_l + pos, in_r + pos, out_l + pos, out_r + pos);
        if (done_pairs == 0u) {
            ProcessHardwareReverbBlockReference(in_l + pos, in_r + pos, out_l + pos, out_r + pos, 2u);
            pos += 2u;
        } else {
            pos += done_pairs * 2u;
        }
    }
    if (pos < frames) {
        ProcessHardwareReverbBlockReference(in_l + pos, in_r + pos, out_l + pos, out_r + pos, frames - pos);
    }
}

void SPUSynth::ProcessReverbStudioHd(const i16* in_l, const i16* in_r, i32* out_l, i32* out_r, u32 frames) noexcept {
    if (!m_studio_hd) {
        std::fill_n(out_l, frames, 0);
        std::fill_n(out_r, frames, 0);
        return;
    }
    const f32 wall = std::min(1.0f, static_cast<f32>(std::abs(SpuS16(m_hw.reverb_regs[kRevVWall]))) *
                                        StudioHdReverbState::kInvInt16);
    const f32 iir =
        std::min(1.0f, static_cast<f32>(std::abs(SpuS16(m_hw.reverb_regs[kRevVIir]))) * StudioHdReverbState::kInvInt16);
    const f32 feedback =
        std::clamp(StudioHdReverbState::kBaseFeedback * (0.5f + 0.5f * wall), kHdFeedbackMin, kHdFeedbackMax);
    const f32 damp = std::clamp(StudioHdReverbState::kBaseDamp + kHdDampScale * (1.0f - iir), kHdDampMin, kHdDampMax);

    for (u32 i = 0u; i < frames; ++i) {
        f32 ol = 0.0f;
        f32 or_val = 0.0f;
        m_studio_hd->StepStereo(static_cast<f32>(in_l[i]) * StudioHdReverbState::kInvInt16,
                                static_cast<f32>(in_r[i]) * StudioHdReverbState::kInvInt16, feedback, damp, ol, or_val);
        out_l[i] = Clamp16(static_cast<i32>(ol * StudioHdReverbState::kInt16Scale));
        out_r[i] = Clamp16(static_cast<i32>(or_val * StudioHdReverbState::kInt16Scale));
    }
    m_hw.ticks += frames;
}

} // namespace bof3::audio
