#include <engine/client/audio/audio.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <new>
#include <numbers>
#include <thread>
#include <vector>

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_in_rt_audio = false;
std::atomic<core::u64> g_rt_allocs{0};
} // namespace

  #if defined(__GNUC__) || defined(__clang__)
    #define AUDIO_TEST_NOINLINE __attribute__((noinline))
  #else
    #define AUDIO_TEST_NOINLINE
  #endif

AUDIO_TEST_NOINLINE void* operator new(core::usize size) {
    if (g_in_rt_audio) {
        g_rt_allocs.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p) throw std::bad_alloc();
    return p;
}
AUDIO_TEST_NOINLINE void operator delete(void* ptr) noexcept {
    std::free(ptr);
}
AUDIO_TEST_NOINLINE void operator delete(void* ptr, core::usize) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace client;

struct SineSynthState {
    f64 phase = 0.0;
    f64 freq = 440.0;
};

extern "C" void SineSynthRender(void* userdata, float* out_interleaved, u32 frames, u32 channels, u32 sample_rate) {
    auto* st = static_cast<SineSynthState*>(userdata);
    const f64 step = 2.0 * std::numbers::pi * st->freq / static_cast<f64>(sample_rate);
    for (u32 f = 0; f < frames; ++f) {
        const auto s = static_cast<float>(std::sin(st->phase) * 0.25);
        st->phase += step;
        for (u32 c = 0; c < channels; ++c) {
            out_interleaved[static_cast<usize>(f) * channels + c] = s;
        }
    }
}

std::vector<byte> MakeMinimalWav(u32 sample_rate, u16 channels, u32 frames) {
    const u32 data_bytes = frames * channels * sizeof(i16);
    const u32 riff_size = 36u + data_bytes;
    std::vector<byte> buf(44u + data_bytes, byte{0});
    auto write_at = [&](usize off, const void* src, usize n) { std::memcpy(buf.data() + off, src, n); };
    const u16 pcm_fmt = 1;
    const u16 bits = 16;
    const u16 block_align = static_cast<u16>(channels * 2u);
    const u32 byte_rate = sample_rate * block_align;
    const u32 fmt_chunk_size = 16;

    write_at(0, "RIFF", 4);
    write_at(4, &riff_size, 4);
    write_at(8, "WAVEfmt ", 8);
    write_at(16, &fmt_chunk_size, 4);
    write_at(20, &pcm_fmt, 2);
    write_at(22, &channels, 2);
    write_at(24, &sample_rate, 4);
    write_at(28, &byte_rate, 4);
    write_at(32, &block_align, 2);
    write_at(34, &bits, 2);
    write_at(36, "data", 4);
    write_at(40, &data_bytes, 4);

    for (u32 f = 0; f < frames; ++f) {
        const i16 sample = static_cast<i16>(std::sin(static_cast<f64>(f) * 0.1) * 12000.0);
        for (u16 c = 0; c < channels; ++c) {
            write_at(44u + (static_cast<usize>(f) * channels + c) * 2u, &sample, 2);
        }
    }
    return buf;
}

TEST_CASE("audio_test: test_wav_decode_and_10s_lock_free_mix") {
    // 1. Decode WAV from memory via miniaudio
    const auto wav = MakeMinimalWav(48000, 2, 4800);
    auto decoded = DecodeAudioMemory(ByteSpan{wav.data(), wav.size()}, 48000, 2);
    REQUIRE_MESSAGE(decoded.has_value(), "miniaudio WAV decode failed");
    REQUIRE_MESSAGE(decoded->pcm_interleaved.size() == 4800u * 2u, "decoded WAV frame count mismatch");

    // 2. Render 10 seconds of 48 kHz stereo audio (480,000 frames) with concurrent game-thread SPSC commands
    SoundWorld engine{48000, 2, 128, 512};
    SineSynthState synth_state{};
    AudioSynthNode synth{};
    synth.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    synth.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    synth.node_id = "test_sine_synth";
    synth.userdata = &synth_state;
    synth.render_fn = &SineSynthRender;

    REQUIRE_MESSAGE(engine.AttachSynthNode(synth), "attach_synth_node failed");
    const VoiceHandle bg_voice = engine.PlayVoice(&(*decoded), Vec3{2.0f, 0.0f, 1.0f}, 0.8f, true);
    REQUIRE_MESSAGE(bg_voice.Valid(), "play_voice failed");

    std::atomic<bool> stop_producer{false};
    std::thread producer([&] {
        f32 x = 0.0f;
        u32 iter = 0u;
        while (!stop_producer.load(std::memory_order_acquire)) {
            x += 0.1f;
            ++iter;
            (void)engine.SetListener(Vec3{std::sin(x), 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f});
            if ((iter & 31u) == 0u) {
                (void)engine.SetVoiceAutoVol(bg_voice, 0.6f + 0.2f * std::sin(x), 0.02f);
                (void)engine.SetVoiceAutoPan(bg_voice, std::sin(x), 0.02f);
                engine.SetReverbEnabled(((iter >> 5u) & 1u) != 0u);
            }
            std::this_thread::yield();
        }
    });

    constexpr u32 kTotalFrames = 48000u * 10u; // 10 seconds at 48 kHz
    constexpr u32 kBlock = 256u;
    std::vector<f32> out_buf(kBlock * 2u, 0.0f);
    f64 energy = 0.0;

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_rt_allocs.store(0, std::memory_order_release);
    g_in_rt_audio = true;
#endif

    for (u32 done = 0; done < kTotalFrames; done += kBlock) {
        const u32 n = std::min(kBlock, kTotalFrames - done);
        engine.RenderAudioFrames(out_buf.data(), n, 2);
        energy += static_cast<f64>(std::abs(out_buf[0])) + static_cast<f64>(std::abs(out_buf[1]));
    }

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    const u64 rt_allocs = g_rt_allocs.load(std::memory_order_acquire);
    REQUIRE_MESSAGE(rt_allocs == 0u, "RT audio thread performed heap allocations!");
#endif

    stop_producer.store(true, std::memory_order_release);
    producer.join();

    REQUIRE_MESSAGE(engine.RenderedFrames() == kTotalFrames, "rendered_frames count mismatch");
    REQUIRE_MESSAGE(engine.XrunCount() == 0u, "audio xruns detected");
    REQUIRE_MESSAGE(energy > 10.0, "mixed audio output was silent");

    // 3. Zero-alloc behavioral verification of AutoVol, AutoPan, and Reverb enable/disable.
    AudioClip dc_clip{};
    dc_clip.sample_rate = 48000u;
    dc_clip.channels = 1u;
    dc_clip.pcm_interleaved.assign(4800u, 1.0f);

    AudioClip burst_clip{};
    burst_clip.sample_rate = 48000u;
    burst_clip.channels = 1u;
    burst_clip.pcm_interleaved.assign(256u, 1.0f);

    std::vector<f32> ramp_buf(2400u * 2u, 0.0f);
    std::vector<f32> hold_buf(64u * 2u, 0.0f);
    std::vector<f32> dry_buf(256u * 2u, 0.0f);
    std::vector<f32> tail_buf(1024u * 2u, 0.0f);
    const f32 k_center_gain = std::sqrt(0.5f);

    // 3a. AutoVol: smooth linear ramp from 1.0 down to 0.2 over 0.05s (2400 frames).
    SoundWorld vol_eng{48000u, 2u, 16u, 512u};
    CHECK_FALSE(vol_eng.SetVoiceAutoVol(VoiceHandle{}, 0.5f, 0.05f));
    const VoiceHandle vh = vol_eng.PlayVoice(&dc_clip, Vec3{0.0f}, 1.0f, false);
    REQUIRE(vh.Valid());
    REQUIRE(vol_eng.SetVoiceAutoVol(vh, 0.2f, 0.05f));

    // 3b. AutoPan: smooth stereo sweep from hard-left (-1.0) to hard-right (+1.0) over 0.05s.
    SoundWorld pan_eng{48000u, 2u, 16u, 512u};
    CHECK_FALSE(pan_eng.SetVoiceAutoPan(VoiceHandle{}, 0.0f, 0.05f));
    const VoiceHandle ph = pan_eng.PlayVoice(&dc_clip, Vec3{0.0f}, 1.0f, false);
    REQUIRE(ph.Valid());
    REQUIRE(pan_eng.SetVoiceAutoPan(ph, -1.0f, 0.0f));
    REQUIRE(pan_eng.SetVoiceAutoPan(ph, 1.0f, 0.05f));

    // 3c. Reverb: stereo comb tail when enabled vs silence when disabled.
    SoundWorld rev_off_eng{48000u, 2u, 16u, 512u};
    CHECK_FALSE(rev_off_eng.ReverbEnabled());
    REQUIRE(rev_off_eng.PlayClip(&burst_clip, Vec3{0.0f}, 1.0f, false));

    SoundWorld rev_on_eng{48000u, 2u, 16u, 512u};
    rev_on_eng.SetReverbEnabled(true);
    CHECK(rev_on_eng.ReverbEnabled());
    REQUIRE(rev_on_eng.PlayClip(&burst_clip, Vec3{0.0f}, 1.0f, false));

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_rt_allocs.store(0, std::memory_order_release);
    g_in_rt_audio = true;
#endif

    vol_eng.RenderAudioFrames(ramp_buf.data(), 2400u, 2u);
    vol_eng.RenderAudioFrames(hold_buf.data(), 64u, 2u);
    const f32 vol_start = ramp_buf[0];
    const f32 vol_mid = ramp_buf[1200u * 2u];
    const f32 vol_end = ramp_buf[2399u * 2u];
    const f32 vol_hold = hold_buf[0];

    pan_eng.RenderAudioFrames(ramp_buf.data(), 2400u, 2u);
    pan_eng.RenderAudioFrames(hold_buf.data(), 64u, 2u);
    const f32 pan_start_l = ramp_buf[0];
    const f32 pan_start_r = ramp_buf[1];
    const f32 pan_mid_l = ramp_buf[1200u * 2u];
    const f32 pan_mid_r = ramp_buf[1200u * 2u + 1u];
    const f32 pan_end_l = hold_buf[0];
    const f32 pan_end_r = hold_buf[1];

    rev_off_eng.RenderAudioFrames(dry_buf.data(), 256u, 2u);
    rev_off_eng.RenderAudioFrames(tail_buf.data(), 1024u, 2u);
    f32 rev_off_tail_peak = 0.0f;
    for (const f32 s : tail_buf) rev_off_tail_peak = std::max(rev_off_tail_peak, std::abs(s));

    rev_on_eng.RenderAudioFrames(dry_buf.data(), 256u, 2u);
    rev_on_eng.RenderAudioFrames(tail_buf.data(), 1024u, 2u);
    f32 rev_on_tail_l = 0.0f;
    f32 rev_on_tail_r = 0.0f;
    for (usize i = 0; i < tail_buf.size(); i += 2u) {
        rev_on_tail_l = std::max(rev_on_tail_l, std::abs(tail_buf[i]));
        rev_on_tail_r = std::max(rev_on_tail_r, std::abs(tail_buf[i + 1u]));
    }

    rev_on_eng.SetReverbEnabled(false);
    rev_on_eng.RenderAudioFrames(tail_buf.data(), 1024u, 2u); // smooth ramp-down to 0
    rev_on_eng.RenderAudioFrames(tail_buf.data(), 1024u, 2u); // post-disable silence
    f32 rev_post_disable_peak = 0.0f;
    for (const f32 s : tail_buf) rev_post_disable_peak = std::max(rev_post_disable_peak, std::abs(s));

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    REQUIRE_MESSAGE(g_rt_allocs.load(std::memory_order_acquire) == 0u,
                    "AutoVol/AutoPan/Reverb performed RT heap allocations!");
#endif

    CHECK(std::abs(vol_start - k_center_gain) < 1e-3f);
    CHECK(std::abs(vol_mid - (0.6f * k_center_gain)) < 2e-3f);
    CHECK(std::abs(vol_end - (0.2f * k_center_gain)) < 2e-3f);
    CHECK(std::abs(vol_hold - (0.2f * k_center_gain)) < 1e-3f);
    CHECK(vol_start > vol_mid);
    CHECK(vol_mid > vol_end);

    CHECK(pan_start_l > 0.99f);
    CHECK(std::abs(pan_start_r) < 1e-3f);
    CHECK(std::abs(pan_mid_l - pan_mid_r) < 1e-2f);
    CHECK(std::abs(pan_end_l) < 1e-3f);
    CHECK(pan_end_r > 0.99f);

    CHECK_FALSE(rev_on_eng.ReverbEnabled());
    CHECK(rev_off_tail_peak < 1e-6f);
    CHECK(rev_on_tail_l > 0.05f);
    CHECK(rev_on_tail_r > 0.05f);
    CHECK(rev_post_disable_peak < 1e-6f);
}

TEST_CASE("audio_test: sdl_audio_stream_callback_dummy_driver") {
    SoundWorld engine{48000, 2, 64, 512};
    SineSynthState synth_state{};
    AudioSynthNode synth{};
    synth.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    synth.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    synth.node_id = "sdl_stream_sine";
    synth.userdata = &synth_state;
    synth.render_fn = &SineSynthRender;
    REQUIRE(engine.AttachSynthNode(synth));

    REQUIRE_MESSAGE(engine.OpenOutputStream(), "open_sdl_stream failed under SDL_AUDIO_DRIVER=dummy");
    CHECK(engine.IsOutputStreamOpen());

    const auto check_playback = [](const SoundWorld& playing) {
        const auto previous = playing.RenderedFrames();
        for (int i = 0; i < 40 && playing.RenderedFrames() == previous; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(playing.RenderedFrames() > previous);
    };
    check_playback(engine);
    CHECK(engine.AudibleFrames() > 0u);
    CHECK(engine.XrunCount() == 0u);
    SoundWorld other{48000, 2, 64, 512};
    REQUIRE(other.OpenOutputStream());
    engine.CloseOutputStream();
    CHECK(!engine.IsOutputStreamOpen());
    check_playback(other);
}

TEST_CASE("audio_test: constant_power_panning_and_mono_spatialization") {
    AudioClip mono{};
    mono.sample_rate = 48000u;
    mono.channels = 1u;
    mono.pcm_interleaved.assign(64u, 1.0f);

    // Center pan: constant-power cos(pi/4) = sin(pi/4) ~= 0.7071 (zero -3 dB dip).
    {
        SoundWorld eng{48000u, 2u, 16u, 128u};
        REQUIRE(eng.SetListener(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}));
        REQUIRE(eng.PlayClip(&mono, Vec3{0.0f}, 1.0f, false));
        std::vector<f32> out(64u * 2u, 0.0f);
        eng.RenderAudioFrames(out.data(), 64u, 2u);
        const f32 expected = std::sqrt(0.5f);
        CHECK(std::abs(out[0] - expected) < 1e-4f);
        CHECK(std::abs(out[1] - expected) < 1e-4f);
    }

    // Hard-right mono voice: right channel carries energy while left channel is silent.
    {
        SoundWorld eng{48000u, 2u, 16u, 128u};
        REQUIRE(eng.SetListener(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}));
        REQUIRE(eng.PlayClip(&mono, Vec3{10.0f, 0.0f, 0.0f}, 1.0f, false));
        std::vector<f32> out(64u * 2u, 0.0f);
        eng.RenderAudioFrames(out.data(), 64u, 2u);
        CHECK(std::abs(out[0]) < 1e-4f);
        CHECK(out[1] > 0.45f);
    }
}

struct RefReverb {
    static constexpr usize kDelayFrames = 2048u;
    static constexpr usize kMask = kDelayFrames - 1u;
    static constexpr usize kDelayL = 557u;
    static constexpr usize kDelayR = 677u;
    static constexpr f32 kWetMax = 0.35f;
    static constexpr f32 kFeedback = 0.55f;
    static constexpr f32 kDamp = 0.30f;

    std::vector<f32> delay_l = std::vector<f32>(kDelayFrames, 0.0f);
    std::vector<f32> delay_r = std::vector<f32>(kDelayFrames, 0.0f);
    usize cursor = 0u;
    f32 lp_l = 0.0f;
    f32 lp_r = 0.0f;
    f32 wet = 0.0f;
    bool active = false;

    void Reset() {
        std::ranges::fill(delay_l, 0.0f);
        std::ranges::fill(delay_r, 0.0f);
        lp_l = 0.0f;
        lp_r = 0.0f;
        cursor = 0u;
        wet = 0.0f;
        active = false;
    }

    void StepFrame(f32* out, u32 channels, bool enabled, f32 wet_target, f32 wet_step) {
        if (wet < wet_target)
            wet = std::min(wet_target, wet + wet_step);
        else if (wet > wet_target)
            wet = std::max(wet_target, wet - wet_step);

        const f32 delayed_l = delay_l[(cursor + kDelayFrames - kDelayL) & kMask];
        const f32 delayed_r = delay_r[(cursor + kDelayFrames - kDelayR) & kMask];
        lp_l = delayed_l * (1.0f - kDamp) + lp_l * kDamp;
        lp_r = delayed_r * (1.0f - kDamp) + lp_r * kDamp;
        if (std::abs(lp_l) < 1e-15f) lp_l = 0.0f;
        if (std::abs(lp_r) < 1e-15f) lp_r = 0.0f;

        if (channels == 2u) {
            const f32 dry_l = out[0];
            const f32 dry_r = out[1];
            delay_l[cursor] = (enabled ? dry_l : 0.0f) + lp_l * kFeedback;
            delay_r[cursor] = (enabled ? dry_r : 0.0f) + lp_r * kFeedback;
            out[0] = dry_l + delayed_l * wet;
            out[1] = dry_r + delayed_r * wet;
        } else {
            const f32 dry = out[0];
            delay_l[cursor] = (enabled ? dry : 0.0f) + lp_l * kFeedback;
            delay_r[cursor] = (enabled ? dry : 0.0f) + lp_r * kFeedback;
            const f32 wet_mono = 0.5f * (delayed_l + delayed_r) * wet;
            for (u32 c = 0; c < channels; ++c) out[c] += wet_mono;
        }
        cursor = (cursor + 1u) & kMask;
    }

    void Process(f32* buf, u32 frames, u32 channels, bool enabled, u32 sample_rate) {
        if (!enabled && !active) return;
        if (enabled) active = true;
        const f32 ramp_frames = std::max(1.0f, static_cast<f32>(sample_rate) * 0.01f);
        const f32 wet_step = kWetMax / ramp_frames;
        const f32 wet_target = enabled ? kWetMax : 0.0f;
        for (u32 f = 0; f < frames; ++f) {
            StepFrame(buf + static_cast<usize>(f) * channels, channels, enabled, wet_target, wet_step);
        }
        if (!enabled && wet <= 0.0f) Reset();
    }
};

struct PhaseSynthState {
    u32 frame = 0u;
    bool emit_signal = true;
};

extern "C" void PhaseSynthRender(void* userdata, float* out, u32 frames, u32 channels, u32) {
    auto* st = static_cast<PhaseSynthState*>(userdata);
    if (!st->emit_signal) {
        st->frame += frames;
        return;
    }
    for (u32 f = 0; f < frames; ++f) {
        const f32 t = static_cast<f32>(st->frame + f);
        for (u32 c = 0; c < channels; ++c) {
            out[static_cast<usize>(f) * channels + c] = std::sin(t * (c == 0u ? 0.07f : 0.11f)) * 0.4f;
        }
    }
    st->frame += frames;
}

TEST_CASE("audio_test: reverb_scalar_reference_parity_and_wrap_boundaries") {
    constexpr u32 kSampleRate = 48000u;
    // Block sizes intentionally straddle kDelayL (557), kDelayR (677), and kReverbDelayFrames (2048).
    constexpr u32 kBlocks[] = {13u, 256u, 300u, 557u, 677u, 512u, 1024u, 777u, 600u, 512u, 512u, 512u};

    for (const u32 channels : {1u, 2u}) {
        SoundWorld eng{kSampleRate, channels, 16u, 1024u};
        PhaseSynthState eng_state{};
        PhaseSynthState ref_state{};
        AudioSynthNode node{};
        node.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
        node.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
        node.node_id = "reverb_parity_synth";
        node.userdata = &eng_state;
        node.render_fn = &PhaseSynthRender;
        REQUIRE(eng.AttachSynthNode(node));

        RefReverb ref{};
        std::vector<f32> eng_buf(1024u * channels, 0.0f);
        std::vector<f32> ref_buf(1024u * channels, 0.0f);
        f32 max_diff = 0.0f;
        f32 post_disable_peak = 0.0f;
        u32 total_frames = 0u;

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        g_rt_allocs.store(0, std::memory_order_release);
        g_in_rt_audio = true;
#endif
        for (usize i = 0; i < std::size(kBlocks); ++i) {
            const u32 n = kBlocks[i];
            // Ramp up (0..7), ramp down (8..9), silence after disable (10..11).
            const bool rev_on = i < 8u;
            eng_state.emit_signal = i < 10u;
            ref_state.emit_signal = i < 10u;
            eng.SetReverbEnabled(rev_on);

            std::ranges::fill(eng_buf, 0.0f);
            std::ranges::fill(ref_buf, 0.0f);
            eng.RenderAudioFrames(eng_buf.data(), n, channels);
            PhaseSynthRender(&ref_state, ref_buf.data(), n, channels, kSampleRate);
            ref.Process(ref_buf.data(), n, channels, rev_on, kSampleRate);

            for (usize s = 0; s < static_cast<usize>(n) * channels; ++s) {
                max_diff = std::max(max_diff, std::abs(eng_buf[s] - ref_buf[s]));
                if (i >= 10u) post_disable_peak = std::max(post_disable_peak, std::abs(eng_buf[s]));
            }
            total_frames += n;
        }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        g_in_rt_audio = false;
        REQUIRE_MESSAGE(g_rt_allocs.load(std::memory_order_acquire) == 0u,
                        "Reverb parity test performed RT heap allocations!");
#endif
        REQUIRE(total_frames > 4096u);
        CHECK(max_diff < 1e-6f);
        CHECK(post_disable_peak < 1e-6f);
    }
}

TEST_CASE("audio_test: gain_only_ramp_matches_per_sample_constant_power_pan") {
    constexpr u32 kSampleRate = 48000u;
    constexpr u32 kFrames = 1024u;
    constexpr f32 kPan = 0.37f;
    constexpr f32 kStartGain = 0.9f;
    constexpr f32 kTargetGain = 0.15f;
    constexpr f32 kRampSec = 0.015f; // 720 frames

    AudioClip stereo_clip{};
    stereo_clip.sample_rate = kSampleRate;
    stereo_clip.channels = 2u;
    stereo_clip.pcm_interleaved.resize(kFrames * 2u);
    for (u32 f = 0; f < kFrames; ++f) {
        stereo_clip.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(static_cast<f32>(f) * 0.09f);
        stereo_clip.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(static_cast<f32>(f) * 0.05f);
    }

    SoundWorld eng{kSampleRate, 2u, 16u, kFrames};
    const VoiceHandle vh = eng.PlayVoice(&stereo_clip, Vec3{0.0f}, kStartGain, false);
    REQUIRE(vh.Valid());
    REQUIRE(eng.SetVoiceAutoPan(vh, kPan, 0.0f));
    REQUIRE(eng.SetVoiceAutoVol(vh, kTargetGain, kRampSec));

    std::vector<f32> out(kFrames * 2u, 0.0f);
    eng.RenderAudioFrames(out.data(), kFrames, 2u);

    const u32 ramp_frames = static_cast<u32>(std::round(static_cast<f64>(kRampSec) * kSampleRate));
    const f32 step = (kTargetGain - kStartGain) / static_cast<f32>(ramp_frames);
    const f32 angle = (kPan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
    f32 gain = kStartGain;
    u32 remaining = ramp_frames;
    f32 max_diff = 0.0f;
    for (u32 f = 0; f < kFrames; ++f) {
        const f32 gl = gain * std::cos(angle);
        const f32 gr = gain * std::sin(angle);
        const usize off = static_cast<usize>(f) * 2u;
        max_diff = std::max(max_diff, std::abs(out[off] - stereo_clip.pcm_interleaved[off] * gl));
        max_diff = std::max(max_diff, std::abs(out[off + 1u] - stereo_clip.pcm_interleaved[off + 1u] * gr));
        if (remaining > 0u) {
            --remaining;
            gain = (remaining == 0u) ? kTargetGain : (gain + step);
        }
    }
    CHECK(max_diff < 1e-5f);
}

TEST_CASE("audio_test: mix_add_stereo_simd_scalar_parity_and_safety") {
    constexpr usize kFrameCounts[] = {0u, 1u, 2u, 3u, 4u, 7u, 8u, 15u, 16u, 17u, 31u, 32u, 33u, 256u, 1025u, 4096u};
    struct GainPair {
        f32 left;
        f32 right;
    };
    constexpr GainPair kGains[] = {
        {0.0f, 0.0f}, {1.0f, 1.0f}, {0.65f, 0.35f}, {-0.75f, 0.25f}, {0.125f, -1.25f}, {-0.5f, -0.875f},
    };

    const char* target = AudioSimdTargetName();
    REQUIRE(target != nullptr);
    CHECK(std::strlen(target) > 0u);

    // Null-pointer and zero-frame safety checks.
    std::vector<f32> guard(8u, 3.25f);
    MixAddStereoSimd(nullptr, guard.data(), 4u, 0.5f, 0.5f);
    MixAddStereoSimd(guard.data(), nullptr, 4u, 0.5f, 0.5f);
    MixAddStereoSimd(nullptr, nullptr, 0u, 0.5f, 0.5f);
    MixAddStereoSimd(guard.data(), guard.data(), 0u, 0.5f, 0.5f);
    for (const f32 sample : guard) CHECK(sample == 3.25f);

    for (const usize frames : kFrameCounts) {
        const usize samples = frames * 2u;
        std::vector<f32> src(samples, 0.0f);
        std::vector<f32> base_dst(samples, 0.0f);
        for (usize i = 0; i < frames; ++i) {
            const f32 t = static_cast<f32>(i);
            src[i * 2u] = std::sin(t * 0.13f) * 0.9f;
            src[i * 2u + 1u] = std::cos(t * 0.07f) * 0.85f;
            base_dst[i * 2u] = std::cos(t * 0.03f) * 0.4f - 0.15f;
            base_dst[i * 2u + 1u] = std::sin(t * 0.05f) * 0.3f + 0.2f;
        }

        for (const GainPair g : kGains) {
            std::vector<f32> simd_dst = base_dst;
            std::vector<f32> ref_dst = base_dst;

            MixAddStereoSimd(simd_dst.data(), src.data(), frames, g.left, g.right);
            for (usize f = 0; f < frames; ++f) {
                ref_dst[f * 2u] += src[f * 2u] * g.left;
                ref_dst[f * 2u + 1u] += src[f * 2u + 1u] * g.right;
            }

            f32 max_diff = 0.0f;
            for (usize s = 0; s < samples; ++s) {
                max_diff = std::max(max_diff, std::abs(simd_dst[s] - ref_dst[s]));
            }
            CHECK_MESSAGE(max_diff < 1e-6f, "SIMD parity mismatch at frames=", frames, " target=", target);
        }
    }
}

TEST_CASE("audio_test: mono_bus_downmix_and_audible_simd_match_scalar_across_tail_lengths") {
    for (usize frames = 0u; frames <= 67u; ++frames) {
        std::vector<f32> mono(frames);
        std::vector<f32> dst_simd(frames * 2u);
        std::vector<f32> dst_ref(frames * 2u);
        for (usize i = 0u; i < frames; ++i) {
            mono[i] = std::sin(static_cast<f32>(i) * 0.21f) * 0.6f;
            dst_simd[i * 2u] = (i % 5u == 0u) ? 0.0f : std::cos(static_cast<f32>(i) * 0.13f);
            dst_simd[i * 2u + 1u] = (i % 5u == 0u) ? 0.0f : -std::sin(static_cast<f32>(i) * 0.09f);
            dst_ref[i * 2u] = dst_simd[i * 2u];
            dst_ref[i * 2u + 1u] = dst_simd[i * 2u + 1u];
        }
        MixAddMonoToStereoSimd(dst_simd.data(), mono.data(), frames, 0.72f, 0.28f);
        for (usize i = 0u; i < frames; ++i) {
            dst_ref[i * 2u] += mono[i] * 0.72f;
            dst_ref[i * 2u + 1u] += mono[i] * 0.28f;
        }
        for (usize s = 0u; s < frames * 2u; ++s) {
            CHECK(std::abs(dst_simd[s] - dst_ref[s]) < 1e-5f);
        }

        ScaleBufferSimd(dst_simd.data(), frames * 2u, 0.65f);
        for (f32& s : dst_ref) s *= 0.65f;
        for (usize s = 0u; s < frames * 2u; ++s) {
            CHECK(std::abs(dst_simd[s] - dst_ref[s]) < 1e-5f);
        }

        u32 ref_audible = 0u;
        for (usize i = 0u; i < frames; ++i) {
            if (!math::NearZero(dst_ref[i * 2u]) || !math::NearZero(dst_ref[i * 2u + 1u])) ++ref_audible;
        }
        CHECK(CountAudibleFramesStereoSimd(dst_ref.data(), frames, math::kEpsilon<f32>) == ref_audible);

        DownmixStereoToMonoSimd(dst_simd.data(), frames, 0.8f);
        for (usize i = 0u; i < frames; ++i) {
            const f32 mid = 0.5f * (dst_ref[i * 2u] + dst_ref[i * 2u + 1u]) * 0.8f;
            dst_ref[i * 2u] = mid;
            dst_ref[i * 2u + 1u] = mid;
        }
        for (usize s = 0u; s < frames * 2u; ++s) {
            CHECK(std::abs(dst_simd[s] - dst_ref[s]) < 1e-5f);
        }
    }
}

TEST_CASE("audio_test: pitched_constant_pan_and_long_pan_ramp_match_reference_trig") {
    constexpr u32 kSampleRate = 48000u;
    constexpr u32 kClipFrames = 256u;
    constexpr u32 kTotalFrames = 4096u;
    constexpr u32 kBlock = 512u;
    constexpr f32 kPitch = 1.05f;
    constexpr f32 kPan = -0.31f;
    constexpr f32 kGain = 0.6f;

    AudioClip stereo_clip{};
    stereo_clip.sample_rate = kSampleRate;
    stereo_clip.channels = 2u;
    stereo_clip.pcm_interleaved.resize(kClipFrames * 2u);
    for (u32 f = 0u; f < kClipFrames; ++f) {
        stereo_clip.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(static_cast<f32>(f) * 0.11f);
        stereo_clip.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(static_cast<f32>(f) * 0.07f);
    }

    // 1. Pitched voice with constant pan across repeated loop wraps.
    SoundWorld pitched{kSampleRate, 2u, 16u, kBlock};
    const VoiceHandle pv = pitched.PlayVoice(&stereo_clip, Vec3{0.0f}, kGain, true);
    REQUIRE(pv.Valid());
    REQUIRE(pitched.SetVoicePan(pv, kPan));
    REQUIRE(pitched.SetVoicePitchRatio(pv, kPitch));
    std::vector<f32> out(kTotalFrames * 2u, 0.0f);
    for (u32 done = 0u; done < kTotalFrames; done += kBlock) {
        pitched.RenderAudioFrames(out.data() + static_cast<usize>(done) * 2u, kBlock, 2u);
    }
    const f32 angle = (kPan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
    const f32 gl = kGain * std::cos(angle);
    const f32 gr = kGain * std::sin(angle);
    f64 pos = 0.0;
    f32 max_pitch_diff = 0.0f;
    for (u32 f = 0u; f < kTotalFrames; ++f) {
        while (pos >= static_cast<f64>(kClipFrames)) pos -= static_cast<f64>(kClipFrames);
        const auto i0 = static_cast<usize>(pos);
        const usize i1 = (i0 + 1u < kClipFrames) ? (i0 + 1u) : 0u;
        const f32 frac = static_cast<f32>(pos - static_cast<f64>(i0));
        const f32 rl = (stereo_clip.pcm_interleaved[i0 * 2u] +
                        (stereo_clip.pcm_interleaved[i1 * 2u] - stereo_clip.pcm_interleaved[i0 * 2u]) * frac) *
                       gl;
        const f32 rr =
            (stereo_clip.pcm_interleaved[i0 * 2u + 1u] +
             (stereo_clip.pcm_interleaved[i1 * 2u + 1u] - stereo_clip.pcm_interleaved[i0 * 2u + 1u]) * frac) *
            gr;
        max_pitch_diff = std::max(max_pitch_diff, std::abs(out[static_cast<usize>(f) * 2u] - rl));
        max_pitch_diff = std::max(max_pitch_diff, std::abs(out[static_cast<usize>(f) * 2u + 1u] - rr));
        pos += static_cast<f64>(kPitch);
    }
    CHECK(max_pitch_diff < 1e-6f);

    // 2. Long multi-block pan ramp matches exact per-sample cos/sin panning.
    SoundWorld ramp{kSampleRate, 2u, 16u, kBlock};
    const VoiceHandle rv = ramp.PlayVoice(&stereo_clip, Vec3{0.0f}, kGain, true);
    REQUIRE(rv.Valid());
    REQUIRE(ramp.SetVoiceAutoPan(rv, -1.0f, 0.0f));
    REQUIRE(ramp.SetVoiceAutoPan(rv, 1.0f, 0.05f)); // 2400 frames
    std::ranges::fill(out, 0.0f);
    for (u32 done = 0u; done < kTotalFrames; done += kBlock) {
        ramp.RenderAudioFrames(out.data() + static_cast<usize>(done) * 2u, kBlock, 2u);
    }
    constexpr u32 kRampFrames = 2400u;
    const f32 pan_step = 2.0f / static_cast<f32>(kRampFrames);
    f32 pan = -1.0f;
    u32 rem = kRampFrames;
    f32 max_ramp_diff = 0.0f;
    for (u32 f = 0u; f < kTotalFrames; ++f) {
        const f32 a = (pan + 1.0f) * (0.25f * std::numbers::pi_v<f32>);
        const usize src = static_cast<usize>(f % kClipFrames) * 2u;
        const f32 rl = stereo_clip.pcm_interleaved[src] * (kGain * std::cos(a));
        const f32 rr = stereo_clip.pcm_interleaved[src + 1u] * (kGain * std::sin(a));
        max_ramp_diff = std::max(max_ramp_diff, std::abs(out[static_cast<usize>(f) * 2u] - rl));
        max_ramp_diff = std::max(max_ramp_diff, std::abs(out[static_cast<usize>(f) * 2u + 1u] - rr));
        if (rem > 0u) {
            --rem;
            pan = (rem == 0u) ? 1.0f : (pan + pan_step);
        }
    }
    CHECK(max_ramp_diff < 1e-6f);
}

struct ConstSynthState {
    f32 left = 0.0f;
    f32 right = 0.0f;
};

extern "C" void ConstSynthRender(void* userdata, float* out_interleaved, u32 frames, u32 channels, u32) {
    const auto* st = static_cast<const ConstSynthState*>(userdata);
    for (u32 f = 0u; f < frames; ++f) {
        out_interleaved[static_cast<usize>(f) * channels] = st->left;
        if (channels > 1u) out_interleaved[static_cast<usize>(f) * channels + 1u] = st->right;
    }
}

AudioSynthNode MakeConstSynthNode(const char* id, ConstSynthState& state) noexcept {
    AudioSynthNode node{};
    node.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    node.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    node.node_id = id;
    node.userdata = &state;
    node.render_fn = &ConstSynthRender;
    return node;
}

TEST_CASE("audio_test: multi_bus_synth_nodes_mix_concurrently_without_overwriting") {
    SoundWorld eng{48000u, 2u, 16u, 256u};
    ConstSynthState movie_st{0.10f, 0.05f};
    ConstSynthState playlist_st{0.20f, 0.15f};
    ConstSynthState game_st{0.30f, 0.25f};

    const SynthBusHandle movie_bus = eng.AttachSynthBus(MakeConstSynthNode("movie", movie_st));
    const SynthBusHandle playlist_bus = eng.AttachSynthBus(MakeConstSynthNode("playlist", playlist_st));
    SynthBusHandle game_bus{};
    REQUIRE(eng.AttachSynthNode(MakeConstSynthNode("game_synth", game_st), &game_bus));
    REQUIRE(movie_bus.Valid());
    REQUIRE(playlist_bus.Valid());
    REQUIRE(game_bus.Valid());

    std::vector<f32> buf(128u * 2u, 0.0f);
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_rt_allocs.store(0, std::memory_order_release);
    g_in_rt_audio = true;
#endif
    eng.RenderAudioFrames(buf.data(), 128u, 2u);
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    REQUIRE(g_rt_allocs.load(std::memory_order_acquire) == 0u);
#endif
    CHECK(eng.ActiveSynthBusCount() == 3u);
    CHECK(std::abs(buf[0] - 0.60f) < 1e-5f);
    CHECK(std::abs(buf[1] - 0.45f) < 1e-5f);

    // Re-attaching the same logical node_id replaces in-place without leaking bus slots.
    ConstSynthState movie_v2{0.05f, 0.02f};
    const SynthBusHandle movie_bus_v2 = eng.AttachSynthBus(MakeConstSynthNode("movie", movie_v2));
    REQUIRE(movie_bus_v2.Valid());
    REQUIRE(eng.SetSynthBusGain(playlist_bus, 0.5f));
    eng.RenderAudioFrames(buf.data(), 128u, 2u);
    CHECK(eng.ActiveSynthBusCount() == 3u);
    CHECK(std::abs(buf[0] - (0.05f + 0.10f + 0.30f)) < 1e-5f);
    CHECK(std::abs(buf[1] - (0.02f + 0.075f + 0.25f)) < 1e-5f);

    // Detaching one bus leaves the other two buses running cleanly.
    REQUIRE(eng.DetachSynthBus(movie_bus_v2));
    eng.RenderAudioFrames(buf.data(), 128u, 2u);
    CHECK(eng.ActiveSynthBusCount() == 2u);
    CHECK(std::abs(buf[0] - (0.10f + 0.30f)) < 1e-5f);
    CHECK(std::abs(buf[1] - (0.075f + 0.25f)) < 1e-5f);

    // DetachSynthNode() detaches all buses.
    REQUIRE(eng.DetachSynthNode());
    eng.RenderAudioFrames(buf.data(), 128u, 2u);
    CHECK(eng.ActiveSynthBusCount() == 0u);
    CHECK(std::abs(buf[0]) < 1e-6f);
    CHECK(std::abs(buf[1]) < 1e-6f);
}

TEST_CASE("audio_test: stop_voice_and_stop_all_deterministic_cleanup") {
    AudioClip clip_a{};
    clip_a.sample_rate = 48000u;
    clip_a.channels = 1u;
    clip_a.pcm_interleaved.assign(256u, 0.5f);

    AudioClip clip_b{};
    clip_b.sample_rate = 48000u;
    clip_b.channels = 1u;
    clip_b.pcm_interleaved.assign(256u, 0.25f);

    SoundWorld eng{48000u, 2u, 16u, 256u};
    ConstSynthState synth_st{0.1f, 0.1f};
    REQUIRE(eng.AttachSynthNode(MakeConstSynthNode("persist_bus", synth_st)));
    eng.SetReverbEnabled(true);

    const VoiceHandle h1 = eng.PlayVoice(&clip_a, Vec3{0.0f}, 1.0f, true);
    const VoiceHandle h2 = eng.PlayVoice(&clip_b, Vec3{0.0f}, 1.0f, true);
    REQUIRE(h1.Valid());
    REQUIRE(h2.Valid());

    std::vector<f32> buf(256u * 2u, 0.0f);
    eng.RenderAudioFrames(buf.data(), 256u, 2u);
    CHECK(eng.MeterSnapshot().active_voices == 2u);

    // StopVoice removes h1 while h2 continues playing.
    CHECK_FALSE(eng.StopVoice(VoiceHandle{}));
    REQUIRE(eng.StopVoice(h1));
    eng.RenderAudioFrames(buf.data(), 256u, 2u);
    CHECK(eng.MeterSnapshot().active_voices == 1u);

    // StopAll stops all voices and resets reverb delay lines deterministically.
    eng.SetReverbEnabled(false);
    REQUIRE(eng.StopAll(false));
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_rt_allocs.store(0, std::memory_order_release);
    g_in_rt_audio = true;
#endif
    eng.RenderAudioFrames(buf.data(), 256u, 2u);
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    REQUIRE(g_rt_allocs.load(std::memory_order_acquire) == 0u);
#endif
    const AudioMeterSnapshot snap = eng.MeterSnapshot();
    CHECK(snap.active_voices == 0u);
    for (const f32 lvl : snap.voice_levels) CHECK(lvl == 0.0f);
    // Synth bus remains attached when detach_synths == false.
    CHECK(eng.ActiveSynthBusCount() == 1u);
    CHECK(std::abs(buf[0] - 0.1f) < 1e-5f);

    // StopAll(true) also detaches synth buses cleanly.
    REQUIRE(eng.StopAll(true));
    eng.RenderAudioFrames(buf.data(), 256u, 2u);
    CHECK(eng.ActiveSynthBusCount() == 0u);
    for (const f32 s : buf) CHECK(std::abs(s) < 1e-6f);
}

TEST_CASE("audio_test: lock_free_rt_trace_ring_drain_and_lost_counter") {
    SoundWorld eng{48000u, 2u, 16u, 256u};
    ConstSynthState synth_st{0.2f, 0.2f};
    REQUIRE(eng.AttachSynthNode(MakeConstSynthNode("trace_bus", synth_st)));
    eng.SetTraceEnabled(true);
    CHECK(eng.TraceEnabled());

    std::vector<f32> buf(64u * 2u, 0.0f);
    constexpr usize kInitialBlocks = 8u;
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_rt_allocs.store(0, std::memory_order_release);
    g_in_rt_audio = true;
#endif
    for (usize i = 0u; i < kInitialBlocks; ++i) {
        eng.RenderAudioFrames(buf.data(), 64u, 2u);
    }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    REQUIRE(g_rt_allocs.load(std::memory_order_acquire) == 0u);
#endif

    std::array<AudioTraceEvent, 32> drained{};
    const usize got = eng.DrainTraceEvents(drained);
    REQUIRE(got == kInitialBlocks);
    CHECK(eng.LostTraceEvents() == 0u);
    for (usize i = 0u; i < got; ++i) {
        CHECK(drained[i].frames == 64u);
        CHECK(drained[i].active_synth_buses == 1u);
        CHECK(drained[i].start_us > 0u);
    }

    // Overflow bounded SPSC trace ring without draining: lost counter tracks exact drops.
    constexpr usize kExtraOverCapacity = 37u;
    constexpr usize kOverflowBlocks = kAudioTraceRingCapacity + kExtraOverCapacity;
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_rt_allocs.store(0, std::memory_order_release);
    g_in_rt_audio = true;
#endif
    for (usize i = 0u; i < kOverflowBlocks; ++i) {
        eng.RenderAudioFrames(buf.data(), 32u, 2u);
    }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    REQUIRE(g_rt_allocs.load(std::memory_order_acquire) == 0u);
#endif

    constexpr usize kUsableRing = kAudioTraceRingCapacity - 1u;
    CHECK(eng.LostTraceEvents() == (kOverflowBlocks - kUsableRing));

    std::vector<AudioTraceEvent> full_drain(kAudioTraceRingCapacity);
    const usize drained_overflow = eng.DrainTraceEvents(full_drain);
    CHECK(drained_overflow == kUsableRing);
    CHECK(eng.DrainTraceEvents(full_drain) == 0u);
    eng.ResetLostTraceEvents();
    CHECK(eng.LostTraceEvents() == 0u);
}

} // namespace
