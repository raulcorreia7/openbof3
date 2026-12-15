#include <content/retail/sep.hpp>
#include <content/retail/vab.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace bof3::legacy {
namespace {

using namespace content::retail;
using engine::client::AudioClip;

struct Sample {
    std::vector<f32> pcm;
    usize loop = 0;
    bool repeats = false;
};

// SPU ADPCM blocks hold 28 little-nibble-first samples and one predictor pair.
// https://psx-spx.consoledev.net/soundprocessingunitspu/
Sample decode_sample(Span<AdpcmFrame> blocks) {
    constexpr std::array<i32, 5> a = {0, 60, 115, 98, 122};
    constexpr std::array<i32, 5> b = {0, 0, -52, -55, -60};
    Sample out;
    out.pcm.reserve(blocks.size() * 28);
    i32 prev = 0;
    i32 older = 0;
    for (const auto& block : blocks) {
        const usize filter = block.filter_shift >> 4;
        const i32 scale = 4096 >> (block.filter_shift & 15);
        if ((block.flags & 4) != 0) out.loop = out.pcm.size();
        for (usize i = 0; i < 28; ++i) {
            const i32 nibble = (std::to_integer<i32>(block.nibbles[i / 2]) >> (4 * (i % 2))) & 15;
            const i32 prediction = (a[filter] * prev + b[filter] * older + 32) >> 6;
            older = prev;
            prev = std::clamp(prediction + ((nibble ^ 8) - 8) * scale, -32768, 32767);
            out.pcm.push_back(static_cast<f32>(prev) / 32768.0f);
        }
        if ((block.flags & 1) == 0) continue;
        out.repeats = (block.flags & 2) != 0;
        break;
    }
    return out;
}

struct Bank {
    VabHeader header;
    std::vector<Sample> samples;
    std::array<usize, 128> block_by_program{};

    Bank(const EmiArchive& archive, u32 address) : header(parse_vab_header(entry(archive, address, 6))) {
        const auto body = parse_vab_body(entry(archive, address, 7));
        validate_bank(header, body);
        auto blocks = Span<AdpcmFrame>(body.frames);
        samples.resize(static_cast<usize>(header.sample_count) + 1);
        for (usize i = 1; i < samples.size(); ++i) {
            const usize count = header.sample_sizes[i] / 2;
            samples[i] = decode_sample(blocks.first(count));
            blocks = blocks.subspan(count);
        }
        usize block = 0;
        for (usize i = 0; i < header.programs.size(); ++i) {
            if (header.programs[i].tones != 0) block_by_program[i] = block++;
        }
    }
};

struct Channel {
    u8 program = 0;
    u8 volume = 127;
    u8 pan = 64;
    f32 bend = 0.0f;
};

struct Voice {
    const Sample* sample;
    u8 channel, key;
    f32 pitch, left, right;
    f64 cursor = 0;
};

constexpr u32 kRate = 48000;

void play_note(std::vector<Voice>& voices, const Bank& bank, Channel controls, u8 channel, u8 key, u8 velocity) {
    const auto& program = bank.header.programs[controls.program];
    if (program.tones == 0) return;
    const auto& block = bank.header.blocks[bank.block_by_program[controls.program]];
    for (usize i = 0; i < program.tones; ++i) {
        const auto& tone = block[i];
        if (key < tone.low || key > tone.high || tone.sample >= bank.samples.size()) continue;
        const auto& sample = bank.samples[tone.sample];
        if (sample.pcm.empty()) continue;
        const f32 semitones = static_cast<f32>(key - tone.center) + static_cast<f32>(tone.shift) / 128.0f;
        const f32 pitch = (44100.0f / kRate) * std::exp2(semitones / 12.0f);
        const f32 pan = std::clamp(static_cast<f32>(controls.pan + tone.pan - 64) / 127.0f, 0.0f, 1.0f);
        const f32 gain = (static_cast<f32>(velocity) / 127.0f) * (static_cast<f32>(tone.volume) / 127.0f) *
                         (static_cast<f32>(controls.volume) / 127.0f) * (static_cast<f32>(program.volume) / 127.0f);
        voices.push_back({&sample, channel, key, pitch, gain * (1.0f - pan), gain * pan});
    }
}

// Mix a run between two sequence events. Preserve waveform loop points while a key is held.
bool mix_voice(Voice& voice, MutSpan<f32> output, f32 bend) {
    const auto& sample = *voice.sample;
    const f64 pitch = voice.pitch * std::exp2(bend / 12.0f);
    const auto length = static_cast<f64>(sample.pcm.size());
    const auto loop = static_cast<f64>(sample.loop);
    for (usize i = 0; i < output.size(); i += 2) {
        if (voice.cursor >= length) {
            if (!sample.repeats) return false;
            voice.cursor = loop + std::fmod(voice.cursor - length, length - loop);
        }
        const auto index = static_cast<usize>(voice.cursor);
        const f32 a = sample.pcm[index];
        const f32 b = index + 1 < sample.pcm.size() ? sample.pcm[index + 1] : a;
        const f32 value = std::lerp(a, b, static_cast<f32>(voice.cursor - static_cast<f64>(index)));
        output[i] += value * voice.left;
        output[i + 1] += value * voice.right;
        voice.cursor += pitch;
    }
    return true;
}

class ScoreReader {
public:
    explicit ScoreReader(ByteSpan bytes) : bytes_(bytes) {}

    u8 next() {
        if (bytes_.empty()) throw std::runtime_error("incomplete sequence event");
        const auto value = std::to_integer<u8>(bytes_.front());
        bytes_ = bytes_.subspan(1);
        return value;
    }

    u8 data() {
        const u8 value = next();
        if (value >= 128) throw std::runtime_error("invalid sequence data byte");
        return value;
    }

    u32 delta() {
        u32 value = 0;
        for (int i = 0; i < 4; ++i) {
            const u8 octet = next();
            value = (value << 7) | (octet & 127u);
            if (octet < 128) return value;
        }
        throw std::runtime_error("invalid sequence delta");
    }

private:
    ByteSpan bytes_;
};

struct Sequencer {
    std::array<Channel, 16> channels{};
    std::vector<Voice> voices;
    u8 status = 0;

    bool event(const Bank& bank, ScoreReader& reader) {
        u8 arg = reader.next();
        if (arg == 0xff) {
            if (reader.next() == 0x2f && reader.next() == 0) return false;
            throw std::runtime_error("unsupported sequence meta event");
        }
        if (arg >= 128) {
            status = arg;
            arg = reader.data();
        }
        const u8 channel = status & 15;
        auto& controls = channels[channel];
        if (status >> 4 == 12) {
            controls.program = arg;
            return true;
        }
        const u8 value = reader.data();
        switch (status >> 4) {
        case 8:
        case 9:
            std::erase_if(voices, [&](const Voice& voice) { return voice.channel == channel && voice.key == arg; });
            if (value != 0 && status >> 4 == 9) play_note(voices, bank, controls, channel, arg, value);
            break;
        case 11:
            if (arg == 7) controls.volume = value;
            if (arg == 10) controls.pan = value;
            break;
        case 14:
            controls.bend = static_cast<f32>(value * 128 + arg - 8192) / 4096.0f;
            break;
        default:
            throw std::runtime_error("unsupported sequence event");
        }
        return true;
    }
};

AudioClip render_music(const EmiArchive& archive) {
    const Bank bank(archive, 0);
    const auto package = parse_sep(entry(archive, 0, 10));
    const auto& song = package.sequences.front();
    const f64 samples_per_tick =
        static_cast<f64>(song.microseconds_per_quarter) * kRate / (1e6 * song.ticks_per_quarter);
    ScoreReader reader(song.score);
    Sequencer sequencer;
    AudioClip music;
    auto& out = music.pcm_interleaved;
    f64 frame = 0;
    do {
        const u32 delta = reader.delta();
        if (!out.empty() || !sequencer.voices.empty()) frame += delta * samples_per_tick;
        if (frame > 256.0 * 1024 * 1024 / (2 * sizeof(f32))) throw std::runtime_error("music exceeds PCM budget");
        const usize offset = out.size();
        out.resize(2 * static_cast<usize>(frame));
        if (out.size() == offset) continue;
        const auto segment = MutSpan<f32>(out).subspan(offset);
        for (auto& voice : sequencer.voices) {
            if (!mix_voice(voice, segment, sequencer.channels[voice.channel].bend)) voice.sample = nullptr;
        }
        std::erase_if(sequencer.voices, [](const Voice& voice) { return !voice.sample; });
    } while (sequencer.event(bank, reader));
    if (out.empty()) throw std::runtime_error("empty music sequence");
    f32 peak = 0;
    for (const f32 value : out) peak = std::max(peak, std::abs(value));
    if (peak == 0) throw std::runtime_error("silent music sequence");
    for (auto& value : out) value /= peak;
    return music;
}

AudioClip render_effect(const Sample& sample) {
    AudioClip clip;
    const usize frames = sample.pcm.size() * kRate / 44100;
    clip.pcm_interleaved.resize(2 * frames);
    Voice voice{&sample, 0, 0, 44100.0f / kRate, 1.0f, 1.0f};
    mix_voice(voice, clip.pcm_interleaved, 0);
    return clip;
}

std::vector<AudioClip> sound_bank(const DiscCueReader& disc) {
    std::vector<AudioClip> bank;
    bank.push_back(render_music(read_archive(disc, "bin/bgm/bgm002.emi")));
    const Bank effects(read_archive(disc, "bin/world00/area000.emi"), 2);
    // Confirm, cursor, cancel and battle cues for the slice.
    for (const usize id : {10u, 16u, 14u, 12u}) {
        bank.push_back(render_effect(effects.samples.at(id)));
    }
    return bank;
}

} // namespace

extern "C" bool engine_load_audio(const char* source, std::vector<AudioClip>* clips, Str* error) {
    return load_catalog(source, clips, error, sound_bank);
}

} // namespace bof3::legacy
