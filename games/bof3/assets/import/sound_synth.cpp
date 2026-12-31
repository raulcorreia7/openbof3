#include "sound_internal.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace bof3::assets::import::sound {
namespace {

using namespace bof3::assets::formats;

constexpr u16 kEmiTypeSeq = 9u;
constexpr u16 kEmiTypeSep = 10u;
constexpr usize kMidiChannelCount = 16u;
constexpr u8 kMidiMetaStatus = 0xFFu;
constexpr u8 kMidiEndOfTrack = 0x2Fu;
constexpr u8 kMidiMetaTempo = 0x51u;
constexpr u8 kMidiStatusNoteOff = 8u;
constexpr u8 kMidiStatusNoteOn = 9u;
constexpr u8 kMidiStatusControl = 11u;
constexpr u8 kMidiStatusProgram = 12u;
constexpr u8 kMidiStatusPitchBend = 14u;
constexpr u8 kMidiCcVolume = 7u;
constexpr u8 kMidiCcPan = 10u;
constexpr u8 kMidiCcExpression = 11u;
constexpr u8 kMidiCcReverb = 91u;
constexpr u8 kMidiCcAllSoundOff = 120u;
constexpr u8 kMidiCcAllNotesOff = 123u;
// True-peak headroom target (-1.313 dBTP, matching StereoLookaheadLimiter::kDefaultCeilingLinear).
constexpr f32 kStudioNormalizeCeiling = 0.859705f;
constexpr f32 kPitchBendCenter = 8192.0f;
constexpr f32 kPitchBendScale = 4096.0f;
constexpr u8 kMidiDataByteLimit = 128u;
constexpr u8 kMidiStatusHighBit = 128u;
constexpr u8 kMidiVarLenMask = 0x7Fu;
constexpr u32 kMidiVarLenShift = 7u;
constexpr i32 kMidiVarLenMaxBytes = 4;
constexpr u8 kMidiChannelMask = 0x0Fu;
constexpr u32 kMidiKindShift = 4u;
constexpr usize kStereoChannels = 2u;
constexpr f64 kMicrosecondsPerSecond = 1e6;
constexpr StrView kSharedBankPath = "bin/bgm/bgm019.emi";
constexpr StrView kSharedBankFallbackPath = "bin/bgm/bgm108.emi";
constexpr usize kReverbTailFrames = kRate / 2u;
constexpr usize kReverbTailChunkFrames = 1024u;
constexpr f64 kMaxMusicFrames = 256.0 * 1024.0 * 1024.0 / (static_cast<f64>(kStereoChannels) * sizeof(f32));

class ScoreReader {
public:
    explicit ScoreReader(ByteSpan bytes) : m_bytes(bytes) {}

    u8 Next() {
        if (m_bytes.empty()) throw std::runtime_error("incomplete sequence event");
        const auto value = std::to_integer<u8>(m_bytes.front());
        m_bytes = m_bytes.subspan(1u);
        return value;
    }

    u8 data() {
        const u8 value = Next();
        if (value >= kMidiDataByteLimit) throw std::runtime_error("invalid sequence data byte");
        return value;
    }

    u32 Delta() {
        u32 value = 0;
        for (i32 i = 0; i < kMidiVarLenMaxBytes; ++i) {
            const u8 octet = Next();
            value = (value << kMidiVarLenShift) | (octet & kMidiVarLenMask);
            if (octet < kMidiDataByteLimit) return value;
        }
        throw std::runtime_error("invalid sequence delta");
    }

private:
    ByteSpan m_bytes;
};

struct Sequencer {
    std::array<Channel, kMidiChannelCount> channels{};
    std::array<u8, kMidiChannelCount> base_volume{};
    std::array<u8, kMidiChannelCount> expression{};
    std::vector<Voice> voices;
    std::vector<AdsrState> envelopes;
    u32 tempo_us_per_quarter = 500000u;
    u8 status = 0;
    bool has_notes = false;
    bool reverb_used = false;
    bool tempo_changed = false;

    Sequencer() noexcept {
        base_volume.fill(kDefaultChannelVolume);
        expression.fill(kDefaultChannelVolume);
    }

    void ApplyControl(Channel& controls, u8 channel, u8 cc, u8 value) {
        if (cc == kMidiCcVolume) {
            base_volume[channel] = value;
            controls.volume =
                static_cast<u8>((u32{base_volume[channel]} * u32{expression[channel]}) / kDefaultChannelVolume);
        } else if (cc == kMidiCcExpression) {
            expression[channel] = value;
            controls.volume =
                static_cast<u8>((u32{base_volume[channel]} * u32{expression[channel]}) / kDefaultChannelVolume);
        } else if (cc == kMidiCcPan) {
            controls.pan = value;
        } else if (cc == kMidiCcReverb) {
            controls.reverb = value;
            if (value != 0u) reverb_used = true;
        } else if (cc == kMidiCcAllSoundOff || cc == kMidiCcAllNotesOff) {
            for (auto& voice : voices) {
                if (voice.channel == channel) voice.releasing = true;
            }
        }
    }

    void ApplyNote(const Bank* bank, Channel& controls, u8 channel, u8 key, u8 velocity, u8 kind) {
        for (auto& voice : voices) {
            if (voice.channel == channel && voice.key == key) voice.releasing = true;
        }
        if (velocity != 0u && kind == kMidiStatusNoteOn) {
            has_notes = true;
            if (bank) {
                const usize prev_count = voices.size();
                PlayNoteAdsr(voices, envelopes, *bank, controls, channel, key, velocity);
                for (usize i = prev_count; i < voices.size(); ++i) {
                    if (voices[i].reverb_send > 0.0f) reverb_used = true;
                }
            }
        }
    }

    bool Event(const Bank* bank, ScoreReader& reader) {
        u8 arg = reader.Next();
        if (arg == kMidiMetaStatus) {
            const u8 meta_type = reader.Next();
            if (meta_type == kMidiEndOfTrack && reader.Next() == 0u) return false;
            if (meta_type == kMidiMetaTempo) {
                const u8 b0 = reader.Next();
                const u8 b1 = reader.Next();
                const u8 b2 = reader.Next();
                const u32 next_tempo = (u32{b0} << 16u) | (u32{b1} << 8u) | u32{b2};
                if (next_tempo > 0u) {
                    tempo_us_per_quarter = next_tempo;
                    tempo_changed = true;
                }
                return true;
            }
            throw std::runtime_error("unsupported sequence meta event");
        }
        if (arg >= kMidiStatusHighBit) {
            status = arg;
            arg = reader.data();
        }
        const u8 channel = status & kMidiChannelMask;
        const u8 kind = status >> kMidiKindShift;
        auto& controls = channels[channel];
        if (kind == kMidiStatusProgram) {
            controls.program = arg;
            return true;
        }
        const u8 value = reader.data();
        if (kind == kMidiStatusNoteOff || kind == kMidiStatusNoteOn) {
            ApplyNote(bank, controls, channel, arg, value, kind);
        } else if (kind == kMidiStatusControl) {
            ApplyControl(controls, channel, arg, value);
        } else if (kind == kMidiStatusPitchBend) {
            controls.bend = (static_cast<f32>(value * kMidiDataByteLimit + arg) - kPitchBendCenter) / kPitchBendScale;
        } else {
            throw std::runtime_error("unsupported sequence event");
        }
        return true;
    }
};

void NormalizePcm(std::vector<f32>& out) {
    if (out.empty()) throw std::runtime_error("empty music sequence");
    f32 peak = 0.0f;
    for (const f32 value : out) peak = std::max(peak, std::abs(value));
    if (peak == 0.0f) throw std::runtime_error("silent music sequence");
    const f32 scale = kStudioNormalizeCeiling / peak;
    for (auto& value : out) value *= scale;
}

usize EstimateMusicFrames(ByteSpan score, u16 ticks_per_quarter, u32 initial_us_per_quarter) noexcept {
    try {
        ScoreReader reader(score);
        u8 status = 0u;
        bool started = false;
        bool reverb_used = false;
        f64 samples_per_tick = static_cast<f64>(initial_us_per_quarter) * kRate /
                               (kMicrosecondsPerSecond * std::max<u16>(ticks_per_quarter, 1u));
        f64 frame = 0.0;
        for (;;) {
            const u32 delta = reader.Delta();
            if (started) frame += static_cast<f64>(delta) * samples_per_tick;
            if (frame > kMaxMusicFrames) return 0u;
            u8 arg = reader.Next();
            if (arg == kMidiMetaStatus) {
                const u8 meta_type = reader.Next();
                if (meta_type == kMidiEndOfTrack && reader.Next() == 0u) break;
                if (meta_type == kMidiMetaTempo) {
                    const u8 b0 = reader.Next();
                    const u8 b1 = reader.Next();
                    const u8 b2 = reader.Next();
                    const u32 next_tempo = (u32{b0} << 16u) | (u32{b1} << 8u) | u32{b2};
                    if (next_tempo > 0u) {
                        samples_per_tick = static_cast<f64>(next_tempo) * kRate /
                                           (kMicrosecondsPerSecond * std::max<u16>(ticks_per_quarter, 1u));
                    }
                    continue;
                }
                return 0u;
            }
            if (arg >= kMidiStatusHighBit) {
                status = arg;
                arg = reader.data();
            }
            const u8 kind = status >> kMidiKindShift;
            if (kind == kMidiStatusProgram) continue;
            const u8 value = reader.data();
            if (kind == kMidiStatusNoteOn && value != 0u) started = true;
            if (kind == kMidiStatusControl && arg == kMidiCcReverb && value != 0u) reverb_used = true;
        }
        const auto base_frames = static_cast<usize>(frame);
        return reverb_used ? (base_frames + kReverbTailFrames) : base_frames;
    } catch (...) {
        return 0u;
    }
}

void MixSegment(Sequencer& sequencer, SeqReverb& reverb, std::vector<f32>& reverb_bus, MutSpan<f32> segment) {
    MutSpan<f32> reverb_span{};
    if (sequencer.reverb_used) {
        reverb_bus.assign(segment.size(), 0.0f);
        reverb_span = MutSpan<f32>(reverb_bus);
    }
    usize write = 0u;
    for (usize i = 0u; i < sequencer.voices.size(); ++i) {
        if (!MixVoiceAdsr(sequencer.voices[i], sequencer.envelopes[i], segment,
                          sequencer.channels[sequencer.voices[i].channel], reverb_span)) {
            continue;
        }
        if (write != i) {
            sequencer.voices[write] = sequencer.voices[i];
            sequencer.envelopes[write] = sequencer.envelopes[i];
        }
        ++write;
    }
    sequencer.voices.resize(write);
    sequencer.envelopes.resize(write);
    if (sequencer.reverb_used) reverb.Process(segment, reverb_bus);
}

} // namespace

// Many SEP slots carry only mixer setup. Use the same event parser as playback.
bool HasNotes(const Sequence& song) {
    ScoreReader reader(song.score);
    Sequencer sequencer;
    do {
        (void)reader.Delta();
        if (!sequencer.Event(nullptr, reader)) return false;
    } while (!sequencer.has_notes);
    return true;
}

AudioClip RenderMusic(const DiscSource& disc, StrView path, u32 index) {
    const auto archive = ReadArchive(disc, path);
    ByteSpan seq_payload = FindEntry(archive, 0u, kEmiTypeSep);
    if (seq_payload.empty()) seq_payload = Entry(archive, 0u, kEmiTypeSeq);
    const auto package = ParseSep(seq_payload);
    const auto& song = package.sequences.at(index);
    // The first score in BGM019 uses programs 12/13 absent in its local bank.
    // The same score is also slot 2 in BGM108, paired with those instruments.
    const bool shared = path == kSharedBankPath && index == 0u;
    const Bank bank = shared ? Bank(ReadArchive(disc, kSharedBankFallbackPath), 0u) : Bank(archive, 0u);
    const u16 tpq = std::max<u16>(song.ticks_per_quarter, 1u);
    f64 samples_per_tick = static_cast<f64>(song.microseconds_per_quarter) * kRate / (kMicrosecondsPerSecond * tpq);
    ScoreReader reader(song.score);
    Sequencer sequencer;
    sequencer.tempo_us_per_quarter = song.microseconds_per_quarter;
    SeqReverb reverb;
    std::vector<f32> reverb_bus;
    AudioClip music;
    auto& out = music.pcm_interleaved;
    const usize estimated_frames = EstimateMusicFrames(song.score, tpq, song.microseconds_per_quarter);
    if (estimated_frames > 0u) out.reserve(kStereoChannels * estimated_frames);
    f64 frame = 0.0;
    do {
        if (sequencer.tempo_changed) {
            samples_per_tick =
                static_cast<f64>(sequencer.tempo_us_per_quarter) * kRate / (kMicrosecondsPerSecond * tpq);
            sequencer.tempo_changed = false;
        }
        const u32 delta = reader.Delta();
        if (!out.empty() || !sequencer.voices.empty()) frame += delta * samples_per_tick;
        if (frame > kMaxMusicFrames) throw std::runtime_error("music exceeds PCM budget");
        const usize offset = out.size();
        out.resize(kStereoChannels * static_cast<usize>(frame));
        if (out.size() != offset) MixSegment(sequencer, reverb, reverb_bus, MutSpan<f32>(out).subspan(offset));
    } while (sequencer.Event(&bank, reader));
    if (sequencer.reverb_used) {
        for (auto& voice : sequencer.voices) voice.releasing = true;
        for (usize drained = 0u; drained < kReverbTailFrames; drained += kReverbTailChunkFrames) {
            const usize step = std::min(kReverbTailChunkFrames, kReverbTailFrames - drained);
            const usize offset = out.size();
            out.resize(offset + kStereoChannels * step);
            MixSegment(sequencer, reverb, reverb_bus, MutSpan<f32>(out).subspan(offset));
        }
    }
    NormalizePcm(out);
    return music;
}

AudioClip RenderEffect(const Sample& sample) {
    AudioClip clip;
    const usize frames = sample.pcm.size() * kRate / static_cast<usize>(kSpuRate);
    clip.pcm_interleaved.resize(kStereoChannels * frames);
    Voice voice{};
    voice.sample = &sample;
    voice.pitch = kSpuRate / static_cast<f32>(kRate);
    voice.left = 1.0f;
    voice.right = 1.0f;
    const Channel neutral{};
    MixVoice(voice, clip.pcm_interleaved, neutral);
    return clip;
}

// A type-8 cue selects one or more adjacent VAB tones. Its low key is
// the played note. Preserve the relative pitch, volume and pan of each layer.
AudioClip RenderCue(const Bank& bank, const Cue& cue) {
    const auto tones = bank.ProgramTones(cue.program);
    if (tones.empty()) throw std::runtime_error("invalid effect program");
    std::vector<Voice> voices;
    usize frames = 0;
    for (usize index = cue.tone; index <= usize{cue.tone} + cue.layers; ++index) {
        if (index >= tones.size()) throw std::runtime_error("invalid effect layer");
        const auto& tone = tones[index];
        const auto& sample = bank.samples.at(tone.sample);
        const f32 semitones =
            static_cast<f32>(tone.low - tone.center) + static_cast<f32>(tone.shift) / kToneShiftDivisor;
        const auto pitch = (kSpuRate / static_cast<f32>(kRate)) * std::exp2(semitones / kSemitonesPerOctave);
        const f32 pan = static_cast<f32>(tone.pan) / kMidiNorm;
        const f32 gain = static_cast<f32>(tone.volume) / kMidiNorm;
        Voice v{};
        v.sample = &sample;
        v.key = tone.low;
        v.pitch = pitch;
        v.left = gain * (1.0f - pan);
        v.right = gain * pan;
        voices.push_back(v);
        frames = std::max(frames, static_cast<usize>(std::ceil(static_cast<f64>(sample.pcm.size()) / pitch)));
    }
    AudioClip clip;
    clip.pcm_interleaved.resize(kStereoChannels * frames);
    const Channel neutral{};
    for (auto& voice : voices) MixVoice(voice, clip.pcm_interleaved, neutral);
    return clip;
}

} // namespace bof3::assets::import::sound
