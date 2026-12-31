#include <engine/core/profile.hpp>

#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace client {

using namespace core;

namespace {

struct RenderTargetDesc {
    f32* out = nullptr;
    u32 frames = 0u;
    u32 channels = 0u;
    u32 sample_rate = 0u;
};

void MixSynthNodeRt(const AudioSynthNode& synth, f32 bus_gain, MutSpan<f32> scratch, const RenderTargetDesc& target,
                    bool direct_into_zeroed_out) noexcept {
    if (synth.render_fn == nullptr || bus_gain <= 0.0f) return;
    if (direct_into_zeroed_out) {
        // Output buffer is already zeroed with no prior voice/bus signal; skip scratch memset and mix-add copy.
        synth.render_fn(synth.userdata, target.out, target.frames, target.channels, target.sample_rate);
        if (bus_gain != 1.0f) {
            ScaleBufferSimd(target.out, static_cast<usize>(target.frames) * target.channels, bus_gain);
        }
        return;
    }
    const usize max_scratch_frames = scratch.size() / target.channels;
    u32 offset = 0u;
    while (offset < target.frames) {
        const u32 chunk =
            static_cast<u32>(std::min<usize>(max_scratch_frames, static_cast<usize>(target.frames - offset)));
        if (chunk == 0u) break;
        std::memset(scratch.data(), 0, static_cast<usize>(chunk) * target.channels * sizeof(f32));
        synth.render_fn(synth.userdata, scratch.data(), chunk, target.channels, target.sample_rate);
        if (target.channels == 2u) {
            MixAddStereoSimd(target.out + static_cast<usize>(offset) * 2u, scratch.data(), chunk, bus_gain, bus_gain);
        } else {
            const usize sc = static_cast<usize>(chunk) * target.channels;
            f32* dst = target.out + static_cast<usize>(offset) * target.channels;
            for (usize i = 0u; i < sc; ++i) dst[i] += scratch[i] * bus_gain;
        }
        offset += chunk;
    }
}

void ApplyBusMixRt(f32* out_interleaved, usize total_samples, u32 channels, f32 master_bus,
                   bool downmix_mono) noexcept {
    if (downmix_mono && channels == 2u) {
        DownmixStereoToMonoSimd(out_interleaved, total_samples / 2u, master_bus);
    } else if (master_bus != 1.0f) {
        ScaleBufferSimd(out_interleaved, total_samples, master_bus);
    }
}

u32 CountAudibleFramesRt(const f32* out_interleaved, usize total_samples, u32 channels) noexcept {
    if (channels == 2u) {
        return CountAudibleFramesStereoSimd(out_interleaved, total_samples / 2u, kEpsilon<f32>);
    }
    u32 audible = 0u;
    for (usize i = 0u; i < total_samples; i += channels) {
        for (u32 c = 0u; c < channels; ++c) {
            if (NearZero(out_interleaved[i + c])) continue;
            ++audible;
            break;
        }
    }
    return audible;
}

} // namespace

void SoundWorld::ApplyMasteringRt(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    const bool enabled = m_studio_mastering.load(std::memory_order_acquire);
    if (enabled != m_mastering.active) {
        ResetMasteringStateRt();
        m_mastering.active = enabled;
    }
    if (!enabled) return;

    if (channels == 2u) {
        for (u32 f = 0u; f < frames; ++f) {
            const usize idx = static_cast<usize>(f) * 2u;
            f32 l = m_mastering.dc_blocker_l.Process(out_interleaved[idx]);
            f32 r = m_mastering.dc_blocker_r.Process(out_interleaved[idx + 1u]);
            m_mastering.limiter.ProcessFrame(l, r);
            out_interleaved[idx] = l;
            out_interleaved[idx + 1u] = r;
        }
        return;
    }

    for (u32 f = 0u; f < frames; ++f) {
        const usize idx = static_cast<usize>(f) * channels;
        f32 mono = m_mastering.dc_blocker_l.Process(out_interleaved[idx]);
        f32 mirror = mono;
        m_mastering.limiter.ProcessFrame(mono, mirror);
        out_interleaved[idx] = mono;
    }
}

void SoundWorld::RenderAudioFrames(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    ENGINE_PROFILE_ZONE_NAMED("audio_render_frames");
    if (out_interleaved == nullptr || frames == 0u || channels == 0u) return;

    const bool trace_on = m_trace_enabled.load(std::memory_order_relaxed);
    std::chrono::steady_clock::time_point trace_start{};
    if (trace_on) trace_start = std::chrono::steady_clock::now();

    DrainCommandsRt();

    const usize total_samples = static_cast<usize>(frames) * channels;
    std::memset(out_interleaved, 0, total_samples * sizeof(f32));

    const RenderTargetDesc target{out_interleaved, frames, channels, m_sample_rate};
    const f32 sfx_bus = m_sfx_gain.load(std::memory_order_relaxed);
    u32 active_count = 0u;
    bool had_voice_output = false;
    MixVoicesRt(out_interleaved, frames, channels, sfx_bus, active_count, had_voice_output);

    // Mix all concurrent C-ABI AudioSynthNode buses using pre-allocated m_synth_scratch (zero heap allocations).
    u32 active_buses = 0u;
    for (const SynthBusSlot& bus : m_synth_buses) {
        if (!bus.active) continue;
        const bool direct_out = !had_voice_output && active_buses == 0u;
        ++active_buses;
        MixSynthNodeRt(bus.node, bus.gain, m_synth_scratch, target, direct_out);
    }

    ApplyReverbRt(out_interleaved, frames, channels);

    const bool silenced = m_paused.load(std::memory_order_acquire) || m_muted.load(std::memory_order_acquire);
    const f32 master_bus = silenced ? 0.0f : m_master_gain.load(std::memory_order_relaxed);
    const bool downmix_mono = m_mono.load(std::memory_order_relaxed);
    m_master_ramp.SetTarget(master_bus);
    if (!m_master_ramp.IsRamping()) {
        ApplyBusMixRt(out_interleaved, total_samples, channels, master_bus, downmix_mono);
    } else {
        if (downmix_mono && channels == 2u) {
            DownmixStereoToMonoSimd(out_interleaved, total_samples / 2u, 1.0f);
        }
        m_master_ramp.ProcessInterleaved(out_interleaved, frames, channels);
    }
    ApplyMasteringRt(out_interleaved, frames, channels);

    m_audible_frames.fetch_add(CountAudibleFramesRt(out_interleaved, total_samples, channels),
                               std::memory_order_release);
    m_rendered_frames.fetch_add(frames, std::memory_order_release);

    if (trace_on) {
        const auto trace_end = std::chrono::steady_clock::now();
        const u64 start_us = static_cast<u64>(
            std::chrono::duration_cast<std::chrono::microseconds>(trace_start.time_since_epoch()).count());
        const u32 dur_us = static_cast<u32>(
            std::max<i64>(0, std::chrono::duration_cast<std::chrono::microseconds>(trace_end - trace_start).count()));
        RecordTraceEventRt(start_us, dur_us, frames, active_count, active_buses);
    }
}

} // namespace client
