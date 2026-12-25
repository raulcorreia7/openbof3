#include "sound_internal.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::assets::import::sound {
namespace {

constexpr f32 kMidiPanCenter = 64.0f;
constexpr f32 kCcSmoothAlpha = 1.0f / 240.0f;
constexpr f32 kMinReverbSend = 1e-5f;
constexpr f32 kMinVoiceEnv = 1e-4f;
constexpr f32 kDenormalCutoff = 1e-15f;
constexpr f32 kSpuBaseStepScale = 32768.0f;
constexpr i32 kSpuBaseShift = 11;
constexpr f32 kSpuExpAttackThreshold = 0.75f;
constexpr f32 kSpuExpAttackSlowdown = 0.25f;
constexpr u32 kSpuSustainLevelMask = 0x0fu;
constexpr f32 kSpuSustainLevelSteps = 16.0f;
constexpr u32 kSpuDecayShiftBits = 4u;
constexpr u32 kSpuDecayMask = 0x0fu;
constexpr u32 kSpuAttackShiftBits = 8u;
constexpr u32 kSpuRate7Mask = 0x7fu;
constexpr u32 kSpuRate7MaxHalted = 0x7fu;
constexpr u32 kSpuExpModeBit = 15u;
constexpr u32 kSpuReleaseMask = 0x1fu;
constexpr u32 kSpuReleaseExpBit = 5u;
constexpr u32 kSpuSustainRateShiftBits = 6u;
constexpr u32 kSpuSustainDecBit = 14u;
constexpr u32 kSpuRateStepMask = 3u;
constexpr u32 kSpuRateShiftBits = 2u;
constexpr f32 kSpuMinReleaseSeconds = 6.0f;

f32 SpuRateStep7(u32 rate7, bool decreasing) noexcept {
    if (rate7 >= kSpuRate7MaxHalted) return 0.0f;
    const i32 shift = static_cast<i32>(rate7 >> kSpuRateShiftBits);
    const f32 step_idx = static_cast<f32>(rate7 & kSpuRateStepMask);
    const f32 base = (decreasing ? 8.0f : 7.0f) - step_idx;
    const f32 step_44k = (base / kSpuBaseStepScale) * std::exp2(static_cast<f32>(kSpuBaseShift - shift));
    return std::clamp(step_44k * (kSpuRate / static_cast<f32>(kRate)), 0.0f, 1.0f);
}

f32 SpuShiftStep(u32 shift, f32 min_step) noexcept {
    constexpr f32 kBaseStep = 8.0f / kSpuBaseStepScale;
    const f32 step_44k = kBaseStep * std::exp2(static_cast<f32>(kSpuBaseShift - static_cast<i32>(shift)));
    return std::clamp(step_44k * (kSpuRate / static_cast<f32>(kRate)), min_step, 1.0f);
}

f32 SpuReleaseStep(u16 adsr2) noexcept {
    constexpr f32 kMinStep = 1.0f / (kSpuMinReleaseSeconds * static_cast<f32>(kRate));
    return SpuShiftStep(adsr2 & kSpuReleaseMask, kMinStep);
}

void UpdateVoiceTargets(const Voice& voice, const Channel& controls, f32& target_l, f32& target_r, f32& target_rev) {
    target_l = voice.left;
    target_r = voice.right;
    target_rev = voice.reverb_send;
    if (!voice.dynamic_cc) return;
    const f32 pan =
        std::clamp((static_cast<f32>(controls.pan) + voice.tone_pan - kMidiPanCenter) / kMidiNorm, 0.0f, 1.0f);
    const f32 gain = voice.base_gain * (static_cast<f32>(controls.volume) / kMidiNorm);
    target_l = gain * (1.0f - pan);
    target_r = gain * pan;
    target_rev = static_cast<f32>(controls.reverb) / kMidiNorm;
}

f32 StepDecrease(f32 level, f32 step, bool exponential) noexcept {
    return exponential ? level * std::max(0.0f, 1.0f - step) : std::max(0.0f, level - step);
}

f32 StepIncrease(f32 level, f32 step, bool exponential) noexcept {
    const f32 delta = (exponential && level > kSpuExpAttackThreshold) ? (step * kSpuExpAttackSlowdown) : step;
    return std::min(1.0f, level + delta);
}

} // namespace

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

// Decodes all 4 PS1 SPU ADSR stages from VabTone::adsr1 and VabTone::adsr2.
AdsrState DecodeSpuAdsr(u16 adsr1, u16 adsr2) noexcept {
    AdsrState st{};
    st.sustain_level = static_cast<f32>((adsr1 & kSpuSustainLevelMask) + 1u) / kSpuSustainLevelSteps;
    st.decay_step = SpuShiftStep((adsr1 >> kSpuDecayShiftBits) & kSpuDecayMask, 0.0f);
    st.attack_step = SpuRateStep7((adsr1 >> kSpuAttackShiftBits) & kSpuRate7Mask, false);
    st.attack_exp = ((adsr1 >> kSpuExpModeBit) & 1u) != 0u;
    st.release_step = SpuReleaseStep(adsr2);
    st.release_exp = ((adsr2 >> kSpuReleaseExpBit) & 1u) != 0u;
    st.sustain_dec = ((adsr2 >> kSpuSustainDecBit) & 1u) != 0u;
    st.sustain_step = SpuRateStep7((adsr2 >> kSpuSustainRateShiftBits) & kSpuRate7Mask, st.sustain_dec);
    st.sustain_exp = ((adsr2 >> kSpuExpModeBit) & 1u) != 0u;
    return st;
}

void StepSpuAdsr(AdsrState& st, bool releasing) noexcept {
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

void SeqReverb::Process(MutSpan<f32> output, Span<const f32> send_bus) noexcept {
    constexpr usize kEarlyL = 397u;
    constexpr usize kEarlyR = 541u;
    constexpr usize kMidL = 1103u;
    constexpr usize kMidR = 1291u;
    constexpr f32 kEarlyGain = 0.14f;
    constexpr f32 kMidGain = 0.10f;
    constexpr f32 kWet = 0.35f;
    constexpr f32 kFeedback = 0.42f;
    constexpr f32 kCrossFeedback = 0.14f;
    constexpr f32 kDamp = 0.32f;
    for (usize i = 0; i < output.size(); i += 2u) {
        const usize idx = cursor;
        const f32 early_l = delay_l[(idx + kBufFrames - kEarlyL) & kMask];
        const f32 early_r = delay_r[(idx + kBufFrames - kEarlyR) & kMask];
        const f32 mid_l = delay_l[(idx + kBufFrames - kMidL) & kMask];
        const f32 mid_r = delay_r[(idx + kBufFrames - kMidR) & kMask];
        const f32 delayed_l = delay_l[(idx + kBufFrames - kDelayL) & kMask];
        const f32 delayed_r = delay_r[(idx + kBufFrames - kDelayR) & kMask];
        lp_l = delayed_l * (1.0f - kDamp) + lp_l * kDamp;
        lp_r = delayed_r * (1.0f - kDamp) + lp_r * kDamp;
        if (std::abs(lp_l) < kDenormalCutoff) lp_l = 0.0f;
        if (std::abs(lp_r) < kDenormalCutoff) lp_r = 0.0f;
        delay_l[idx] = send_bus[i] + lp_l * kFeedback + lp_r * kCrossFeedback;
        delay_r[idx] = send_bus[i + 1u] + lp_r * kFeedback + lp_l * kCrossFeedback;
        output[i] += delayed_l * kWet + early_l * kEarlyGain + mid_r * kMidGain;
        output[i + 1u] += delayed_r * kWet + early_r * kEarlyGain + mid_l * kMidGain;
        cursor = (idx + 1u) & kMask;
    }
}

namespace {

Voice BuildNoteVoice(const Sample& sample, const VabTone& tone, const bof3::assets::formats::VabProgram& program,
                     Channel controls, u8 channel, u8 key, u8 velocity) noexcept {
    const f32 semitones = static_cast<f32>(key - tone.center) + static_cast<f32>(tone.shift) / kToneShiftDivisor;
    const f32 pitch = (kSpuRate / static_cast<f32>(kRate)) * std::exp2(semitones / kSemitonesPerOctave);
    const f32 base_gain = (static_cast<f32>(velocity) / kMidiNorm) * (static_cast<f32>(tone.volume) / kMidiNorm) *
                          (static_cast<f32>(program.volume) / kMidiNorm);
    const f32 pan = std::clamp((static_cast<f32>(controls.pan + tone.pan) - kMidiPanCenter) / kMidiNorm, 0.0f, 1.0f);
    const f32 gain = base_gain * (static_cast<f32>(controls.volume) / kMidiNorm);
    Voice v{};
    v.sample = &sample;
    v.channel = channel;
    v.key = key;
    v.pitch = pitch;
    v.base_gain = base_gain;
    v.tone_pan = static_cast<f32>(tone.pan);
    v.left = gain * (1.0f - pan);
    v.right = gain * pan;
    v.reverb_send = static_cast<f32>(controls.reverb) / kMidiNorm;
    v.release_step = SpuReleaseStep(tone.adsr2);
    v.release_exp = ((tone.adsr2 >> kSpuReleaseExpBit) & 1u) != 0u;
    v.dynamic_cc = true;
    return v;
}

bool EmitVoiceSample(Voice& voice, const Sample& sample, f64 pitch, f64 length, f64 loop, f32 target_l, f32 target_r,
                     f32 target_rev, MutSpan<f32> output, usize i, MutSpan<f32> reverb_bus, bool write_reverb) {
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
    const f32 b = index + 1u < sample.pcm.size() ? sample.pcm[index + 1u] : a;
    const f32 value = std::lerp(a, b, static_cast<f32>(voice.cursor - static_cast<f64>(index))) * voice.env;
    const f32 sample_l = value * voice.left;
    const f32 sample_r = value * voice.right;
    output[i] += sample_l;
    output[i + 1u] += sample_r;
    if (write_reverb && voice.reverb_send > kMinReverbSend) {
        reverb_bus[i] += sample_l * voice.reverb_send;
        reverb_bus[i + 1u] += sample_r * voice.reverb_send;
    }
    voice.cursor += pitch;
    return true;
}

} // namespace

void PlayNoteAdsr(std::vector<Voice>& voices, std::vector<AdsrState>& envelopes, const Bank& bank, Channel controls,
                  u8 channel, u8 key, u8 velocity) {
    if (controls.program >= bank.header.programs.size()) return;
    const auto tones = bank.ProgramTones(controls.program);
    if (tones.empty()) return;
    const auto& program = bank.header.programs[controls.program];
    for (const auto& tone : tones) {
        if (key < tone.low || key > tone.high || tone.sample >= bank.samples.size()) continue;
        const auto& sample = bank.samples[tone.sample];
        if (sample.pcm.empty()) continue;
        voices.push_back(BuildNoteVoice(sample, tone, program, controls, channel, key, velocity));
        envelopes.push_back(DecodeSpuAdsr(tone.adsr1, tone.adsr2));
    }
}

void PlayNote(std::vector<Voice>& voices, const Bank& bank, Channel controls, u8 channel, u8 key, u8 velocity) {
    if (controls.program >= bank.header.programs.size()) return;
    const auto tones = bank.ProgramTones(controls.program);
    if (tones.empty()) return;
    const auto& program = bank.header.programs[controls.program];
    for (const auto& tone : tones) {
        if (key < tone.low || key > tone.high || tone.sample >= bank.samples.size()) continue;
        const auto& sample = bank.samples[tone.sample];
        if (sample.pcm.empty()) continue;
        voices.push_back(BuildNoteVoice(sample, tone, program, controls, channel, key, velocity));
    }
}

bool MixVoiceAdsr(Voice& voice, AdsrState& adsr, MutSpan<f32> output, const Channel& controls,
                  MutSpan<f32> reverb_bus) {
    const auto& sample = *voice.sample;
    const f64 pitch = voice.pitch * std::exp2(controls.bend / kSemitonesPerOctave);
    const auto length = static_cast<f64>(sample.pcm.size());
    const auto loop = static_cast<f64>(sample.loop);
    f32 target_l = 0.0f;
    f32 target_r = 0.0f;
    f32 target_rev = 0.0f;
    UpdateVoiceTargets(voice, controls, target_l, target_r, target_rev);
    const bool write_reverb = reverb_bus.size() == output.size();
    for (usize i = 0; i < output.size(); i += 2u) {
        StepSpuAdsr(adsr, voice.releasing);
        if (adsr.stage == AdsrStage::Done) return false;
        voice.env = adsr.level;
        if (!EmitVoiceSample(voice, sample, pitch, length, loop, target_l, target_r, target_rev, output, i, reverb_bus,
                             write_reverb)) {
            return false;
        }
    }
    return true;
}

// Mix a run between two sequence events, smoothing live CC 7/10/91 sweeps and preserving waveform loop points.
bool MixVoice(Voice& voice, MutSpan<f32> output, const Channel& controls, MutSpan<f32> reverb_bus) {
    const auto& sample = *voice.sample;
    const f64 pitch = voice.pitch * std::exp2(controls.bend / kSemitonesPerOctave);
    const auto length = static_cast<f64>(sample.pcm.size());
    const auto loop = static_cast<f64>(sample.loop);
    f32 target_l = 0.0f;
    f32 target_r = 0.0f;
    f32 target_rev = 0.0f;
    UpdateVoiceTargets(voice, controls, target_l, target_r, target_rev);
    const bool write_reverb = reverb_bus.size() == output.size();
    for (usize i = 0; i < output.size(); i += 2u) {
        if (!EmitVoiceSample(voice, sample, pitch, length, loop, target_l, target_r, target_rev, output, i, reverb_bus,
                             write_reverb)) {
            return false;
        }
        if (!voice.releasing) continue;
        voice.env = StepDecrease(voice.env, voice.release_step, voice.release_exp);
        if (voice.env < kMinVoiceEnv) return false;
    }
    return true;
}

} // namespace bof3::assets::import::sound
