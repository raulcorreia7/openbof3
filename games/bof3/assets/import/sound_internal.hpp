#pragma once

#include <bof3/assets/formats/cues.hpp>
#include <bof3/assets/formats/sep.hpp>
#include <bof3/assets/formats/vab.hpp>
#include <bof3/assets/schema/types.hpp>

#include "catalog.hpp"
#include "streams.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace bof3::assets::import::sound {

using bof3::assets::formats::AdpcmFrame;
using bof3::assets::formats::Cue;
using bof3::assets::formats::EmiArchive;
using bof3::assets::formats::Sequence;
using bof3::assets::formats::VabHeader;
using bof3::assets::formats::VabTone;
using core::AudioClip;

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
    [[nodiscard]] Span<const VabTone> ProgramTones(usize program_index) const noexcept;
};

constexpr u8 kDefaultChannelVolume = 127u;
constexpr u8 kDefaultChannelPan = 64u;
constexpr f32 kDefaultTonePan = 64.0f;
constexpr f32 kDefaultReleaseStep = 0.01f;
constexpr f32 kMinVoiceEnv = 1e-4f;
constexpr f32 kSpuExpAttackThreshold = 0.75f;
constexpr f32 kSpuExpAttackSlowdown = 0.25f;

enum class AdsrStage : u8 {
    Attack = 0u,
    Decay,
    Sustain,
    Release,
    Done,
};

struct AdsrState {
    AdsrStage stage = AdsrStage::Attack;
    f32 level = 0.0f;
    f32 attack_step = 1.0f;
    bool attack_exp = false;
    f32 decay_step = 0.0f;
    f32 sustain_level = 1.0f;
    f32 sustain_step = 0.0f;
    bool sustain_dec = false;
    bool sustain_exp = false;
    f32 release_step = kDefaultReleaseStep;
    bool release_exp = false;
};

[[nodiscard]] static inline f32 StepDecrease(f32 level, f32 step, bool exponential) noexcept {
    return exponential ? level * std::max(0.0f, 1.0f - step) : std::max(0.0f, level - step);
}

[[nodiscard]] static inline f32 StepIncrease(f32 level, f32 step, bool exponential) noexcept {
    const f32 delta = (exponential && level > kSpuExpAttackThreshold) ? (step * kSpuExpAttackSlowdown) : step;
    return std::min(1.0f, level + delta);
}

static inline void StepSpuAdsr(AdsrState& st, bool releasing) noexcept {
    if (releasing && st.stage != AdsrStage::Release && st.stage != AdsrStage::Done) {
        st.stage = AdsrStage::Release;
    }
    switch (st.stage) {
    case AdsrStage::Attack:
        st.level = StepIncrease(st.level, st.attack_step, st.attack_exp);
        if (st.level >= 1.0f) st.stage = AdsrStage::Decay;
        break;
    case AdsrStage::Decay:
        st.level = StepDecrease(st.level, st.decay_step, true);
        if (st.level <= st.sustain_level) {
            st.level = st.sustain_level;
            st.stage = AdsrStage::Sustain;
        }
        break;
    case AdsrStage::Sustain:
        st.level = st.sustain_dec ? StepDecrease(st.level, st.sustain_step, st.sustain_exp)
                                  : StepIncrease(st.level, st.sustain_step, st.sustain_exp);
        break;
    case AdsrStage::Release:
        st.level = StepDecrease(st.level, st.release_step, st.release_exp);
        if (st.level < kMinVoiceEnv) {
            st.level = 0.0f;
            st.stage = AdsrStage::Done;
        }
        break;
    case AdsrStage::Done:
        st.level = 0.0f;
        break;
    }
}

struct Channel {
    u8 program = 0;
    u8 volume = kDefaultChannelVolume;
    u8 pan = kDefaultChannelPan;
    u8 reverb = 0;
    f32 bend = 0.0f;
};

struct Voice {
    const Sample* sample = nullptr;
    u8 channel = 0;
    u8 key = 0;
    f32 pitch = 1.0f;
    f32 base_gain = 1.0f;
    f32 tone_pan = kDefaultTonePan;
    f32 left = 1.0f;
    f32 right = 1.0f;
    f32 reverb_send = 0.0f;
    f64 cursor = 0.0;
    f32 env = 1.0f;
    f32 release_step = kDefaultReleaseStep;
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

    void Process(MutSpan<f32> output, Span<const f32> send_bus) noexcept;
};

AdsrState DecodeSpuAdsr(u16 adsr1, u16 adsr2) noexcept;
void PlayNoteAdsr(std::vector<Voice>& voices, std::vector<AdsrState>& envelopes, const Bank& bank, Channel controls,
                  u8 channel, u8 key, u8 velocity);
bool MixVoiceAdsr(Voice& voice, AdsrState& adsr, MutSpan<f32> output, const Channel& controls,
                  MutSpan<f32> reverb_bus = {});
void PlayNote(std::vector<Voice>& voices, const Bank& bank, Channel controls, u8 channel, u8 key, u8 velocity);
bool MixVoice(Voice& voice, MutSpan<f32> output, const Channel& controls, MutSpan<f32> reverb_bus = {});
void IndexArchive(const DiscSource& disc, StrView path, std::vector<Track>& tracks);
bool HasNotes(const Sequence& song);
AudioClip RenderMusic(const DiscSource& disc, StrView path, u32 index);
AudioClip RenderEffect(const Sample& sample);
AudioClip RenderCue(const Bank& bank, const Cue& cue);

} // namespace bof3::assets::import::sound
