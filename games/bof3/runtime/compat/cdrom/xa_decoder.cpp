#include "compat/cdrom/xa_decoder.h"

#include "compat/cdrom/bcd.h"
#include "compat/compat_platform.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace psx {
namespace {
constexpr usize kCodingInfoOffset = 19U;
constexpr usize kGroups = 18U;
constexpr usize kGroupBytes = 128U;
constexpr usize kHeaderBytes = 16U;
constexpr usize kHeaderBlockOffset = 4U;
constexpr usize kBlocks4Bit = 8U;
constexpr usize kBlocks8Bit = 4U;
constexpr usize kSamplesPerBlock = 28U;

constexpr usize kSampleStride = 4U;

constexpr u8 kCodingStereo = 0x01U;
constexpr u8 kCodingHalfRate = 0x04U;
constexpr u8 kCodingBitsMask = 0x30U;
constexpr u8 kCodingEightBit = 0x10U;

constexpr usize kRingMask = XaDecoder::kRingCapacity - 1U;
constexpr int kVolumeShift = 7;
constexpr usize kVolumeRampSamples = 32U;
constexpr usize kUnderrunDecaySamples = 64U;

constexpr int kXaNibbleMask = 0x0F;
constexpr unsigned kNibbleShift = 4U;
constexpr int kFilterMask = 3;
constexpr int kMaxRange4Bit = 12;
constexpr int kMaxRange8Bit = 8;
constexpr int kClampedRange = 9;
constexpr unsigned kAdpcmScaleShift4Bit = 12U;
constexpr unsigned kAdpcmScaleShift8Bit = 8U;
constexpr int kPredictorRound = 32;
constexpr int kPredictorShift = 6;

constexpr std::array<int, 4> kFilterNewer = {0, 60, 115, 98};
constexpr std::array<int, 4> kFilterOlder = {0, 0, -52, -55};

// 29-tap symmetric Kaiser half-band FIR (18.9 kHz -> 37.8 kHz): even arm is identity,
// odd arm holds the 14 non-zero symmetric Q15 taps (exact sum = 32768).
constexpr usize kHalfBandCenter = 6U;
constexpr int kFirShift = 15;
constexpr int kFirRound = 1 << (kFirShift - 1);
constexpr std::array<i16, XaDecoder::kHalfBandTaps> kHalfBandOdd = {
    34, -169, 518, -1258, 2725, -5983, 20517, 20517, -5983, 2725, -1258, 518, -169, 34,
};

// Exact 6:7 rational polyphase FIR (37.8 kHz -> 44.1 kHz): 7 output phases x 12 Q15 taps.
// Monotonic +6/7 input samples per output sample across all 7 phases.
constexpr usize kPolyPhases = 7U;
constexpr std::array<u8, kPolyPhases> kPolyAdvance = {1, 0, 1, 1, 1, 1, 1};
constexpr std::array<std::array<i16, XaDecoder::kPolyTaps>, kPolyPhases> kPolyTapsTable = {{
    {119, -432, 1004, -1735, 2368, 30130, 2368, -1735, 1004, -432, 119, -10},
    {-17, 157, -597, 1542, -3241, 7019, 29234, -1304, -285, 428, -240, 72},
    {-20, 172, -686, 1913, -4510, 12279, 26635, -3792, 890, -80, -64, 31},
    {-15, 147, -647, 1986, -5219, 17664, 22629, -5059, 1660, -448, 69, 1},
    {1, 69, -448, 1660, -5059, 22628, 17665, -5219, 1986, -647, 147, -15},
    {31, -64, -80, 890, -3792, 26636, 12278, -4510, 1913, -686, 172, -20},
    {72, -240, 428, -285, -1304, 29236, 7017, -3241, 1542, -597, 157, -17},
}};

struct BlockParams {
    int range = 0;
    int f0 = 0;
    int f1 = 0;
};

BlockParams DecodeBlockParams(const u8* group, usize block, bool eight_bit) noexcept {
    const u8 header = group[kHeaderBlockOffset + block];
    const int raw_range = header & kXaNibbleMask;
    const int range = raw_range > (eight_bit ? kMaxRange8Bit : kMaxRange4Bit) ? kClampedRange : raw_range;
    const auto filter = static_cast<usize>((header >> kNibbleShift) & kFilterMask);
    return {.range = range, .f0 = kFilterNewer[filter], .f1 = kFilterOlder[filter]};
}

i16 NativeSample(const u8*& pcm, i16 original) {
    if (pcm == nullptr) {
        return original;
    }
    const auto sample = std::bit_cast<i16>(psx::compat::ReadLe16(pcm));
    pcm += sizeof(sample);
    return sample;
}

i16 PredictSample(int scaled, int f0, int f1, int& newer, int& older) noexcept {
    const int predicted = ((newer * f0) + (older * f1) + kPredictorRound) >> kPredictorShift;
    const int value = psx::compat::Clamp16(scaled + predicted);
    older = newer;
    newer = value;
    return static_cast<i16>(value);
}

i16 DecodeSampleWithParams(const u8* group, usize block, usize index, bool eight_bit, const BlockParams& params,
                           int& newer, int& older) noexcept {
    const u8 byte = group[kHeaderBytes + (index * kSampleStride) + (eight_bit ? block : (block >> 1U))];
    const int raw = eight_bit
                        ? static_cast<int>(static_cast<u16>(byte) << kAdpcmScaleShift8Bit)
                        : (((block & 1U) != 0U ? byte >> kNibbleShift : byte & kXaNibbleMask) << kAdpcmScaleShift4Bit);
    return PredictSample(static_cast<i16>(raw) >> params.range, params.f0, params.f1, newer, older);
}

template <usize N>
std::array<i16, 2> ApplyFirLinear(const std::array<std::array<i16, 2>, N * 2U>& window, usize pos,
                                  const std::array<i16, N>& taps) noexcept {
    const auto* const src = &window[pos];
    int acc0 = kFirRound;
    int acc1 = kFirRound;
    for (usize i = 0U; i < N; ++i) {
        const int t = taps[i];
        acc0 += src[i][0] * t;
        acc1 += src[i][1] * t;
    }
    return {psx::compat::Clamp16(acc0 >> kFirShift), psx::compat::Clamp16(acc1 >> kFirShift)};
}

std::array<i16, 2> ApplyFirSymmetric(const std::array<std::array<i16, 2>, XaDecoder::kHalfBandTaps * 2U>& window,
                                     usize pos, const std::array<i16, XaDecoder::kHalfBandTaps>& taps) noexcept {
    constexpr usize kXaFilterHalf = XaDecoder::kHalfBandTaps / 2U;
    const auto* const src = &window[pos];
    int acc0 = kFirRound;
    int acc1 = kFirRound;
    for (usize i = 0U; i < kXaFilterHalf; ++i) {
        const usize j = XaDecoder::kHalfBandTaps - 1U - i;
        const int t = taps[i];
        acc0 += (src[i][0] + src[j][0]) * t;
        acc1 += (src[i][1] + src[j][1]) * t;
    }
    return {psx::compat::Clamp16(acc0 >> kFirShift), psx::compat::Clamp16(acc1 >> kFirShift)};
}

constexpr usize kStereoHistoryWords = 4U;
constexpr usize kVolumeWordCount = 4U;

struct XaSnapshotPod {
    u32 ring_read = 0U;
    u32 ring_count = 0U;
    std::array<int, kStereoHistoryWords> history{};
    std::array<std::array<i16, 2>, XaDecoder::kHalfBandTaps * 2U> half_window{};
    u32 half_pos = 0U;
    std::array<std::array<i16, 2>, XaDecoder::kPolyTaps * 2U> poly_window{};
    u32 poly_pos = 0U;
    u32 poly_phase = 0U;
    u8 poly_primed = 0U;
    u8 muted = 0U;
    u8 had_audio = 0U;
    u8 pad = 0U;
    XaVolume target_vol{};
    std::array<float, kVolumeWordCount> cur_vol{};
    std::array<int, kVolumeWordCount> cur_vol_i{};
    std::array<float, kVolumeWordCount> vol_step{};
    u32 vol_ramp_rem = 0U;
    std::array<i16, 2> last_out{};
    std::array<i16, 2> decay_anchor{};
    u32 decay_rem = 0U;
};

} // namespace

void XaDecoder::FlushStream() {
    m_ring_read = 0U;
    m_ring_count = 0U;
    m_history = {};
    m_half_window = {};
    m_half_pos = 0U;
    m_poly_window = {};
    m_poly_pos = 0U;
    m_poly_phase = 0U;
    m_poly_primed = false;
    m_last_out = {};
    m_decay_anchor = {};
    m_decay_rem = 0U;
    m_had_audio = false;
}

void XaDecoder::Reset() {
    FlushStream();
    m_target_vol = {};
    m_cur_vol = {
        static_cast<float>(kXaUnityVolume),
        0.0F,
        static_cast<float>(kXaUnityVolume),
        0.0F,
    };
    m_cur_vol_i = {
        kXaUnityVolume,
        0,
        kXaUnityVolume,
        0,
    };
    m_vol_step = {};
    m_vol_ramp_rem = 0U;
    m_muted = false;
}

void XaDecoder::PushFrame37k(Frame frame) {
    if (m_ring_count == kRingCapacity) {
        m_ring[m_ring_read] = frame;
        m_ring_read = (m_ring_read + 1U) & kRingMask;
        return;
    }
    const usize write = (m_ring_read + m_ring_count) & kRingMask;
    m_ring[write] = frame;
    ++m_ring_count;
}

XaDecoder::Frame XaDecoder::PopFrame37k() {
    const Frame out = m_ring[m_ring_read];
    m_ring_read = (m_ring_read + 1U) & kRingMask;
    --m_ring_count;
    return out;
}

XaDecoder::Frame XaDecoder::FilterHalfBandOdd() const {
    return ApplyFirSymmetric(m_half_window, m_half_pos, kHalfBandOdd);
}

void XaDecoder::PushFrame(Frame frame, bool half_rate) {
    if (!half_rate) {
        PushFrame37k(frame);
        return;
    }
    m_half_window[m_half_pos] = frame;
    m_half_window[m_half_pos + kHalfBandTaps] = frame;
    if (++m_half_pos == kHalfBandTaps) {
        m_half_pos = 0U;
    }
    PushFrame37k(m_half_window[m_half_pos + kHalfBandCenter]);
    PushFrame37k(FilterHalfBandOdd());
}

void XaDecoder::DecodeStereo(const u8* user, bool eight_bit, bool half_rate, const u8* pcm) {
    const usize blocks = eight_bit ? kBlocks8Bit : kBlocks4Bit;
    const usize pairs = blocks / 2U;
    std::array<i16, (kBlocks4Bit / 2U) * kSamplesPerBlock> left{};
    std::array<i16, (kBlocks4Bit / 2U) * kSamplesPerBlock> right{};
    for (usize g = 0U; g < kGroups; ++g) {
        const u8* group = user + (g * kGroupBytes);
        for (usize block = 0U; block < blocks; ++block) {
            auto& target = (block & 1U) != 0U ? right : left;
            const usize base = (block >> 1U) * kSamplesPerBlock;
            History& hist = m_history[block & 1U];
            const BlockParams bp = DecodeBlockParams(group, block, eight_bit);
            int newer = hist.newer;
            int older = hist.older;
            for (usize n = 0U; n < kSamplesPerBlock; ++n) {
                target[base + n] = DecodeSampleWithParams(group, block, n, eight_bit, bp, newer, older);
            }
            hist.newer = newer;
            hist.older = older;
        }
        const usize count = pairs * kSamplesPerBlock;
        for (usize i = 0U; i < count; ++i) {
            PushFrame({NativeSample(pcm, left[i]), NativeSample(pcm, right[i])}, half_rate);
        }
    }
}

void XaDecoder::DecodeMono(const u8* user, bool eight_bit, bool half_rate, const u8* pcm) {
    const usize blocks = eight_bit ? kBlocks8Bit : kBlocks4Bit;
    for (usize g = 0U; g < kGroups; ++g) {
        const u8* group = user + (g * kGroupBytes);
        for (usize block = 0U; block < blocks; ++block) {
            const BlockParams bp = DecodeBlockParams(group, block, eight_bit);
            int newer = m_history[0].newer;
            int older = m_history[0].older;
            for (usize n = 0U; n < kSamplesPerBlock; ++n) {
                const i16 s = DecodeSampleWithParams(group, block, n, eight_bit, bp, newer, older);
                const auto sample = NativeSample(pcm, s);
                PushFrame({sample, sample}, half_rate);
            }
            m_history[0].newer = newer;
            m_history[0].older = older;
        }
    }
}

void XaDecoder::DecodeSector(const u8* raw_sector, std::span<const u8> pcm) {
    const u8 coding = raw_sector[kCodingInfoOffset];
    const bool eight_bit = (coding & kCodingBitsMask) == kCodingEightBit;
    const bool half_rate = (coding & kCodingHalfRate) != 0U;
    // Substituting at the native frame boundary preserves the ADPCM predictor
    // history for a later unmodified sector and leaves the resampler intact.
    const auto blocks = eight_bit ? kBlocks8Bit : kBlocks4Bit;
    const auto expected = kGroups * blocks * kSamplesPerBlock * sizeof(i16);
    const auto* samples = pcm.size() == expected ? pcm.data() : nullptr;
    if ((coding & kCodingStereo) != 0U) {
        DecodeStereo(raw_sector + psx::kXaUserOffset, eight_bit, half_rate, samples);
    } else {
        DecodeMono(raw_sector + psx::kXaUserOffset, eight_bit, half_rate, samples);
    }
}

void XaDecoder::SetVolume(const XaVolume& volume) {
    m_target_vol = volume;
    const std::array<float, 4> target = {
        static_cast<float>(volume.left_to_left),
        static_cast<float>(volume.left_to_right),
        static_cast<float>(volume.right_to_right),
        static_cast<float>(volume.right_to_left),
    };
    const float inv = 1.0F / static_cast<float>(kVolumeRampSamples);
    for (usize i = 0U; i < target.size(); ++i) {
        m_vol_step[i] = (target[i] - m_cur_vol[i]) * inv;
    }
    m_vol_ramp_rem = kVolumeRampSamples;
}

void XaDecoder::SetMute(bool mute) {
    m_muted = mute;
}

bool XaDecoder::AdvancePolyWindow() {
    if (!m_poly_primed) {
        if (m_ring_count < kPolyTaps) {
            return false;
        }
        for (usize i = 0U; i < kPolyTaps; ++i) {
            const Frame f = PopFrame37k();
            m_poly_window[i] = f;
            m_poly_window[i + kPolyTaps] = f;
        }
        m_poly_pos = 0U;
        m_poly_primed = true;
        m_poly_phase = 0U;
        return true;
    }
    if (kPolyAdvance[m_poly_phase] == 0U) {
        return true;
    }
    if (m_ring_count == 0U) {
        return false;
    }
    const Frame f = PopFrame37k();
    m_poly_window[m_poly_pos] = f;
    m_poly_window[m_poly_pos + kPolyTaps] = f;
    if (++m_poly_pos == kPolyTaps) {
        m_poly_pos = 0U;
    }
    return true;
}

XaDecoder::Frame XaDecoder::ApplyPolyphase() const {
    return ApplyFirLinear(m_poly_window, m_poly_pos, kPolyTapsTable[m_poly_phase]);
}

void XaDecoder::StepVolumeRamp() {
    if (m_vol_ramp_rem == 0U) {
        return;
    }
    --m_vol_ramp_rem;
    if (m_vol_ramp_rem == 0U) {
        m_cur_vol_i = {
            m_target_vol.left_to_left,
            m_target_vol.left_to_right,
            m_target_vol.right_to_right,
            m_target_vol.right_to_left,
        };
        m_cur_vol = {
            static_cast<float>(m_target_vol.left_to_left),
            static_cast<float>(m_target_vol.left_to_right),
            static_cast<float>(m_target_vol.right_to_right),
            static_cast<float>(m_target_vol.right_to_left),
        };
        return;
    }
    for (usize i = 0U; i < m_cur_vol.size(); ++i) {
        m_cur_vol[i] += m_vol_step[i];
        m_cur_vol_i[i] = psx::compat::RoundAwayFromZero(m_cur_vol[i]);
    }
}

XaDecoder::Frame XaDecoder::MixSample(Frame sample) {
    StepVolumeRamp();
    if (m_muted) {
        return {0, 0};
    }
    const int ll = m_cur_vol_i[0];
    const int lr = m_cur_vol_i[1];
    const int rr = m_cur_vol_i[2];
    const int rl = m_cur_vol_i[3];
    return {
        psx::compat::Clamp16(((sample[0] * ll) + (sample[1] * rl)) >> kVolumeShift),
        psx::compat::Clamp16(((sample[0] * lr) + (sample[1] * rr)) >> kVolumeShift),
    };
}

usize XaDecoder::PullSamples(i16* out, usize num_frames) {
    usize written = 0U;
    while (written < num_frames && AdvancePolyWindow()) {
        const Frame sample = ApplyPolyphase();
        if (++m_poly_phase == kPolyPhases) {
            m_poly_phase = 0U;
        }
        const Frame mixed = MixSample(sample);
        out[written * 2U] = mixed[0];
        out[(written * 2U) + 1U] = mixed[1];
        m_last_out = mixed;
        m_had_audio = true;
        m_decay_rem = 0U;
        ++written;
    }
    if (written < num_frames && m_had_audio && (m_last_out[0] != 0 || m_last_out[1] != 0)) {
        m_decay_anchor = m_last_out;
        m_decay_rem = kUnderrunDecaySamples;
        m_had_audio = false;
    }
    while (written < num_frames && m_decay_rem > 0U) {
        const int num = static_cast<int>(m_decay_rem - 1U);
        constexpr int kDen = static_cast<int>(kUnderrunDecaySamples);
        const Frame decayed = {
            static_cast<i16>((static_cast<int>(m_decay_anchor[0]) * num) / kDen),
            static_cast<i16>((static_cast<int>(m_decay_anchor[1]) * num) / kDen),
        };
        out[written * 2U] = decayed[0];
        out[(written * 2U) + 1U] = decayed[1];
        m_last_out = decayed;
        --m_decay_rem;
        ++written;
    }
    return written;
}

usize XaDecoder::SnapshotSize() noexcept {
    // The sample ring precedes the small decoder state in the original XA chunk.
    static_assert(sizeof(m_ring) % alignof(XaSnapshotPod) == 0U);
    return sizeof(m_ring) + sizeof(XaSnapshotPod);
}

bool XaDecoder::CaptureSnapshot(std::vector<u8>& out) const {
    XaSnapshotPod pod{};
    pod.ring_read = static_cast<u32>(m_ring_read);
    pod.ring_count = static_cast<u32>(m_ring_count);
    pod.history = {m_history[0].newer, m_history[0].older, m_history[1].newer, m_history[1].older};
    pod.half_window = m_half_window;
    pod.half_pos = static_cast<u32>(m_half_pos);
    pod.poly_window = m_poly_window;
    pod.poly_pos = static_cast<u32>(m_poly_pos);
    pod.poly_phase = static_cast<u32>(m_poly_phase);
    pod.poly_primed = static_cast<u8>(m_poly_primed ? 1U : 0U);
    pod.muted = static_cast<u8>(m_muted ? 1U : 0U);
    pod.had_audio = static_cast<u8>(m_had_audio ? 1U : 0U);
    pod.target_vol = m_target_vol;
    pod.cur_vol = m_cur_vol;
    pod.cur_vol_i = m_cur_vol_i;
    pod.vol_step = m_vol_step;
    pod.vol_ramp_rem = static_cast<u32>(m_vol_ramp_rem);
    pod.last_out = m_last_out;
    pod.decay_anchor = m_decay_anchor;
    pod.decay_rem = static_cast<u32>(m_decay_rem);
    out.resize(SnapshotSize());
    std::memcpy(out.data(), m_ring.data(), sizeof(m_ring));
    std::memcpy(out.data() + sizeof(m_ring), &pod, sizeof(pod));
    return true;
}

bool XaDecoder::ValidateSnapshot(std::span<const u8> data) noexcept {
    if (data.size() != SnapshotSize()) {
        return false;
    }
    // Read just the native playback indices. The sample ring is large and may be unaligned.
    const auto index = [data](usize offset) {
        u32 value{};
        std::memcpy(&value, data.data() + sizeof(m_ring) + offset, sizeof(value));
        return value;
    };
    return index(offsetof(XaSnapshotPod, ring_read)) < kRingCapacity &&
           index(offsetof(XaSnapshotPod, ring_count)) <= kRingCapacity &&
           index(offsetof(XaSnapshotPod, half_pos)) < kHalfBandTaps &&
           index(offsetof(XaSnapshotPod, poly_pos)) < kPolyTaps &&
           index(offsetof(XaSnapshotPod, poly_phase)) < kPolyPhases;
}

bool XaDecoder::RestoreSnapshot(std::span<const u8> data) {
    if (!ValidateSnapshot(data)) {
        return false;
    }
    XaSnapshotPod pod{};
    std::memcpy(m_ring.data(), data.data(), sizeof(m_ring));
    std::memcpy(&pod, data.data() + sizeof(m_ring), sizeof(pod));
    m_ring_read = pod.ring_read;
    m_ring_count = pod.ring_count;
    m_history[0] = {.newer = pod.history[0], .older = pod.history[1]};
    m_history[1] = {.newer = pod.history[2], .older = pod.history[kStereoHistoryWords - 1U]};
    m_half_window = pod.half_window;
    m_half_pos = pod.half_pos;
    m_poly_window = pod.poly_window;
    m_poly_pos = pod.poly_pos;
    m_poly_phase = pod.poly_phase;
    m_poly_primed = pod.poly_primed != 0U;
    m_muted = pod.muted != 0U;
    m_had_audio = pod.had_audio != 0U;
    m_target_vol = pod.target_vol;
    m_cur_vol = pod.cur_vol;
    m_cur_vol_i = pod.cur_vol_i;
    m_vol_step = pod.vol_step;
    m_vol_ramp_rem = pod.vol_ramp_rem;
    m_last_out = pod.last_out;
    m_decay_anchor = pod.decay_anchor;
    m_decay_rem = pod.decay_rem;
    return true;
}

} // namespace psx
