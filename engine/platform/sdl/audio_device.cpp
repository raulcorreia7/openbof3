#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <platform/audio_device.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_audio.h>
  #include <SDL3/SDL_init.h>
#endif

namespace platform {

namespace {

constexpr f32 kDbLogScale = 20.0f;
constexpr f32 kDbPowBase = 10.0f;
constexpr f32 kMsPerSec = 1000.0f;
constexpr f32 kMinLinearLevel = 1e-6f;
constexpr f32 kFloorDb = -120.0f;
constexpr f32 kMinAttackReleaseMs = 0.1f;
constexpr f32 kMinRatio = 1.0f;
constexpr f32 kKneeQuarter = 0.25f;
constexpr u32 kFloatExponentMask = 0x7F800000u;

[[nodiscard]] f32 FlushDenormal(f32 value) noexcept {
    return (std::bit_cast<u32>(value) & kFloatExponentMask) == 0u ? 0.0f : value;
}

[[nodiscard]] f32 DbToLinear(f32 db) noexcept {
    return std::pow(kDbPowBase, db / kDbLogScale);
}

[[nodiscard]] f32 LinearToDb(f32 linear) noexcept {
    return linear > kMinLinearLevel ? kDbLogScale * std::log10(linear) : kFloorDb;
}

[[nodiscard]] f32 TimeConstantCoeff(f32 time_ms, u32 sample_rate) noexcept {
    if (sample_rate == 0u) return 0.0f;
    const f32 clamped_ms = std::max(time_ms, kMinAttackReleaseMs);
    const f32 samples = (clamped_ms / kMsPerSec) * static_cast<f32>(sample_rate);
    return std::exp(-1.0f / std::max(samples, 1.0f));
}

} // namespace

DynamicRangeCompressor::DynamicRangeCompressor(u32 sample_rate, DrcConfig config) noexcept {
    Configure(sample_rate, config);
}

void DynamicRangeCompressor::Configure(u32 sample_rate, DrcConfig config) noexcept {
    m_sample_rate = std::max<u32>(sample_rate, 1u);
    m_config = config;
    m_config.ratio = std::max(m_config.ratio, kMinRatio);
    m_config.knee_db = std::max(m_config.knee_db, 0.0f);
    m_attack_coeff = TimeConstantCoeff(m_config.attack_ms, m_sample_rate);
    m_release_coeff = TimeConstantCoeff(m_config.release_ms, m_sample_rate);
    m_makeup_linear = DbToLinear(m_config.makeup_gain_db);
}

void DynamicRangeCompressor::Reset() noexcept {
    m_env_db = kFloorDb;
    m_current_gain = 1.0f;
}

void DynamicRangeCompressor::ProcessInPlace(f32* interleaved, u32 frames, u32 channels) noexcept {
    if (!m_config.enabled || interleaved == nullptr || frames == 0u || channels == 0u) return;

    const f32 thresh = m_config.threshold_db;
    const f32 half_knee = m_config.knee_db * 0.5f;
    const f32 inv_ratio_delta = 1.0f - (1.0f / m_config.ratio);

    for (u32 f = 0u; f < frames; ++f) {
        const usize base = static_cast<usize>(f) * channels;
        f32 peak = 0.0f;
        for (u32 c = 0u; c < channels; ++c) {
            peak = std::max(peak, std::abs(interleaved[base + c]));
        }
        const f32 in_db = LinearToDb(peak);
        const f32 coeff = (in_db > m_env_db) ? m_attack_coeff : m_release_coeff;
        m_env_db = FlushDenormal(coeff * m_env_db + (1.0f - coeff) * in_db);

        f32 gain_reduction_db = 0.0f;
        const f32 overshoot = m_env_db - thresh;
        if (m_config.knee_db > 0.0f && overshoot > -half_knee && overshoot < half_knee) {
            const f32 x = overshoot + half_knee;
            gain_reduction_db = inv_ratio_delta * (x * x) * (kKneeQuarter / half_knee);
        } else if (overshoot > 0.0f) {
            gain_reduction_db = inv_ratio_delta * overshoot;
        }

        const f32 gain = DbToLinear(-gain_reduction_db) * m_makeup_linear;
        m_current_gain = gain;
        for (u32 c = 0u; c < channels; ++c) {
            interleaved[base + c] = std::clamp(interleaved[base + c] * gain, -1.0f, 1.0f);
        }
    }
}

AudioOutputDevice::~AudioOutputDevice() {
    Close();
}

void AudioOutputDevice::SetDrcEnabled(bool enabled) noexcept {
    m_drc_enabled.store(enabled, std::memory_order_release);
}

void AudioOutputDevice::PullFrames(f32* out_interleaved, u32 frames) noexcept {
    if (out_interleaved == nullptr || frames == 0u || m_channels == 0u) return;
    if (m_callback != nullptr) {
        m_callback(m_userdata, out_interleaved, frames, m_channels);
    } else {
        std::memset(out_interleaved, 0, static_cast<usize>(frames) * m_channels * sizeof(f32));
    }
    if (m_drc_enabled.load(std::memory_order_acquire)) {
        m_drc.ProcessInPlace(out_interleaved, frames, m_channels);
    }
    m_frames_delivered.fetch_add(frames, std::memory_order_release);
}

bool AudioOutputDevice::Open(const AudioDeviceConfig& config, AudioPullCallback callback, void* userdata) {
    Close();
    if (callback == nullptr || config.sample_rate == 0u || config.channels == 0u || config.max_block_frames == 0u) {
        return false;
    }

    m_callback = callback;
    m_userdata = userdata;
    m_sample_rate = config.sample_rate;
    m_channels = config.channels;
    m_scratch.assign(static_cast<usize>(config.max_block_frames) * config.channels, 0.0f);
    m_drc.Configure(config.sample_rate, config.drc);
    m_drc.Reset();
    m_drc_enabled.store(config.drc.enabled, std::memory_order_release);

#if defined(ENGINE_HAS_SDL3)
    m_sdl_audio_inited = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!m_sdl_audio_inited) return false;

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = static_cast<int>(m_channels);
    spec.freq = static_cast<int>(m_sample_rate);

    auto sdl_cb = [](void* ud, SDL_AudioStream* stream, int additional_amount, int /*total_amount*/) {
        auto* self = static_cast<AudioOutputDevice*>(ud);
        if (self == nullptr || stream == nullptr || additional_amount <= 0) return;
        const usize channels = std::max<usize>(self->m_channels, 1u);
        const usize frame_bytes = channels * sizeof(f32);
        const usize max_frames = self->m_scratch.size() / channels;
        if (max_frames == 0u) return;

        auto remaining = static_cast<usize>(additional_amount);
        while (remaining >= frame_bytes) {
            const u32 chunk = static_cast<u32>(std::min<usize>(remaining / frame_bytes, max_frames));
            self->PullFrames(self->m_scratch.data(), chunk);
            const usize chunk_bytes = static_cast<usize>(chunk) * frame_bytes;
            if (!SDL_PutAudioStreamData(stream, self->m_scratch.data(), static_cast<int>(chunk_bytes))) {
                self->m_xrun_count.fetch_add(1u, std::memory_order_relaxed);
                return;
            }
            remaining -= chunk_bytes;
        }
    };

    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, sdl_cb, this);
    m_stream = stream;
    if (stream == nullptr || !SDL_ResumeAudioStreamDevice(stream)) {
        Close();
        return false;
    }
    return true;
#else
    return false;
#endif
}

void AudioOutputDevice::Close() noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (m_stream != nullptr) {
        SDL_DestroyAudioStream(static_cast<SDL_AudioStream*>(m_stream));
        m_stream = nullptr;
    }
    if (m_sdl_audio_inited) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        m_sdl_audio_inited = false;
    }
#endif
    m_callback = nullptr;
    m_userdata = nullptr;
}

} // namespace platform
