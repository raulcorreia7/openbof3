#include "sound_internal.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::importer::sound {
namespace {

constexpr f32 kMidiPanCenter = 64.0f;
constexpr f32 kCcSmoothAlpha = 1.0f / 240.0f;
constexpr f32 kMinReverbSend = 1e-5f;
constexpr f32 kMinVoiceEnv = 1e-4f;
constexpr f32 kDenormalCutoff = 1e-15f;

f32 SpuReleaseStep(u16 adsr2) noexcept {
    // Low 5 bits encode SPU release shift Rr (0..31); baseline -8/32768 per 44.1 kHz tick at Rr=11.
    constexpr i32 kBaseShift = 11;
    constexpr f32 kBaseStep = 8.0f / 32768.0f;
    constexpr f32 kMinStep = 1.0f / (6.0f * static_cast<f32>(kRate));
    const i32 rr = static_cast<i32>(adsr2 & 0x1Fu);
    const f32 step_44k = kBaseStep * std::exp2(static_cast<f32>(kBaseShift - rr));
    return std::clamp(step_44k * (kSpuRate / static_cast<f32>(kRate)), kMinStep, 1.0f);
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

} // namespace

void SeqReverb::Process(MutSpan<f32> output, Span<const f32> send_bus) noexcept {
    constexpr f32 kWet = 0.35f;
    constexpr f32 kFeedback = 0.50f;
    constexpr f32 kDamp = 0.30f;
    for (usize i = 0; i < output.size(); i += 2u) {
        const usize idx = cursor;
        const f32 delayed_l = delay_l[(idx + kBufFrames - kDelayL) & kMask];
        const f32 delayed_r = delay_r[(idx + kBufFrames - kDelayR) & kMask];
        lp_l = delayed_l * (1.0f - kDamp) + lp_l * kDamp;
        lp_r = delayed_r * (1.0f - kDamp) + lp_r * kDamp;
        if (std::abs(lp_l) < kDenormalCutoff) lp_l = 0.0f;
        if (std::abs(lp_r) < kDenormalCutoff) lp_r = 0.0f;
        delay_l[idx] = send_bus[i] + lp_l * kFeedback;
        delay_r[idx] = send_bus[i + 1u] + lp_r * kFeedback;
        output[i] += delayed_l * kWet;
        output[i + 1u] += delayed_r * kWet;
        cursor = (idx + 1u) & kMask;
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
        const f32 semitones = static_cast<f32>(key - tone.center) + static_cast<f32>(tone.shift) / kToneShiftDivisor;
        const f32 pitch = (kSpuRate / static_cast<f32>(kRate)) * std::exp2(semitones / kSemitonesPerOctave);
        const f32 base_gain = (static_cast<f32>(velocity) / kMidiNorm) * (static_cast<f32>(tone.volume) / kMidiNorm) *
                              (static_cast<f32>(program.volume) / kMidiNorm);
        const f32 pan =
            std::clamp((static_cast<f32>(controls.pan + tone.pan) - kMidiPanCenter) / kMidiNorm, 0.0f, 1.0f);
        const f32 gain = base_gain * (static_cast<f32>(controls.volume) / kMidiNorm);
        const f32 reverb_send = static_cast<f32>(controls.reverb) / kMidiNorm;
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
        v.release_step = SpuReleaseStep(tone.adsr2);
        constexpr u16 kReleaseExpBitShift = 5u;
        v.release_exp = ((tone.adsr2 >> kReleaseExpBitShift) & 1u) != 0u;
        v.dynamic_cc = true;
        voices.push_back(v);
    }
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
        if (!voice.releasing) continue;
        voice.env =
            voice.release_exp ? voice.env * std::max(0.0f, 1.0f - voice.release_step) : voice.env - voice.release_step;
        if (voice.env < kMinVoiceEnv) return false;
    }
    return true;
}

} // namespace bof3::importer::sound
