#include "sound_internal.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::assets::import::sound {
namespace {

constexpr f32 kMidiPanCenter = 64.0f;
constexpr f32 kCcSmoothAlpha = 1.0f / 240.0f;
constexpr f32 kMinReverbSend = 1e-5f;
constexpr f32 kDenormalCutoff = 1e-15f;
constexpr f32 kSpuBaseStepScale = 32768.0f;
constexpr i32 kSpuBaseShift = 11;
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
constexpr u8 kVabToneReverbMode = 4u;
// Retail SPU Room reverb depth (SsUtSetReverbDepth(0x28, 0x28) normalized against 0x7F).
constexpr f32 kRetailRoomReverbFloor = 40.0f / kMidiNorm;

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
    const f32 cc_rev = static_cast<f32>(controls.reverb) / kMidiNorm;
    target_rev =
        (cc_rev > 0.0f) ? cc_rev : (voice.reverb_send >= kRetailRoomReverbFloor ? kRetailRoomReverbFloor : 0.0f);
}

} // namespace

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
    // Wet-return sub-bass mud trim (attenuates low-end build-up while keeping dry bass focused).
    constexpr f32 kWetLowCut = 0.24f;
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
        const f32 clean_l = delayed_l - lp_l * kWetLowCut;
        const f32 clean_r = delayed_r - lp_r * kWetLowCut;
        output[i] += clean_l * kWet + early_l * kEarlyGain + mid_r * kMidGain;
        output[i + 1u] += clean_r * kWet + early_r * kEarlyGain + mid_l * kMidGain;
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
    const f32 cc_rev = static_cast<f32>(controls.reverb) / kMidiNorm;
    v.reverb_send = (cc_rev > 0.0f) ? cc_rev : (tone.mode == kVabToneReverbMode ? kRetailRoomReverbFloor : 0.0f);
    v.release_step = SpuReleaseStep(tone.adsr2);
    v.release_exp = ((tone.adsr2 >> kSpuReleaseExpBit) & 1u) != 0u;
    v.dynamic_cc = true;
    return v;
}

[[nodiscard]] inline bool WrapCursor(f64& cursor, f64 length, f64 loop, f64 loop_len, bool repeats) noexcept {
    if (cursor < length) return true;
    if (!repeats || loop_len <= 0.0) return false;
    const f64 over = cursor - length;
    cursor = loop + (over < loop_len ? over : std::fmod(over, loop_len));
    return true;
}

[[nodiscard]] inline usize SafeLinearFrames(f64 cursor, f64 safe_limit, f64 pitch, usize rem) noexcept {
    if (rem == 0u || pitch <= 0.0 || cursor >= safe_limit) return 0u;
    usize count = std::min(rem, static_cast<usize>((safe_limit - cursor) / pitch));
    if (count > 0u && cursor + static_cast<f64>(count - 1u) * pitch >= safe_limit) --count;
    return count;
}

template <bool kDynamicCc, bool kWriteReverb>
inline void WriteMixedSample(f32 a, f32 b, f64 cursor, usize index, f32 env, f32& left, f32& right, f32& rev_send,
                             f32 target_l, f32 target_r, f32 target_rev, f32* out, f32* rev, usize i) noexcept {
    if constexpr (kDynamicCc) {
        left += (target_l - left) * kCcSmoothAlpha;
        right += (target_r - right) * kCcSmoothAlpha;
        rev_send += (target_rev - rev_send) * kCcSmoothAlpha;
    }
    const f32 frac = static_cast<f32>(cursor - static_cast<f64>(index));
    const f32 value = (a + (b - a) * frac) * env;
    const f32 sample_l = value * left;
    const f32 sample_r = value * right;
    out[i] += sample_l;
    out[i + 1u] += sample_r;
    if constexpr (kWriteReverb) {
        if (rev_send > kMinReverbSend) {
            rev[i] += sample_l * rev_send;
            rev[i + 1u] += sample_r * rev_send;
        }
    }
}

struct MixState {
    const f32* pcm = nullptr;
    usize pcm_size = 0u;
    f64 length = 0.0;
    f64 loop = 0.0;
    f64 loop_len = 0.0;
    f64 safe_limit = 0.0;
    f64 pitch = 0.0;
    f64 cursor = 0.0;
    f32 left = 0.0f;
    f32 right = 0.0f;
    f32 rev_send = 0.0f;
    f32 env = 1.0f;
    f32 target_l = 0.0f;
    f32 target_r = 0.0f;
    f32 target_rev = 0.0f;
    f32* out = nullptr;
    f32* rev = nullptr;
    bool repeats = false;
};

[[nodiscard]] MixState InitMixState(const Voice& voice, const Sample& sample, f64 pitch, f32 target_l, f32 target_r,
                                    f32 target_rev, MutSpan<f32> output, MutSpan<f32> reverb_bus) noexcept {
    const usize pcm_size = sample.pcm.size();
    const f64 length = static_cast<f64>(pcm_size);
    const f64 loop = static_cast<f64>(sample.loop);
    return MixState{
        .pcm = sample.pcm.data(),
        .pcm_size = pcm_size,
        .length = length,
        .loop = loop,
        .loop_len = length - loop,
        .safe_limit = length - 1.0,
        .pitch = pitch,
        .cursor = voice.cursor,
        .left = voice.left,
        .right = voice.right,
        .rev_send = voice.reverb_send,
        .env = voice.env,
        .target_l = target_l,
        .target_r = target_r,
        .target_rev = target_rev,
        .out = output.data(),
        .rev = reverb_bus.data(),
        .repeats = sample.repeats,
    };
}

void StoreMixState(Voice& voice, const MixState& st) noexcept {
    voice.cursor = st.cursor;
    voice.left = st.left;
    voice.right = st.right;
    voice.reverb_send = st.rev_send;
    voice.env = st.env;
}

template <bool kDynamicCc, bool kWriteReverb> void MixFlatSpan(MixState& st, usize start_i, usize frames) noexcept {
    f64 cursor = st.cursor;
    f32 left = st.left;
    f32 right = st.right;
    f32 rev_send = st.rev_send;
    const f32 env_l = st.env * left;
    const f32 env_r = st.env * right;
    const f32 env = st.env;
    const f32* const pcm = st.pcm;
    f32* const out = st.out;
    f32* const rev = st.rev;
    for (usize f = 0u; f < frames; ++f) {
        const auto index = static_cast<usize>(cursor);
        const f32 a = pcm[index];
        const f32 b = pcm[index + 1u];
        const usize i = start_i + f * 2u;
        if constexpr (!kDynamicCc) {
            const f32 frac = static_cast<f32>(cursor - static_cast<f64>(index));
            const f32 interp = a + (b - a) * frac;
            const f32 sample_l = interp * env_l;
            const f32 sample_r = interp * env_r;
            out[i] += sample_l;
            out[i + 1u] += sample_r;
            if constexpr (kWriteReverb) {
                rev[i] += sample_l * rev_send;
                rev[i + 1u] += sample_r * rev_send;
            }
        } else {
            WriteMixedSample<true, kWriteReverb>(a, b, cursor, index, env, left, right, rev_send, st.target_l,
                                                 st.target_r, st.target_rev, out, rev, i);
        }
        cursor += st.pitch;
    }
    st.cursor = cursor;
    st.left = left;
    st.right = right;
    st.rev_send = rev_send;
}

template <bool kDynamicCc, bool kWriteReverb>
bool MixAdsrSpan(MixState& st, AdsrState& adsr, bool releasing, usize start_i, usize frames) noexcept {
    f64 cursor = st.cursor;
    f32 left = st.left;
    f32 right = st.right;
    f32 rev_send = st.rev_send;
    AdsrState local_adsr = adsr;
    if (releasing && local_adsr.stage != AdsrStage::Release && local_adsr.stage != AdsrStage::Done) {
        local_adsr.stage = AdsrStage::Release;
    }
    const f32* const pcm = st.pcm;
    f32* const out = st.out;
    f32* const rev = st.rev;
    bool alive = true;
    const f32 sustain_keep = std::max(0.0f, 1.0f - local_adsr.sustain_step);
    const f32 release_mul = std::max(0.0f, 1.0f - local_adsr.release_step);
    for (usize f = 0u; f < frames; ++f) {
        if (local_adsr.stage == AdsrStage::Sustain) {
            if (!local_adsr.sustain_dec) {
                local_adsr.level = StepIncrease(local_adsr.level, local_adsr.sustain_step, local_adsr.sustain_exp);
            } else if (local_adsr.sustain_exp) {
                local_adsr.level *= sustain_keep;
            } else {
                local_adsr.level = std::max(0.0f, local_adsr.level - local_adsr.sustain_step);
            }
        } else if (local_adsr.stage == AdsrStage::Release) {
            local_adsr.level = local_adsr.release_exp ? local_adsr.level * release_mul
                                                      : std::max(0.0f, local_adsr.level - local_adsr.release_step);
            if (local_adsr.level < kMinVoiceEnv) {
                local_adsr.level = 0.0f;
                local_adsr.stage = AdsrStage::Done;
                alive = false;
                break;
            }
        } else {
            StepSpuAdsr(local_adsr, false);
            if (local_adsr.stage == AdsrStage::Done) {
                alive = false;
                break;
            }
        }
        const auto index = static_cast<usize>(cursor);
        WriteMixedSample<kDynamicCc, kWriteReverb>(pcm[index], pcm[index + 1u], cursor, index, local_adsr.level, left,
                                                   right, rev_send, st.target_l, st.target_r, st.target_rev, out, rev,
                                                   start_i + f * 2u);
        cursor += st.pitch;
    }
    adsr = local_adsr;
    st.cursor = cursor;
    st.left = left;
    st.right = right;
    st.rev_send = rev_send;
    st.env = local_adsr.level;
    return alive;
}

template <bool kDynamicCc, bool kWriteReverb>
bool MixVoiceAdsrImpl(Voice& voice, AdsrState& adsr, MixState& st, usize total_samples) noexcept {
    const bool releasing = voice.releasing;
    usize i = 0u;
    while (i < total_samples) {
        if (!WrapCursor(st.cursor, st.length, st.loop, st.loop_len, st.repeats)) return false;
        const usize rem_frames = (total_samples - i) / 2u;
        const usize safe = SafeLinearFrames(st.cursor, st.safe_limit, st.pitch, rem_frames);
        if (safe > 0u) {
            const bool flat_sustain = !releasing && adsr.stage == AdsrStage::Sustain && adsr.sustain_step == 0.0f;
            if (flat_sustain) {
                st.env = adsr.level;
                MixFlatSpan<kDynamicCc, kWriteReverb>(st, i, safe);
            } else if (!MixAdsrSpan<kDynamicCc, kWriteReverb>(st, adsr, releasing, i, safe)) {
                return false;
            }
            i += safe * 2u;
            continue;
        }
        StepSpuAdsr(adsr, releasing);
        if (adsr.stage == AdsrStage::Done) return false;
        st.env = adsr.level;
        const auto index = static_cast<usize>(st.cursor);
        const f32 a = st.pcm[index];
        const f32 b = (index + 1u < st.pcm_size) ? st.pcm[index + 1u] : a;
        WriteMixedSample<kDynamicCc, kWriteReverb>(a, b, st.cursor, index, st.env, st.left, st.right, st.rev_send,
                                                   st.target_l, st.target_r, st.target_rev, st.out, st.rev, i);
        st.cursor += st.pitch;
        i += 2u;
    }
    return true;
}

template <bool kDynamicCc, bool kWriteReverb>
bool MixVoiceImpl(Voice& voice, MixState& st, usize total_samples) noexcept {
    const bool releasing = voice.releasing;
    usize i = 0u;
    while (i < total_samples) {
        if (!WrapCursor(st.cursor, st.length, st.loop, st.loop_len, st.repeats)) return false;
        const usize rem_frames = (total_samples - i) / 2u;
        if (!releasing) {
            const usize safe = SafeLinearFrames(st.cursor, st.safe_limit, st.pitch, rem_frames);
            if (safe > 0u) {
                MixFlatSpan<kDynamicCc, kWriteReverb>(st, i, safe);
                i += safe * 2u;
                continue;
            }
        }
        const auto index = static_cast<usize>(st.cursor);
        const f32 a = st.pcm[index];
        const f32 b = (index + 1u < st.pcm_size) ? st.pcm[index + 1u] : a;
        WriteMixedSample<kDynamicCc, kWriteReverb>(a, b, st.cursor, index, st.env, st.left, st.right, st.rev_send,
                                                   st.target_l, st.target_r, st.target_rev, st.out, st.rev, i);
        st.cursor += st.pitch;
        i += 2u;
        if (!releasing) continue;
        st.env = StepDecrease(st.env, voice.release_step, voice.release_exp);
        if (st.env < kMinVoiceEnv) return false;
    }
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
    f32 target_l = 0.0f;
    f32 target_r = 0.0f;
    f32 target_rev = 0.0f;
    UpdateVoiceTargets(voice, controls, target_l, target_r, target_rev);
    const bool dynamic_cc =
        voice.dynamic_cc && (voice.left != target_l || voice.right != target_r || voice.reverb_send != target_rev);
    const bool write_reverb =
        (reverb_bus.size() == output.size()) && (dynamic_cc || voice.reverb_send > kMinReverbSend);
    MixState st = InitMixState(voice, sample, pitch, target_l, target_r, target_rev, output, reverb_bus);
    bool alive = false;
    if (dynamic_cc) {
        alive = write_reverb ? MixVoiceAdsrImpl<true, true>(voice, adsr, st, output.size())
                             : MixVoiceAdsrImpl<true, false>(voice, adsr, st, output.size());
    } else {
        alive = write_reverb ? MixVoiceAdsrImpl<false, true>(voice, adsr, st, output.size())
                             : MixVoiceAdsrImpl<false, false>(voice, adsr, st, output.size());
    }
    StoreMixState(voice, st);
    return alive;
}

// Mix a run between two sequence events, smoothing live CC 7/10/91 sweeps and preserving waveform loop points.
bool MixVoice(Voice& voice, MutSpan<f32> output, const Channel& controls, MutSpan<f32> reverb_bus) {
    const auto& sample = *voice.sample;
    const f64 pitch = voice.pitch * std::exp2(controls.bend / kSemitonesPerOctave);
    f32 target_l = 0.0f;
    f32 target_r = 0.0f;
    f32 target_rev = 0.0f;
    UpdateVoiceTargets(voice, controls, target_l, target_r, target_rev);
    const bool dynamic_cc =
        voice.dynamic_cc && (voice.left != target_l || voice.right != target_r || voice.reverb_send != target_rev);
    const bool write_reverb =
        (reverb_bus.size() == output.size()) && (dynamic_cc || voice.reverb_send > kMinReverbSend);
    MixState st = InitMixState(voice, sample, pitch, target_l, target_r, target_rev, output, reverb_bus);
    bool alive = false;
    if (dynamic_cc) {
        alive = write_reverb ? MixVoiceImpl<true, true>(voice, st, output.size())
                             : MixVoiceImpl<true, false>(voice, st, output.size());
    } else {
        alive = write_reverb ? MixVoiceImpl<false, true>(voice, st, output.size())
                             : MixVoiceImpl<false, false>(voice, st, output.size());
    }
    StoreMixState(voice, st);
    return alive;
}

} // namespace bof3::assets::import::sound
