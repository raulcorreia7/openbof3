// [bof3:spu-sequencer] PS1 SEP live MIDI sequencer and XA ADPCM ring consumer.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <new>
#include <numbers>

namespace bof3::audio {
namespace {

constexpr u32 kPitchMax = 0x3FFFu;
constexpr i32 kEnvMax = 0x7FFF;

constexpr u8 kMidiNoteOff = 0x80u;
constexpr u8 kMidiNoteOn = 0x90u;
constexpr u8 kMidiControlChange = 0xB0u;
constexpr u8 kMidiProgramChange = 0xC0u;
constexpr u8 kMidiPitchBend = 0xE0u;
constexpr u8 kMidiMeta = 0xFFu;
constexpr u8 kMetaEndOfTrack = 0x2Fu;
constexpr u8 kMetaSetTempo = 0x51u;
constexpr u8 kCcVolume = 7u;
constexpr u8 kCcPan = 10u;
constexpr u8 kCcReverb = 91u;
constexpr u8 kDefaultChanVol = 100u;
constexpr u8 kDefaultChanPan = 64u;
constexpr f64 kUsPerSec = 1'000'000.0;
constexpr usize kSemitonesPerOctave = 12u;
constexpr f64 kBasePitchUnit = 4096.0;
constexpr u8 kMidiNoteMask = 0x7Fu;
constexpr i32 kMaxMidiVal = 127;
constexpr u32 kVlqShiftBits = 7u;
constexpr u8 kVlqDataMask = 0x7Fu;
constexpr u8 kMidiStatusBit = 0x80u;
constexpr u8 kMidiCmdMask = 0xF0u;
constexpr u8 kMidiChanMask = 0x0Fu;
constexpr u32 kMetaTempoBytes = 3u;
constexpr u32 kByteShift8 = 8u;
constexpr u32 kByteShift16 = 16u;
constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr i32 kXaFirShift = 15;
constexpr u8 kXaFirNoPushPhase = 6u;

// 7-phase, 29-tap Q15 fixed-point zig-zag FIR resampler table (37.8 kHz -> 44.1 kHz, exact 6:7 ratio).
// Every phase sums to exactly 32768 (unity DC gain); output is shifted >> 15 and clamped to i16.
constexpr std::array<std::array<i16, kXaFirTapCount>, kXaFirPhaseCount> kXaZigZagFir = {{
    {0,    -3,    5,    5,     -41,  125,  -275, 501, -791, 1103, -1354, 1404, -991, -798, 28686,
     7894, -4511, 3037, -2013, 1238, -674, 299,  -82, -20,  49,   -42,   25,   -9,   1},
    {0,     -1,    -3,   22,    -69, 158,  -295, 473, -658, 782, -736, 345, 736, -3724, 26346,
     13028, -5697, 3277, -1888, 986, -412, 83,   70,  -113, 99,  -64,  32,  -11, 2},
    {0,     1,     -9,   33,    -81, 161, -267, 376, -439, 375, -72, -643, 2111, -5488, 22704,
     18121, -6101, 2978, -1419, 531, -45, -176, 232, -201, 139, -79, 36,   -12,  2},
    {0,     2,     -12,  36,   -79, 139, -201, 232, -176, -45, 531, -1419, 2978, -6101, 18120,
     22705, -5488, 2111, -643, -72, 375, -439, 376, -267, 161, -81, 33,    -9,   1},
    {0,     2,     -11, 32,  -64,  99,  -113, 70,  83,   -412, 986, -1888, 3277, -5697, 13027,
     26346, -3724, 736, 345, -736, 782, -658, 474, -295, 158,  -69, 22,    -3,   -1},
    {0,     1,    -9,   25,   -42,   49,   -20,  -82, 299,  -674, 1238, -2013, 3037, -4511, 7895,
     28685, -798, -991, 1404, -1354, 1103, -791, 501, -275, 125,  -41,  5,     5,    -3},
    {1,    -6,    15,   -18,   0,    63,   -202, 443,  -802, 1271, -1812, 2361, -2837, 3162, 29490,
     3162, -2837, 2361, -1812, 1271, -802, 443,  -202, 63,   0,    -18,   15,   -6,    1},
}};

constexpr std::array<f64, kSemitonesPerOctave> kSemitoneOctaveRatios = {
    1.0,
    1.0594630943592953,
    1.1224620483093730,
    1.1892071150027211,
    1.2599210498948732,
    1.3348398541700344,
    std::numbers::sqrt2,
    1.4983070768766815,
    1.5874010519681994,
    1.6817928305074290,
    1.7817974362806785,
    1.8877486253633868,
};

consteval std::array<f64, kMidiNoteCount> BuildMidiSemitoneRatioLut() {
    std::array<f64, kMidiNoteCount> lut{};
    for (usize n = 0u; n < kMidiNoteCount; ++n) {
        const usize octaves = n / kSemitonesPerOctave;
        const usize rem = n % kSemitonesPerOctave;
        lut[n] = static_cast<f64>(u64{1u} << octaves) * kSemitoneOctaveRatios[rem];
    }
    return lut;
}

constexpr auto kMidiSemitoneRatioLut = BuildMidiSemitoneRatioLut();

[[nodiscard]] u32 ReadVlq(const std::vector<u8>& data, usize& cursor) noexcept {
    u32 val = 0u;
    constexpr u32 kMaxVlqBytes = 4u;
    for (u32 i = 0u; i < kMaxVlqBytes && cursor < data.size(); ++i) {
        const u8 b = data[cursor++];
        val = (val << kVlqShiftBits) | static_cast<u32>(b & kVlqDataMask);
        if ((b & kMidiStatusBit) == 0u) break;
    }
    return val;
}

} // namespace

u16 ComputeMidiSpuPitch(u8 note, u8 base_note) noexcept {
    const i32 diff = static_cast<i32>(note & kMidiNoteMask) - static_cast<i32>(base_note & kMidiNoteMask);
    const f64 ratio = (diff >= 0) ? kMidiSemitoneRatioLut[static_cast<usize>(diff)]
                                  : (1.0 / kMidiSemitoneRatioLut[static_cast<usize>(-diff)]);
    return ::core::ClampTo<u16>(kBasePitchUnit * ratio, 1.0, static_cast<f64>(kPitchMax));
}

void SPUSynth::LoadSepTrack(ByteSpan score_bytes, u16 ticks_per_quarter, u32 us_per_quarter,
                            const SepProgramBank& bank) {
    auto* payload = new (std::nothrow) SepTrackPayload{};
    if (payload == nullptr) {
        m_dropped_commands.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    payload->score.resize(score_bytes.size());
    if (!score_bytes.empty()) std::memcpy(payload->score.data(), score_bytes.data(), score_bytes.size());
    payload->bank = bank;
    payload->tpq = std::max<u16>(ticks_per_quarter, 1u);
    payload->us_per_quarter = std::max<u32>(us_per_quarter, 1u);
    m_producer_has_seq_score = !score_bytes.empty();
    m_seq_playing_atomic.store(false, std::memory_order_release);

    SpuCommand cmd{};
    cmd.kind = CmdKind::LoadSepTrack;
    cmd.payload = payload;
    cmd.deleter = &SPUSynth::DeleteSepTrack;
    (void)PushAllocatingCommand(cmd);
}

void SPUSynth::StartSequencer(bool loop) noexcept {
    if (!m_producer_has_seq_score) return;
    m_seq_playing_atomic.store(true, std::memory_order_release);
    SpuCommand cmd{};
    cmd.kind = CmdKind::StartSequencer;
    cmd.flag = loop;
    (void)PushCommand(cmd);
}

void SPUSynth::StopSequencer() noexcept {
    m_seq_playing_atomic.store(false, std::memory_order_release);
    SpuCommand cmd{};
    cmd.kind = CmdKind::StopSequencer;
    if (!PushCommand(cmd)) {
        m_guaranteed_stop_seq.store(true, std::memory_order_release);
    }
}

void SPUSynth::ExecuteSeqMetaEvent() noexcept {
    if (m_seq.cursor >= m_seq.score.size()) {
        m_seq.playing = false;
        m_seq_playing_atomic.store(false, std::memory_order_release);
        return;
    }
    const u8 meta_type = m_seq.score[m_seq.cursor++];
    const u32 len = ReadVlq(m_seq.score, m_seq.cursor);
    if (meta_type == kMetaEndOfTrack) {
        if (m_seq.loop) {
            m_seq.cursor = 0u;
            m_seq.running_status = 0u;
            m_seq.pending_delta_ticks = ReadVlq(m_seq.score, m_seq.cursor);
        } else {
            m_seq.playing = false;
            m_seq_playing_atomic.store(false, std::memory_order_release);
        }
        return;
    }
    if (meta_type == kMetaSetTempo && len == kMetaTempoBytes && m_seq.cursor + kMetaTempoBytes <= m_seq.score.size()) {
        m_seq.us_per_quarter = (static_cast<u32>(m_seq.score[m_seq.cursor]) << kByteShift16) |
                               (static_cast<u32>(m_seq.score[m_seq.cursor + 1u]) << kByteShift8) |
                               static_cast<u32>(m_seq.score[m_seq.cursor + 2u]);
    }
    m_seq.cursor = std::min(m_seq.score.size(), m_seq.cursor + len);
}

void SPUSynth::TriggerSeqNoteOn(u8 ch, u8 note, u8 velocity) noexcept {
    const auto& prog = m_seq.bank.programs[m_seq.chan_program[ch] % kSepMaxPrograms];
    if (!prog.valid) return;
    const u32 voice_pool = static_cast<u32>(std::max<usize>(m_voices.size(), 1u));
    const u32 v_idx = static_cast<u32>(ch) % voice_pool;
    const i32 vol_scale =
        (static_cast<i32>(velocity) * static_cast<i32>(m_seq.chan_vol[ch]) * prog.volume) / (kMaxMidiVal * kMaxMidiVal);
    const f32 pan_norm = static_cast<f32>(m_seq.chan_pan[ch]) / static_cast<f32>(kMaxMidiVal);
    const auto vl = ::core::ClampTo<i16>(static_cast<i32>(static_cast<f32>(vol_scale) * (1.0f - pan_norm) *
                                                          static_cast<f32>(kEnvMax) / static_cast<f32>(kMaxMidiVal)),
                                         0, kEnvMax);
    const auto vr = ::core::ClampTo<i16>(static_cast<i32>(static_cast<f32>(vol_scale) * pan_norm *
                                                          static_cast<f32>(kEnvMax) / static_cast<f32>(kMaxMidiVal)),
                                         0, kEnvMax);
    VoiceParams vp{};
    vp.start_addr = prog.sample_addr;
    vp.loop_addr = prog.loop_addr;
    vp.pitch = ComputeMidiSpuPitch(note, prog.base_note);
    vp.vol_left = vl;
    vp.vol_right = vr;
    vp.adsr1 = prog.adsr1;
    vp.adsr2 = prog.adsr2;
    KeyOnUnlocked(v_idx, vp);
    m_seq.voice_for_note[ch] = static_cast<i8>(v_idx);
    SetVoiceReverbUnlocked(v_idx, m_seq.chan_reverb[ch] || prog.reverb);
}

void SPUSynth::ExecuteSeqChannelMsg(u8 cmd, u8 ch, u8 d1, u8 d2) noexcept {
    if (cmd == kMidiControlChange) {
        if (d1 == kCcVolume) m_seq.chan_vol[ch] = d2;
        if (d1 == kCcPan) m_seq.chan_pan[ch] = d2;
        if (d1 == kCcReverb) m_seq.chan_reverb[ch] = d2 > 0u;
    } else if (cmd == kMidiNoteOff || (cmd == kMidiNoteOn && d2 == 0u)) {
        if (m_seq.voice_for_note[ch] >= 0) KeyOffUnlocked(static_cast<u32>(m_seq.voice_for_note[ch]));
    } else if (cmd == kMidiNoteOn) {
        TriggerSeqNoteOn(ch, d1, d2);
    }
    (void)kMidiPitchBend;
}

void SPUSynth::ExecuteSeqEvent() noexcept {
    if (m_seq.cursor >= m_seq.score.size()) {
        m_seq.playing = false;
        m_seq_playing_atomic.store(false, std::memory_order_release);
        return;
    }
    u8 status = m_seq.score[m_seq.cursor];
    if ((status & kMidiStatusBit) != 0u) {
        ++m_seq.cursor;
        if (status < kMidiMeta) m_seq.running_status = status;
    } else {
        status = m_seq.running_status;
    }
    if (status == kMidiMeta) {
        ExecuteSeqMetaEvent();
        return;
    }
    const u8 cmd = status & kMidiCmdMask;
    const u8 ch = status & kMidiChanMask;
    if (cmd == kMidiProgramChange && m_seq.cursor < m_seq.score.size()) {
        m_seq.chan_program[ch] = m_seq.score[m_seq.cursor++] & kVlqDataMask;
        return;
    }
    if (m_seq.cursor + 2u > m_seq.score.size()) {
        m_seq.playing = false;
        m_seq_playing_atomic.store(false, std::memory_order_release);
        return;
    }
    const u8 d1 = m_seq.score[m_seq.cursor++];
    const u8 d2 = m_seq.score[m_seq.cursor++];
    ExecuteSeqChannelMsg(cmd, ch, d1, d2);
}

void SPUSynth::StepSequencerFrames(u32 frames) noexcept {
    if (!m_seq.playing || m_seq.score.empty()) return;
    const f64 ticks_per_sec =
        static_cast<f64>(m_seq.tpq) * (kUsPerSec / static_cast<f64>(std::max<u32>(m_seq.us_per_quarter, 1u)));
    m_seq.tick_accum += (static_cast<f64>(frames) / static_cast<f64>(kSpuSampleRateHz)) * ticks_per_sec;

    constexpr u32 kMaxEventsPerBlock = 128u;
    u32 guard = 0u;
    while (m_seq.playing && m_seq.tick_accum >= static_cast<f64>(m_seq.pending_delta_ticks) &&
           guard++ < kMaxEventsPerBlock) {
        m_seq.tick_accum -= static_cast<f64>(m_seq.pending_delta_ticks);
        ExecuteSeqEvent();
        if (!m_seq.playing) break;
        if (m_seq.cursor < m_seq.score.size()) {
            m_seq.pending_delta_ticks = ReadVlq(m_seq.score, m_seq.cursor);
        } else {
            m_seq.playing = false;
            m_seq_playing_atomic.store(false, std::memory_order_release);
        }
    }
}

bool SPUSynth::PushXaSector(ByteSpan sector_2336) noexcept {
    if (sector_2336.size() != kXaSectorBytes) return false;
    XaSectorPacket pkt{};
    std::memcpy(pkt.bytes.data(), sector_2336.data(), kXaSectorBytes);
    return m_xa.sector_ring.Push(pkt);
}

void SPUSynth::ClearXaStreamUnlocked() noexcept {
    XaSectorPacket dummy{};
    while (m_xa.sector_ring.Pop(dummy)) {
    }
    m_xa.pcm_read = 0u;
    m_xa.pcm_count = 0u;
    m_xa.predictor = {};
    m_xa.fir_ring_l.fill(0);
    m_xa.fir_ring_r.fill(0);
    m_xa.fir_pos = 0u;
    m_xa.sixstep = 0u;
    m_xa.gain_ramp = 0u;
    m_xa.underrun_decay = 0u;
    m_xa.half_rate = false;
    m_xa.half_rate_hold = false;
    m_xa.hold_l = 0;
    m_xa.hold_r = 0;
    m_xa.last_out_l = 0;
    m_xa.last_out_r = 0;
    m_xa.resample_pos = 0.0;
    m_xa.seeded = false;
}

void SPUSynth::ClearXaStream() noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::ClearXaStream;
    if (!PushCommand(cmd)) {
        m_guaranteed_clear_xa.store(true, std::memory_order_release);
    }
}

void SPUSynth::SetXaVolume(i16 left, i16 right) noexcept {
    SpuCommand cmd{};
    cmd.kind = CmdKind::SetXaVolume;
    cmd.arg_a = static_cast<u32>(static_cast<u16>(left));
    cmd.arg_b = static_cast<u32>(static_cast<u16>(right));
    (void)PushCommand(cmd);
}

usize SPUSynth::QueuedXaSectors() const noexcept {
    return m_xa.sector_ring.size();
}

void SPUSynth::DecodeXaSectorRt(const XaSectorPacket& pkt) noexcept {
    const ByteSpan raw = std::as_bytes(std::span<const u8, kXaSectorBytes>{pkt.bytes});
    const auto header = assets::codecs::xa::ParseHeader(raw);
    if (!header || !header->IsAudio()) return;

    const bool next_half_rate = (header->SampleRateHz() == assets::codecs::xa::kHalfSampleRateHz);
    if (m_xa.half_rate != next_half_rate) {
        m_xa.half_rate = next_half_rate;
        m_xa.half_rate_hold = false;
    }

    std::array<i16, assets::codecs::xa::kMaxSectorSamples> decoded{};
    const auto count = assets::codecs::xa::DecodeSector(raw, m_xa.predictor, decoded);
    if (!count) return;

    if (header->IsStereo()) {
        const usize frames = *count / 2u;
        for (usize f = 0u; f < frames && m_xa.pcm_count < kXaPcmRingFrames; ++f) {
            const usize w = (m_xa.pcm_read + m_xa.pcm_count) & (kXaPcmRingFrames - 1u);
            m_xa.pcm_ring[w * 2u] = decoded[f * 2u];
            m_xa.pcm_ring[w * 2u + 1u] = decoded[f * 2u + 1u];
            ++m_xa.pcm_count;
        }
        return;
    }
    for (usize s = 0u; s < *count && m_xa.pcm_count < kXaPcmRingFrames; ++s) {
        const usize w = (m_xa.pcm_read + m_xa.pcm_count) & (kXaPcmRingFrames - 1u);
        m_xa.pcm_ring[w * 2u] = decoded[s];
        m_xa.pcm_ring[w * 2u + 1u] = decoded[s];
        ++m_xa.pcm_count;
    }
}

void SPUSynth::PumpXaSectorsRt() noexcept {
    constexpr usize kMinFreeForSector = assets::codecs::xa::kMaxSectorSamples;
    XaSectorPacket pkt{};
    while (kXaPcmRingFrames - m_xa.pcm_count >= kMinFreeForSector && m_xa.sector_ring.Pop(pkt)) {
        DecodeXaSectorRt(pkt);
    }
}

void SPUSynth::PullXaSampleRt(i32& out_l, i32& out_r) noexcept {
    const auto pop_37k = [&](i16& l, i16& r) noexcept -> bool {
        if (m_xa.half_rate && m_xa.half_rate_hold) {
            l = m_xa.hold_l;
            r = m_xa.hold_r;
            m_xa.half_rate_hold = false;
            return true;
        }
        if (m_xa.pcm_count == 0u) return false;
        l = m_xa.pcm_ring[m_xa.pcm_read * 2u];
        r = m_xa.pcm_ring[m_xa.pcm_read * 2u + 1u];
        m_xa.pcm_read = (m_xa.pcm_read + 1u) & (kXaPcmRingFrames - 1u);
        --m_xa.pcm_count;
        if (m_xa.half_rate) {
            m_xa.hold_l = l;
            m_xa.hold_r = r;
            m_xa.half_rate_hold = true;
        }
        return true;
    };

    const auto step_underrun_decay = [&]() noexcept {
        if (!m_xa.seeded) {
            out_l = 0;
            out_r = 0;
            return;
        }
        if (m_xa.underrun_decay == 0u) {
            if (m_xa.last_out_l == 0 && m_xa.last_out_r == 0) {
                m_xa.seeded = false;
                m_xa.gain_ramp = 0u;
                out_l = 0;
                out_r = 0;
                return;
            }
            m_xa.underrun_decay = static_cast<u8>(kXaUnderrunDecaySamples);
            m_xa.gain_ramp = 0u;
        }
        --m_xa.underrun_decay;
        out_l = (static_cast<i32>(m_xa.last_out_l) * static_cast<i32>(m_xa.underrun_decay)) /
                static_cast<i32>(kXaUnderrunDecaySamples);
        out_r = (static_cast<i32>(m_xa.last_out_r) * static_cast<i32>(m_xa.underrun_decay)) /
                static_cast<i32>(kXaUnderrunDecaySamples);
        if (m_xa.underrun_decay == 0u) {
            m_xa.seeded = false;
            m_xa.last_out_l = 0;
            m_xa.last_out_r = 0;
        }
    };

    if (m_xa.sixstep < kXaFirNoPushPhase) {
        i16 in_l = 0;
        i16 in_r = 0;
        if (!pop_37k(in_l, in_r)) {
            step_underrun_decay();
            return;
        }
        if (!m_xa.seeded || m_xa.underrun_decay > 0u) {
            m_xa.seeded = true;
            m_xa.underrun_decay = 0u;
            m_xa.gain_ramp = 0u;
        }
        m_xa.fir_ring_l[m_xa.fir_pos] = in_l;
        m_xa.fir_ring_r[m_xa.fir_pos] = in_r;
        m_xa.fir_pos = static_cast<u8>((m_xa.fir_pos + 1u) & (kXaFirRingSize - 1u));
    } else {
        if (m_xa.underrun_decay > 0u) {
            if (m_xa.pcm_count == 0u && !m_xa.half_rate_hold) {
                step_underrun_decay();
                return;
            }
            m_xa.underrun_decay = 0u;
            m_xa.gain_ramp = 0u;
        } else if (!m_xa.seeded) {
            if (m_xa.pcm_count == 0u && !m_xa.half_rate_hold) {
                out_l = 0;
                out_r = 0;
                return;
            }
            m_xa.seeded = true;
            m_xa.gain_ramp = 0u;
        }
    }

    const auto& coeffs = kXaZigZagFir[m_xa.sixstep];
    i32 acc_l = 0;
    i32 acc_r = 0;
    for (usize t = 0u; t < kXaFirTapCount; ++t) {
        const usize idx = (static_cast<usize>(m_xa.fir_pos) - 1u - t) & (kXaFirRingSize - 1u);
        const i32 c = static_cast<i32>(coeffs[t]);
        acc_l += static_cast<i32>(m_xa.fir_ring_l[idx]) * c;
        acc_r += static_cast<i32>(m_xa.fir_ring_r[idx]) * c;
    }
    i32 sample_l = static_cast<i32>(::core::ClampTo<i16>(acc_l >> kXaFirShift, kI16Min, kI16Max));
    i32 sample_r = static_cast<i32>(::core::ClampTo<i16>(acc_r >> kXaFirShift, kI16Min, kI16Max));
    m_xa.sixstep = static_cast<u8>((m_xa.sixstep + 1u) % kXaFirPhaseCount);

    if (m_xa.gain_ramp < kXaGainRampSamples) {
        ++m_xa.gain_ramp;
        sample_l = (sample_l * static_cast<i32>(m_xa.gain_ramp)) / static_cast<i32>(kXaGainRampSamples);
        sample_r = (sample_r * static_cast<i32>(m_xa.gain_ramp)) / static_cast<i32>(kXaGainRampSamples);
    }

    m_xa.last_out_l = static_cast<i16>(sample_l);
    m_xa.last_out_r = static_cast<i16>(sample_r);
    out_l = sample_l;
    out_r = sample_r;
}

} // namespace bof3::audio
