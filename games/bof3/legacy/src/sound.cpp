#include <bof3/types.hpp>
#include <content/retail/cues.hpp>
#include <content/retail/sep.hpp>
#include <content/retail/vab.hpp>

#include "catalog.hpp"
#include "streams.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace bof3::legacy {
namespace {

using namespace content::retail;
using engine::audio::AudioClip;

struct Sample {
    std::vector<f32> pcm;
    usize loop = 0;
    bool repeats = false;
};

// SPU ADPCM blocks hold 28 little-nibble-first samples and one predictor pair.
// https://psx-spx.consoledev.net/soundprocessingunitspu/
Sample decode_sample(Span<AdpcmFrame> blocks) {
    Sample out;
    out.pcm.reserve(blocks.size() * 28);
    AdpcmHistory history;
    for (const auto& block : blocks) {
        if ((block.flags & 4) != 0) out.loop = out.pcm.size();
        for (usize i = 0; i < 28; ++i) {
            const i32 nibble = (std::to_integer<i32>(block.nibbles[i / 2]) >> (4 * (i % 2))) & 15;
            out.pcm.push_back(history.decode(nibble, block.filter_shift));
        }
        if ((block.flags & 1) == 0) continue;
        out.repeats = (block.flags & 2) != 0;
        break;
    }
    return out;
}

constexpr u32 kVabProgramBlockBytes = 0x200u;
constexpr u32 kVabToneBytes = 0x20u;
constexpr usize kVabMaxTonesPerProgram = 16u;

// Validated retail VAB program-to-tone-block offset entry (matching 0x200 program / 0x20 tone strides).
struct ProgramToneLayout {
    usize block_index = 0;
    u32 byte_offset = 0;
    u8 tone_count = 0;
    bool valid = false;
};

struct Bank {
    VabHeader header;
    std::vector<Sample> samples;
    std::array<ProgramToneLayout, 128> program_offsets{};

    Bank(const EmiArchive& archive, u32 address) : header(parse_vab_header(entry(archive, address, 6))) {
        const auto body = parse_vab_body(entry(archive, address, 7));
        validate_bank(header, body);
        auto blocks = Span<AdpcmFrame>(body.frames);
        samples.resize(static_cast<usize>(header.sample_count) + 1);
        for (usize i = 1; i < samples.size(); ++i) {
            const usize count = header.sample_sizes[i] / 2;
            if (count > blocks.size()) throw std::runtime_error("VAB sample block exceeds body bounds");
            samples[i] = decode_sample(blocks.first(count));
            blocks = blocks.subspan(count);
        }

        const usize total_tone_bytes = header.blocks.size() * kVabProgramBlockBytes;
        usize block = 0;
        usize total_tones = 0;
        for (usize i = 0; i < header.programs.size(); ++i) {
            const u8 tone_count = header.programs[i].tones;
            if (tone_count == 0u) continue;
            if (tone_count > kVabMaxTonesPerProgram) throw std::runtime_error("VAB program tone count exceeds 16");
            if (block >= header.blocks.size()) throw std::runtime_error("VAB program block offset out of bounds");
            const u32 byte_offset = static_cast<u32>(block) * kVabProgramBlockBytes;
            if (static_cast<usize>(byte_offset) + static_cast<usize>(tone_count) * kVabToneBytes > total_tone_bytes) {
                throw std::runtime_error("VAB program tone byte span exceeds block table");
            }
            for (usize t = 0; t < tone_count; ++t) {
                if (header.blocks[block][t].program != i) {
                    throw std::runtime_error("VAB tone block program ownership mismatch");
                }
            }
            program_offsets[i] = ProgramToneLayout{block, byte_offset, tone_count, true};
            total_tones += tone_count;
            ++block;
        }
        if (block != header.blocks.size() || total_tones != header.tone_count) {
            throw std::runtime_error("VAB program offset table does not match header tone counts");
        }
    }

    [[nodiscard]] Span<const VabTone> program_tones(usize program_index) const noexcept {
        if (program_index >= program_offsets.size()) return {};
        const auto& layout = program_offsets[program_index];
        if (!layout.valid || layout.block_index >= header.blocks.size()) return {};
        const usize count = std::min<usize>(layout.tone_count, header.blocks[layout.block_index].size());
        return {header.blocks[layout.block_index].data(), count};
    }
};

struct Channel {
    u8 program = 0;
    u8 volume = 127;
    u8 pan = 64;
    u8 reverb = 0;
    f32 bend = 0.0f;
};

struct Voice {
    const Sample* sample = nullptr;
    u8 channel = 0;
    u8 key = 0;
    f32 pitch = 1.0f;
    f32 base_gain = 1.0f;
    f32 tone_pan = 64.0f;
    f32 left = 1.0f;
    f32 right = 1.0f;
    f32 reverb_send = 0.0f;
    f64 cursor = 0.0;
    f32 env = 1.0f;
    f32 release_step = 0.01f;
    bool release_exp = false;
    bool releasing = false;
    bool dynamic_cc = false;
};

// Fixed-size damped stereo feedback comb reverb for MIDI CC 91 sends during offline BGM synthesis.
struct SeqReverb {
    static constexpr usize kBufFrames = 2048u;
    static constexpr usize kMask = kBufFrames - 1u;
    static constexpr usize kDelayL = 1559u;
    static constexpr usize kDelayR = 1777u;

    std::array<f32, kBufFrames> delay_l{};
    std::array<f32, kBufFrames> delay_r{};
    usize cursor = 0;
    f32 lp_l = 0.0f;
    f32 lp_r = 0.0f;

    void process(MutSpan<f32> output, Span<const f32> send_bus) noexcept {
        constexpr f32 kWet = 0.35f;
        constexpr f32 kFeedback = 0.50f;
        constexpr f32 kDamp = 0.30f;
        for (usize i = 0; i < output.size(); i += 2u) {
            const usize idx = cursor;
            const f32 delayed_l = delay_l[(idx + kBufFrames - kDelayL) & kMask];
            const f32 delayed_r = delay_r[(idx + kBufFrames - kDelayR) & kMask];
            lp_l = delayed_l * (1.0f - kDamp) + lp_l * kDamp;
            lp_r = delayed_r * (1.0f - kDamp) + lp_r * kDamp;
            if (std::abs(lp_l) < 1e-15f) lp_l = 0.0f;
            if (std::abs(lp_r) < 1e-15f) lp_r = 0.0f;
            delay_l[idx] = send_bus[i] + lp_l * kFeedback;
            delay_r[idx] = send_bus[i + 1u] + lp_r * kFeedback;
            output[i] += delayed_l * kWet;
            output[i + 1u] += delayed_r * kWet;
            cursor = (idx + 1u) & kMask;
        }
    }
};

constexpr u32 kRate = 48000;

f32 spu_release_step(u16 adsr2) noexcept {
    // Low 5 bits encode SPU release shift Rr (0..31); baseline -8/32768 per 44.1 kHz tick at Rr=11.
    const i32 rr = static_cast<i32>(adsr2 & 0x1Fu);
    const f32 step_44k = (8.0f / 32768.0f) * std::exp2(static_cast<f32>(11 - rr));
    constexpr f32 kMinStep = 1.0f / (6.0f * static_cast<f32>(kRate));
    return std::clamp(step_44k * (44100.0f / static_cast<f32>(kRate)), kMinStep, 1.0f);
}

void play_note(std::vector<Voice>& voices, const Bank& bank, Channel controls, u8 channel, u8 key, u8 velocity) {
    if (controls.program >= bank.header.programs.size()) return;
    const auto tones = bank.program_tones(controls.program);
    if (tones.empty()) return;
    const auto& program = bank.header.programs[controls.program];
    for (const auto& tone : tones) {
        if (key < tone.low || key > tone.high || tone.sample >= bank.samples.size()) continue;
        const auto& sample = bank.samples[tone.sample];
        if (sample.pcm.empty()) continue;
        const f32 semitones = static_cast<f32>(key - tone.center) + static_cast<f32>(tone.shift) / 128.0f;
        const f32 pitch = (44100.0f / kRate) * std::exp2(semitones / 12.0f);
        const f32 base_gain = (static_cast<f32>(velocity) / 127.0f) * (static_cast<f32>(tone.volume) / 127.0f) *
                              (static_cast<f32>(program.volume) / 127.0f);
        const f32 pan = std::clamp(static_cast<f32>(controls.pan + tone.pan - 64) / 127.0f, 0.0f, 1.0f);
        const f32 gain = base_gain * (static_cast<f32>(controls.volume) / 127.0f);
        const f32 reverb_send = static_cast<f32>(controls.reverb) / 127.0f;
        const bool exp_mode = ((tone.adsr2 >> 5u) & 1u) != 0u;
        Voice v{};
        v.sample = &sample;
        v.channel = channel;
        v.key = key;
        v.pitch = pitch;
        v.base_gain = base_gain;
        v.tone_pan = static_cast<f32>(tone.pan);
        v.left = gain * (1.0f - pan);
        v.right = gain * pan;
        v.reverb_send = reverb_send;
        v.release_step = spu_release_step(tone.adsr2);
        v.release_exp = exp_mode;
        v.dynamic_cc = true;
        voices.push_back(v);
    }
}

// Mix a run between two sequence events, smoothing live CC 7/10/91 sweeps and preserving waveform loop points.
bool mix_voice(Voice& voice, MutSpan<f32> output, const Channel& controls, MutSpan<f32> reverb_bus = {}) {
    const auto& sample = *voice.sample;
    const f64 pitch = voice.pitch * std::exp2(controls.bend / 12.0f);
    const auto length = static_cast<f64>(sample.pcm.size());
    const auto loop = static_cast<f64>(sample.loop);

    constexpr f32 kCcSmoothAlpha = 1.0f / 240.0f;
    f32 target_l = voice.left;
    f32 target_r = voice.right;
    f32 target_rev = voice.reverb_send;
    if (voice.dynamic_cc) {
        const f32 pan = std::clamp((static_cast<f32>(controls.pan) + voice.tone_pan - 64.0f) / 127.0f, 0.0f, 1.0f);
        const f32 gain = voice.base_gain * (static_cast<f32>(controls.volume) / 127.0f);
        target_l = gain * (1.0f - pan);
        target_r = gain * pan;
        target_rev = static_cast<f32>(controls.reverb) / 127.0f;
    }

    const bool write_reverb = reverb_bus.size() == output.size();
    for (usize i = 0; i < output.size(); i += 2) {
        if (voice.cursor >= length) {
            if (!sample.repeats) return false;
            voice.cursor = loop + std::fmod(voice.cursor - length, length - loop);
        }
        if (voice.dynamic_cc) {
            voice.left += (target_l - voice.left) * kCcSmoothAlpha;
            voice.right += (target_r - voice.right) * kCcSmoothAlpha;
            voice.reverb_send += (target_rev - voice.reverb_send) * kCcSmoothAlpha;
        }
        const auto index = static_cast<usize>(voice.cursor);
        const f32 a = sample.pcm[index];
        const f32 b = index + 1 < sample.pcm.size() ? sample.pcm[index + 1] : a;
        const f32 value = std::lerp(a, b, static_cast<f32>(voice.cursor - static_cast<f64>(index))) * voice.env;
        const f32 sample_l = value * voice.left;
        const f32 sample_r = value * voice.right;
        output[i] += sample_l;
        output[i + 1] += sample_r;
        if (write_reverb && voice.reverb_send > 1e-5f) {
            reverb_bus[i] += sample_l * voice.reverb_send;
            reverb_bus[i + 1] += sample_r * voice.reverb_send;
        }
        voice.cursor += pitch;
        if (voice.releasing) {
            if (voice.release_exp) {
                voice.env *= std::max(0.0f, 1.0f - voice.release_step);
            } else {
                voice.env -= voice.release_step;
            }
            if (voice.env < 1e-4f) return false;
        }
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
        for (i32 i = 0; i < 4; ++i) {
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

    bool has_notes = false;
    bool reverb_used = false;

    bool event(const Bank* bank, ScoreReader& reader) {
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
            for (auto& voice : voices) {
                if (voice.channel == channel && voice.key == arg) voice.releasing = true;
            }
            if (value != 0 && status >> 4 == 9) {
                has_notes = true;
                if (bank) play_note(voices, *bank, controls, channel, arg, value);
            }
            break;
        case 11:
            if (arg == 7) controls.volume = value;
            if (arg == 10) controls.pan = value;
            if (arg == 91) {
                controls.reverb = value;
                if (value != 0u) reverb_used = true;
            }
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

AudioClip render_music(const DiscCueReader& disc, StrView path, u32 index) {
    const auto archive = read_archive(disc, path);
    const auto package = parse_sep(entry(archive, 0, 10));
    const auto& song = package.sequences.at(index);
    // The first score in BGM019 uses programs 12/13 absent in its local bank.
    // The same score is also slot 2 in BGM108, paired with those instruments.
    const bool shared = path == "bin/bgm/bgm019.emi" && index == 0;
    const Bank bank = shared ? Bank(read_archive(disc, "bin/bgm/bgm108.emi"), 0) : Bank(archive, 0);
    const f64 samples_per_tick =
        static_cast<f64>(song.microseconds_per_quarter) * kRate / (1e6 * song.ticks_per_quarter);
    ScoreReader reader(song.score);
    Sequencer sequencer;
    SeqReverb reverb;
    std::vector<f32> reverb_bus;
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
    } while (sequencer.event(&bank, reader));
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
    Voice voice{};
    voice.sample = &sample;
    voice.pitch = 44100.0f / kRate;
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
        const auto pitch =
            (44100.0f / kRate) *
            std::exp2((static_cast<f32>(tone.low - tone.center) + static_cast<f32>(tone.shift) / 128.0f) / 12.0f);
        const f32 pan = static_cast<f32>(tone.pan) / 127.0f;
        const f32 gain = static_cast<f32>(tone.volume) / 127.0f;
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
    clip.pcm_interleaved.resize(2 * frames);
    const Channel neutral{};
    for (auto& voice : voices) mix_voice(voice, clip.pcm_interleaved, neutral);
    return clip;
}

std::vector<AudioClip> sound_bank(const DiscCueReader& disc) {
    std::vector<AudioClip> clips;
    clips.push_back(render_music(disc, "bin/etc/demo.emi", 0));
    // BATTLE includes both the common menu bank (1) and battle effects (2).
    const auto archive = read_archive(disc, "bin/battle/battle.emi");
    for (const u32 id : {1u, 2u}) {
        const Bank bank(archive, id);
        const auto cues = parse_cues(entry(archive, id, 8));
        for (const auto& cue : cues.records) clips.push_back(render_cue(bank, cue));
    }
    return clips;
}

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

// Empty slots and silent padding blocks are not sound cues.
bool has_signal(Span<AdpcmFrame> blocks) {
    for (const auto& block : blocks) {
        if (std::ranges::any_of(block.nibbles, [](byte b) { return b != byte{}; })) return true;
        if ((block.flags & 1u) != 0) break;
    }
    return false;
}

void index_samples(const EmiArchive& archive, const EmiEntry& file, StrView path, std::vector<Track>& tracks) {
    const auto header = parse_vab_header(file.payload);
    const auto body = parse_vab_body(entry(archive, file.ram_ptr, 7));
    validate_bank(header, body);
    auto blocks = Span<AdpcmFrame>(body.frames);
    for (u32 i = 1; i <= header.sample_count; ++i) {
        const usize count = header.sample_sizes[i] / 2;
        if (has_signal(blocks.first(count))) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Sample});
        blocks = blocks.subspan(count);
    }
}

void index_archive(const DiscCueReader& disc, StrView path, std::vector<Track>& tracks) {
    const auto archive = read_archive(disc, path);
    for (const auto& file : archive.entries) {
        if (file.file_type == 10) {
            const auto package = parse_sep(file.payload);
            for (u32 i = 0; i < package.sequences.size(); ++i) {
                if (has_notes(package.sequences[i])) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Music});
            }
        } else if (file.file_type == 6) {
            index_samples(archive, file, path, tracks);
        }
    }
}

Str track_name(const Track& track) {
    const auto file = std::filesystem::path(track.path).stem().string();
    const auto number = std::to_string(track.index);
    switch (track.kind) {
    case TrackKind::Music:
        return score_name(file, track.index);
    case TrackKind::Xa:
        return "XA  " + file + " / " + number;
    case TrackKind::Movie:
        return "Movie  " + file;
    case TrackKind::Sample:
        return "Sample  " + file + " / " + std::to_string(track.bank) + " / " + number;
    }
    throw std::runtime_error("unknown track type");
}

struct MediaCatalog {
    DiscCueReader disc;
    std::vector<Track> tracks;

    std::vector<Str> index() {
        for (const auto& file : disc.list_files(".emi")) index_archive(disc, file.path, tracks);
        index_streams(disc, tracks);
        std::ranges::sort(tracks, [](const Track& a, const Track& b) {
            return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
        });
        std::vector<Str> names;
        names.reserve(tracks.size());
        for (const auto& track : tracks) names.push_back(track_name(track));
        return names;
    }

    AudioClip decode(const Track& track, std::vector<engine::sim::RenderImage>& frames, f32& fps) const {
        if (track.kind == TrackKind::Music) return render_music(disc, track.path, track.index);
        if (track.kind == TrackKind::Sample) {
            const Bank bank(read_archive(disc, track.path), track.bank);
            return render_effect(bank.samples.at(track.index));
        }
        return decode_stream(disc, track, frames, fps);
    }
};

} // namespace

extern "C" bool engine_load_audio(const char* source, std::vector<AudioClip>* clips, Str* error) {
    return load_catalog(source, clips, error, sound_bank);
}

extern "C" void* engine_open_media(const char* source, std::vector<Str>* names, Str* error, u32* movie_id) {
    if (!source || !names || !error) return nullptr;
    error->clear();
    try {
        auto catalog = std::make_unique<MediaCatalog>();
        const auto opened = catalog->disc.open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *names = catalog->index();
        if (movie_id) {
            const auto& tracks = catalog->tracks;
            const auto path = opening_movie(catalog->disc);
            const auto movie = std::ranges::find_if(
                tracks, [&](const Track& track) { return track.kind == TrackKind::Movie && track.path == path; });
            *movie_id = movie == tracks.end() ? 0u : static_cast<u32>(movie - tracks.begin()) + 1u;
        }
        return catalog.release();
    } catch (const std::exception& e) {
        *error = e.what();
        return nullptr;
    }
}

extern "C" void engine_close_media(void* catalog) {
    delete static_cast<MediaCatalog*>(catalog);
}

extern "C" bool engine_select_media(void* catalog, u32 id, AudioClip* clip,
                                    std::vector<engine::sim::RenderImage>* frames, f32* fps, bool* loop, Str* error) {
    if (!catalog || !clip || !frames || !fps || !loop || !error) return false;
    error->clear();
    try {
        const auto& library = *static_cast<const MediaCatalog*>(catalog);
        if (id == 0 || id > library.tracks.size()) throw std::runtime_error("invalid media selection");
        const auto& track = library.tracks[id - 1];
        std::vector<engine::sim::RenderImage> decoded;
        f32 rate = 0;
        *clip = library.decode(track, decoded, rate);
        *frames = std::move(decoded);
        *fps = rate;
        *loop = track.kind == TrackKind::Music;
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

} // namespace bof3::legacy
