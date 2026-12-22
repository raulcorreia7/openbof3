#pragma once

#include <bof3/content/retail/cues.hpp>
#include <bof3/content/retail/sep.hpp>
#include <bof3/content/retail/vab.hpp>
#include <bof3/types.hpp>

#include "catalog.hpp"
#include "streams.hpp"

#include <array>
#include <vector>

namespace bof3::importer::sound {

using audio::AudioClip;
using bof3::retail::AdpcmFrame;
using bof3::retail::Cue;
using bof3::retail::EmiArchive;
using bof3::retail::Sequence;
using bof3::retail::VabHeader;
using bof3::retail::VabTone;

constexpr u32 kRate = 48000u;
constexpr f32 kSpuRate = 44100.0f;
constexpr usize kVabProgramCount = 128u;
constexpr f32 kMidiNorm = 127.0f;
constexpr f32 kSemitonesPerOctave = 12.0f;
constexpr f32 kToneShiftDivisor = 128.0f;

struct Sample {
    std::vector<f32> pcm;
    usize loop = 0;
    bool repeats = false;
};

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
    std::array<ProgramToneLayout, kVabProgramCount> program_offsets{};

    Bank(const EmiArchive& archive, u32 address);
    [[nodiscard]] Span<const VabTone> program_tones(usize program_index) const noexcept;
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

    void process(MutSpan<f32> output, Span<const f32> send_bus) noexcept;
};

void play_note(std::vector<Voice>& voices, const Bank& bank, Channel controls, u8 channel, u8 key, u8 velocity);
bool mix_voice(Voice& voice, MutSpan<f32> output, const Channel& controls, MutSpan<f32> reverb_bus = {});
void index_archive(const DiscSource& disc, StrView path, std::vector<Track>& tracks);
bool has_notes(const Sequence& song);
AudioClip render_music(const DiscSource& disc, StrView path, u32 index);
AudioClip render_effect(const Sample& sample);
AudioClip render_cue(const Bank& bank, const Cue& cue);

} // namespace bof3::importer::sound
