// [bof3:spu-sequencer] Source: PS1 SEP live MIDI sequencer and XA ADPCM ring consumer.
#include <bof3/render/audio/spu_synth.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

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
constexpr f64 kSemitonesPerOctave = 12.0;
constexpr f64 kBasePitchUnit = 4096.0;
constexpr i32 kMaxMidiVal = 127;
constexpr u32 kVlqShiftBits = 7u;
constexpr u8 kVlqDataMask = 0x7Fu;
constexpr u8 kMidiStatusBit = 0x80u;
constexpr u8 kMidiCmdMask = 0xF0u;
constexpr u8 kMidiChanMask = 0x0Fu;
constexpr u32 kMetaTempoBytes = 3u;
constexpr u32 kByteShift8 = 8u;
constexpr u32 kByteShift16 = 16u;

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

void SPUSynth::LoadSepTrack(ByteSpan score_bytes, u16 ticks_per_quarter, u32 us_per_quarter,
                            const SepProgramBank& bank) {
    RtSpinLock lock{m_rt_lock};
    m_seq.score.resize(score_bytes.size());
    if (!score_bytes.empty()) std::memcpy(m_seq.score.data(), score_bytes.data(), score_bytes.size());
    m_seq.bank = bank;
    m_seq.tpq = std::max<u16>(ticks_per_quarter, 1u);
    m_seq.us_per_quarter = std::max<u32>(us_per_quarter, 1u);
    m_seq.cursor = 0u;
    m_seq.pending_delta_ticks = 0u;
    m_seq.tick_accum = 0.0;
    m_seq.running_status = 0u;
    m_seq.chan_program.fill(0u);
    m_seq.chan_vol.fill(kDefaultChanVol);
    m_seq.chan_pan.fill(kDefaultChanPan);
    m_seq.chan_reverb.fill(false);
    m_seq.voice_for_note.fill(-1);
    m_seq.playing = false;
}

void SPUSynth::StartSequencer(bool loop) noexcept {
    RtSpinLock lock{m_rt_lock};
    if (m_seq.score.empty()) return;
    m_seq.cursor = 0u;
    m_seq.tick_accum = 0.0;
    m_seq.running_status = 0u;
    m_seq.loop = loop;
    m_seq.playing = true;
    m_seq.pending_delta_ticks = ReadVlq(m_seq.score, m_seq.cursor);
}

void SPUSynth::StopSequencer() noexcept {
    RtSpinLock lock{m_rt_lock};
    m_seq.playing = false;
}

void SPUSynth::ExecuteSeqMetaEvent() noexcept {
    if (m_seq.cursor >= m_seq.score.size()) {
        m_seq.playing = false;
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
    const f64 semitones = static_cast<f64>(static_cast<i32>(note) - static_cast<i32>(prog.base_note));
    const f64 pitch_f = kBasePitchUnit * std::pow(2.0, semitones / kSemitonesPerOctave);
    const i32 vol_scale =
        (static_cast<i32>(velocity) * static_cast<i32>(m_seq.chan_vol[ch]) * prog.volume) / (kMaxMidiVal * kMaxMidiVal);
    const f32 pan_norm = static_cast<f32>(m_seq.chan_pan[ch]) / static_cast<f32>(kMaxMidiVal);
    const auto vl =
        static_cast<i16>(std::clamp(static_cast<i32>(static_cast<f32>(vol_scale) * (1.0f - pan_norm) *
                                                     static_cast<f32>(kEnvMax) / static_cast<f32>(kMaxMidiVal)),
                                    0, kEnvMax));
    const auto vr =
        static_cast<i16>(std::clamp(static_cast<i32>(static_cast<f32>(vol_scale) * pan_norm *
                                                     static_cast<f32>(kEnvMax) / static_cast<f32>(kMaxMidiVal)),
                                    0, kEnvMax));
    VoiceParams vp{};
    vp.start_addr = prog.sample_addr;
    vp.loop_addr = prog.loop_addr;
    vp.pitch = static_cast<u16>(std::clamp(pitch_f, 1.0, static_cast<f64>(kPitchMax)));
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
        }
    }
}

bool SPUSynth::PushXaSector(ByteSpan sector_2336) noexcept {
    if (sector_2336.size() != kXaSectorBytes) return false;
    XaSectorPacket pkt{};
    std::memcpy(pkt.bytes.data(), sector_2336.data(), kXaSectorBytes);
    return m_xa.sector_ring.Push(pkt);
}

void SPUSynth::ClearXaStream() noexcept {
    XaSectorPacket dummy{};
    while (m_xa.sector_ring.Pop(dummy)) {
    }
    m_xa.pcm_read = 0u;
    m_xa.pcm_count = 0u;
    m_xa.predictor = {};
    m_xa.resample_pos = 0.0;
    m_xa.resample_step = static_cast<f64>(assets::codecs::xa::kFullSampleRateHz) / static_cast<f64>(kSpuSampleRateHz);
    m_xa.seeded = false;
}

void SPUSynth::SetXaVolume(i16 left, i16 right) noexcept {
    m_xa.vol_left = left;
    m_xa.vol_right = right;
}

usize SPUSynth::QueuedXaSectors() const noexcept {
    return m_xa.sector_ring.size();
}

void SPUSynth::DecodeXaSectorRt(const XaSectorPacket& pkt) noexcept {
    const ByteSpan raw = std::as_bytes(std::span<const u8, kXaSectorBytes>{pkt.bytes});
    const auto header = assets::codecs::xa::ParseHeader(raw);
    if (!header || !header->IsAudio() || header->Is8Bit()) return;

    m_xa.resample_step = static_cast<f64>(header->SampleRateHz()) / static_cast<f64>(kSpuSampleRateHz);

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
    const auto pop_raw = [&](i16& l, i16& r) noexcept -> bool {
        if (m_xa.pcm_count == 0u) return false;
        l = m_xa.pcm_ring[m_xa.pcm_read * 2u];
        r = m_xa.pcm_ring[m_xa.pcm_read * 2u + 1u];
        m_xa.pcm_read = (m_xa.pcm_read + 1u) & (kXaPcmRingFrames - 1u);
        --m_xa.pcm_count;
        return true;
    };

    if (!m_xa.seeded) {
        if (!pop_raw(m_xa.prev_l, m_xa.prev_r)) {
            out_l = 0;
            out_r = 0;
            return;
        }
        if (!pop_raw(m_xa.curr_l, m_xa.curr_r)) {
            m_xa.curr_l = m_xa.prev_l;
            m_xa.curr_r = m_xa.prev_r;
        }
        m_xa.seeded = true;
    }

    while (m_xa.resample_pos >= 1.0) {
        m_xa.prev_l = m_xa.curr_l;
        m_xa.prev_r = m_xa.curr_r;
        if (!pop_raw(m_xa.curr_l, m_xa.curr_r)) {
            out_l = 0;
            out_r = 0;
            m_xa.seeded = false;
            m_xa.resample_pos = 0.0;
            return;
        }
        m_xa.resample_pos -= 1.0;
    }

    const f64 t = m_xa.resample_pos;
    out_l = static_cast<i32>(static_cast<f64>(m_xa.prev_l) + static_cast<f64>(m_xa.curr_l - m_xa.prev_l) * t);
    out_r = static_cast<i32>(static_cast<f64>(m_xa.prev_r) + static_cast<f64>(m_xa.curr_r - m_xa.prev_r) * t);
    m_xa.resample_pos += m_xa.resample_step;
}

} // namespace bof3::audio
