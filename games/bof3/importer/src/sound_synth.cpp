#include "sound_internal.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace bof3::importer::sound {
namespace {

using namespace bof3::retail;

constexpr u16 kEmiTypeSep = 10u;
constexpr usize kMidiChannelCount = 16u;
constexpr u8 kMidiMetaStatus = 0xFFu;
constexpr u8 kMidiEndOfTrack = 0x2Fu;
constexpr u8 kMidiStatusNoteOff = 8u;
constexpr u8 kMidiStatusNoteOn = 9u;
constexpr u8 kMidiStatusControl = 11u;
constexpr u8 kMidiStatusProgram = 12u;
constexpr u8 kMidiStatusPitchBend = 14u;
constexpr u8 kMidiCcVolume = 7u;
constexpr u8 kMidiCcPan = 10u;
constexpr u8 kMidiCcReverb = 91u;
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
constexpr f64 kMaxMusicFrames = 256.0 * 1024.0 * 1024.0 / (static_cast<f64>(kStereoChannels) * sizeof(f32));

class ScoreReader {
public:
    explicit ScoreReader(ByteSpan bytes) : bytes_(bytes) {}

    u8 next() {
        if (bytes_.empty()) throw std::runtime_error("incomplete sequence event");
        const auto value = std::to_integer<u8>(bytes_.front());
        bytes_ = bytes_.subspan(1u);
        return value;
    }

    u8 data() {
        const u8 value = next();
        if (value >= kMidiDataByteLimit) throw std::runtime_error("invalid sequence data byte");
        return value;
    }

    u32 delta() {
        u32 value = 0;
        for (i32 i = 0; i < kMidiVarLenMaxBytes; ++i) {
            const u8 octet = next();
            value = (value << kMidiVarLenShift) | (octet & kMidiVarLenMask);
            if (octet < kMidiDataByteLimit) return value;
        }
        throw std::runtime_error("invalid sequence delta");
    }

private:
    ByteSpan bytes_;
};

struct Sequencer {
    std::array<Channel, kMidiChannelCount> channels{};
    std::vector<Voice> voices;
    u8 status = 0;
    bool has_notes = false;
    bool reverb_used = false;

    void apply_control(Channel& controls, u8 cc, u8 value) {
        if (cc == kMidiCcVolume) controls.volume = value;
        if (cc == kMidiCcPan) controls.pan = value;
        if (cc == kMidiCcReverb) {
            controls.reverb = value;
            if (value != 0u) reverb_used = true;
        }
    }

    void apply_note(const Bank* bank, Channel& controls, u8 channel, u8 key, u8 velocity, u8 kind) {
        for (auto& voice : voices) {
            if (voice.channel == channel && voice.key == key) voice.releasing = true;
        }
        if (velocity != 0u && kind == kMidiStatusNoteOn) {
            has_notes = true;
            if (bank) play_note(voices, *bank, controls, channel, key, velocity);
        }
    }

    bool event(const Bank* bank, ScoreReader& reader) {
        u8 arg = reader.next();
        if (arg == kMidiMetaStatus) {
            if (reader.next() == kMidiEndOfTrack && reader.next() == 0u) return false;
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
            apply_note(bank, controls, channel, arg, value, kind);
        } else if (kind == kMidiStatusControl) {
            apply_control(controls, arg, value);
        } else if (kind == kMidiStatusPitchBend) {
            controls.bend = (static_cast<f32>(value * kMidiDataByteLimit + arg) - kPitchBendCenter) / kPitchBendScale;
        } else {
            throw std::runtime_error("unsupported sequence event");
        }
        return true;
    }
};

void normalize_pcm(std::vector<f32>& out) {
    if (out.empty()) throw std::runtime_error("empty music sequence");
    f32 peak = 0.0f;
    for (const f32 value : out) peak = std::max(peak, std::abs(value));
    if (peak == 0.0f) throw std::runtime_error("silent music sequence");
    for (auto& value : out) value /= peak;
}

void mix_segment(Sequencer& sequencer, SeqReverb& reverb, std::vector<f32>& reverb_bus, MutSpan<f32> segment) {
    MutSpan<f32> reverb_span{};
    if (sequencer.reverb_used) {
        reverb_bus.assign(segment.size(), 0.0f);
        reverb_span = MutSpan<f32>(reverb_bus);
    }
    for (auto& voice : sequencer.voices) {
        if (!mix_voice(voice, segment, sequencer.channels[voice.channel], reverb_span)) voice.sample = nullptr;
    }
    if (sequencer.reverb_used) reverb.process(segment, reverb_bus);
    std::erase_if(sequencer.voices, [](const Voice& voice) { return !voice.sample; });
}

} // namespace

// Many SEP slots carry only mixer setup. Use the same event parser as playback.
bool has_notes(const Sequence& song) {
    ScoreReader reader(song.score);
    Sequencer sequencer;
    do {
        (void)reader.delta();
        if (!sequencer.event(nullptr, reader)) return false;
    } while (!sequencer.has_notes);
    return true;
}

AudioClip render_music(const DiscSource& disc, StrView path, u32 index) {
    const auto archive = read_archive(disc, path);
    const auto package = parse_sep(entry(archive, 0u, kEmiTypeSep));
    const auto& song = package.sequences.at(index);
    // The first score in BGM019 uses programs 12/13 absent in its local bank.
    // The same score is also slot 2 in BGM108, paired with those instruments.
    const bool shared = path == kSharedBankPath && index == 0u;
    const Bank bank = shared ? Bank(read_archive(disc, kSharedBankFallbackPath), 0u) : Bank(archive, 0u);
    const f64 samples_per_tick =
        static_cast<f64>(song.microseconds_per_quarter) * kRate / (kMicrosecondsPerSecond * song.ticks_per_quarter);
    ScoreReader reader(song.score);
    Sequencer sequencer;
    SeqReverb reverb;
    std::vector<f32> reverb_bus;
    AudioClip music;
    auto& out = music.pcm_interleaved;
    f64 frame = 0.0;
    do {
        const u32 delta = reader.delta();
        if (!out.empty() || !sequencer.voices.empty()) frame += delta * samples_per_tick;
        if (frame > kMaxMusicFrames) throw std::runtime_error("music exceeds PCM budget");
        const usize offset = out.size();
        out.resize(kStereoChannels * static_cast<usize>(frame));
        if (out.size() != offset) mix_segment(sequencer, reverb, reverb_bus, MutSpan<f32>(out).subspan(offset));
    } while (sequencer.event(&bank, reader));
    normalize_pcm(out);
    return music;
}

AudioClip render_effect(const Sample& sample) {
    AudioClip clip;
    const usize frames = sample.pcm.size() * kRate / static_cast<usize>(kSpuRate);
    clip.pcm_interleaved.resize(kStereoChannels * frames);
    Voice voice{};
    voice.sample = &sample;
    voice.pitch = kSpuRate / static_cast<f32>(kRate);
    voice.left = 1.0f;
    voice.right = 1.0f;
    const Channel neutral{};
    mix_voice(voice, clip.pcm_interleaved, neutral);
    return clip;
}

// A type-8 cue selects one or more adjacent VAB tones. Its low key is
// the played note. Preserve the relative pitch, volume and pan of each layer.
AudioClip render_cue(const Bank& bank, const Cue& cue) {
    const auto tones = bank.program_tones(cue.program);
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
    for (auto& voice : voices) mix_voice(voice, clip.pcm_interleaved, neutral);
    return clip;
}

} // namespace bof3::importer::sound
