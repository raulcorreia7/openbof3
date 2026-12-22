#include "audio_internal.hpp"

#include <algorithm>

#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_RESTRICT __restrict__
#elif defined(_MSC_VER)
  #define ENGINE_RESTRICT __restrict
#else
  #define ENGINE_RESTRICT
#endif

namespace client {

namespace {

constexpr f32 kReverbWetMax = 0.35f;
constexpr f32 kReverbFeedback = 0.55f;
constexpr f32 kReverbDamp = 0.30f;
constexpr f32 kReverbOneMinusDamp = 1.0f - kReverbDamp;
constexpr f32 kReverbDenormEps = 1e-15f;
constexpr usize kReverbDelayL = 557u;
constexpr usize kReverbDelayR = 677u;
// Flushing LP state every 32 frames keeps decaying normal signals > 1e-32f (well above FLT_MIN ~1.17e-38f)
// while removing the denormal compare from the inner recurrence critical path.
constexpr usize kReverbDenormSubChunk = 32u;

f32 step_wet_rt(f32 wet, f32 wet_target, f32 wet_step) noexcept {
    if (wet < wet_target) return std::min(wet_target, wet + wet_step);
    if (wet > wet_target) return std::max(wet_target, wet - wet_step);
    return wet;
}

f32 flush_reverb_denorm_rt(f32 lp) noexcept {
    return near_zero(lp, kReverbDenormEps) ? 0.0f : lp;
}

template <bool Ramping>
void mix_reverb_stereo_chunk_rt(f32* ENGINE_RESTRICT out, const f32* ENGINE_RESTRICT read_l,
                                const f32* ENGINE_RESTRICT read_r, f32* ENGINE_RESTRICT write_l,
                                f32* ENGINE_RESTRICT write_r, usize frames, f32 dry_feed, f32 wet_target, f32 wet_step,
                                f32& wet, f32& lp_l, f32& lp_r) noexcept {
    f32 cur_wet = wet;
    f32 cur_lp_l = lp_l;
    f32 cur_lp_r = lp_r;
    usize offset = 0u;
    while (offset < frames) {
        if constexpr (Ramping) {
            if (cur_wet == wet_target) break;
        }
        const usize end = std::min(frames, offset + kReverbDenormSubChunk);
        for (usize i = offset; i < end; ++i) {
            if constexpr (Ramping) cur_wet = step_wet_rt(cur_wet, wet_target, wet_step);
            const f32 delayed_l = read_l[i];
            const f32 delayed_r = read_r[i];
            cur_lp_l = delayed_l * kReverbOneMinusDamp + cur_lp_l * kReverbDamp;
            cur_lp_r = delayed_r * kReverbOneMinusDamp + cur_lp_r * kReverbDamp;
            const f32 dry_l = out[i * 2u];
            const f32 dry_r = out[i * 2u + 1u];
            write_l[i] = dry_l * dry_feed + cur_lp_l * kReverbFeedback;
            write_r[i] = dry_r * dry_feed + cur_lp_r * kReverbFeedback;
            out[i * 2u] = dry_l + delayed_l * cur_wet;
            out[i * 2u + 1u] = dry_r + delayed_r * cur_wet;
        }
        cur_lp_l = flush_reverb_denorm_rt(cur_lp_l);
        cur_lp_r = flush_reverb_denorm_rt(cur_lp_r);
        offset = end;
    }
    wet = cur_wet;
    lp_l = cur_lp_l;
    lp_r = cur_lp_r;
    if constexpr (Ramping) {
        if (offset < frames) {
            mix_reverb_stereo_chunk_rt<false>(out + offset * 2u, read_l + offset, read_r + offset, write_l + offset,
                                              write_r + offset, frames - offset, dry_feed, wet_target, wet_step, wet,
                                              lp_l, lp_r);
        }
    }
}

void mix_reverb_generic_chunk_rt(f32* ENGINE_RESTRICT out, const f32* ENGINE_RESTRICT read_l,
                                 const f32* ENGINE_RESTRICT read_r, f32* ENGINE_RESTRICT write_l,
                                 f32* ENGINE_RESTRICT write_r, usize frames, u32 channels, f32 dry_feed, f32 wet_target,
                                 f32 wet_step, f32& wet, f32& lp_l, f32& lp_r) noexcept {
    f32 cur_wet = wet;
    f32 cur_lp_l = lp_l;
    f32 cur_lp_r = lp_r;
    usize offset = 0u;
    while (offset < frames) {
        const usize end = std::min(frames, offset + kReverbDenormSubChunk);
        const bool steady = (cur_wet == wet_target);
        for (usize i = offset; i < end; ++i) {
            if (!steady) cur_wet = step_wet_rt(cur_wet, wet_target, wet_step);
            const f32 delayed_l = read_l[i];
            const f32 delayed_r = read_r[i];
            cur_lp_l = delayed_l * kReverbOneMinusDamp + cur_lp_l * kReverbDamp;
            cur_lp_r = delayed_r * kReverbOneMinusDamp + cur_lp_r * kReverbDamp;
            const usize off = i * channels;
            const f32 dry = out[off] * dry_feed;
            write_l[i] = dry + cur_lp_l * kReverbFeedback;
            write_r[i] = dry + cur_lp_r * kReverbFeedback;
            const f32 wet_mono = 0.5f * (delayed_l + delayed_r) * cur_wet;
            for (u32 c = 0; c < channels; ++c) out[off + c] += wet_mono;
        }
        cur_lp_l = flush_reverb_denorm_rt(cur_lp_l);
        cur_lp_r = flush_reverb_denorm_rt(cur_lp_r);
        offset = end;
    }
    wet = cur_wet;
    lp_l = cur_lp_l;
    lp_r = cur_lp_r;
}

} // namespace

void SoundWorld::apply_reverb_rt(f32* out_interleaved, u32 frames, u32 channels) noexcept {
    // Stereo damped feedback comb delay lines with mutually prime taps (~11.6 ms L, ~14.1 ms R at 48 kHz).
    constexpr usize kMask = kReverbDelayFrames - 1u;
    static_assert((kReverbDelayFrames & kMask) == 0u && kReverbDelayL < kReverbDelayFrames &&
                  kReverbDelayR < kReverbDelayFrames);

    const bool enabled = reverb_enabled_.load(std::memory_order_acquire);
    if (!enabled && !reverb_.active) return;
    if (enabled) reverb_.active = true;

    const f32 ramp_frames = std::max(1.0f, static_cast<f32>(sample_rate_) * 0.01f);
    const f32 wet_step = kReverbWetMax / ramp_frames;
    const f32 wet_target = enabled ? kReverbWetMax : 0.0f;
    const f32 dry_feed = enabled ? 1.0f : 0.0f;

    f32* delay_l = reverb_.delay_l.data();
    f32* delay_r = reverb_.delay_r.data();
    usize cursor = reverb_.cursor;
    f32 lp_l = reverb_.lp_l;
    f32 lp_r = reverb_.lp_r;
    f32 wet = reverb_.wet;
    usize remaining = frames;
    f32* out = out_interleaved;

    while (remaining > 0u) {
        const usize read_l = (cursor + kReverbDelayFrames - kReverbDelayL) & kMask;
        const usize read_r = (cursor + kReverbDelayFrames - kReverbDelayR) & kMask;
        // Capping chunk at kReverbDelayL guarantees disjoint read/write spans with zero modulo indexing.
        usize chunk = std::min(remaining, kReverbDelayL);
        chunk = std::min(chunk, kReverbDelayFrames - cursor);
        chunk = std::min(chunk, kReverbDelayFrames - read_l);
        chunk = std::min(chunk, kReverbDelayFrames - read_r);

        if (channels == 2u) {
            if (wet == wet_target) {
                mix_reverb_stereo_chunk_rt<false>(out, delay_l + read_l, delay_r + read_r, delay_l + cursor,
                                                  delay_r + cursor, chunk, dry_feed, wet_target, wet_step, wet, lp_l,
                                                  lp_r);
            } else {
                mix_reverb_stereo_chunk_rt<true>(out, delay_l + read_l, delay_r + read_r, delay_l + cursor,
                                                 delay_r + cursor, chunk, dry_feed, wet_target, wet_step, wet, lp_l,
                                                 lp_r);
            }
        } else {
            mix_reverb_generic_chunk_rt(out, delay_l + read_l, delay_r + read_r, delay_l + cursor, delay_r + cursor,
                                        chunk, channels, dry_feed, wet_target, wet_step, wet, lp_l, lp_r);
        }

        cursor = (cursor + chunk) & kMask;
        out += chunk * channels;
        remaining -= chunk;
    }

    reverb_.cursor = cursor;
    reverb_.lp_l = lp_l;
    reverb_.lp_r = lp_r;
    reverb_.wet = wet;

    if (!enabled && wet <= 0.0f) {
        reverb_.delay_l.fill(0.0f);
        reverb_.delay_r.fill(0.0f);
        reverb_.lp_l = 0.0f;
        reverb_.lp_r = 0.0f;
        reverb_.cursor = 0u;
        reverb_.wet = 0.0f;
        reverb_.active = false;
    }
}

} // namespace client
