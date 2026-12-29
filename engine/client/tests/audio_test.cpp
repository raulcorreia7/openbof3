#include <engine/client/audio/audio.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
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
    if (g_in_rt_audio) g_rt_allocs.fetch_add(1, std::memory_order_relaxed);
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

struct RtAllocGuard {
    RtAllocGuard() {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        g_rt_allocs.store(0, std::memory_order_release);
        g_in_rt_audio = true;
#endif
    }
    ~RtAllocGuard() {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        g_in_rt_audio = false;
#endif
    }
    static void AssertZero(const char* msg = "RT audio thread performed heap allocations!") {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        g_in_rt_audio = false;
        REQUIRE_MESSAGE(g_rt_allocs.load(std::memory_order_acquire) == 0u, msg);
#else
        (void)msg;
#endif
    }
};

struct SineSynthState {
    f64 phase = 0.0, freq = 440.0;
};
struct PhaseSynthState {
    u32 frame = 0u;
    bool emit_signal = true;
};
struct ConstSynthState {
    f32 left = 0.0f, right = 0.0f;
};

extern "C" void SineSynthRender(void* ud, float* out, u32 frames, u32 ch, u32 sr) {
    auto* st = static_cast<SineSynthState*>(ud);
    const f64 step = 2.0 * std::numbers::pi * st->freq / static_cast<f64>(sr);
    for (u32 f = 0; f < frames; ++f) {
        const auto s = static_cast<float>(std::sin(st->phase) * 0.25);
        st->phase += step;
        for (u32 c = 0; c < ch; ++c) out[static_cast<usize>(f) * ch + c] = s;
    }
}

extern "C" void PhaseSynthRender(void* ud, float* out, u32 frames, u32 ch, u32) {
    auto* st = static_cast<PhaseSynthState*>(ud);
    if (st->emit_signal) {
        for (u32 f = 0; f < frames; ++f) {
            const f32 t = static_cast<f32>(st->frame + f);
            for (u32 c = 0; c < ch; ++c)
                out[static_cast<usize>(f) * ch + c] = std::sin(t * (c == 0u ? 0.07f : 0.11f)) * 0.4f;
        }
    }
    st->frame += frames;
}

extern "C" void ConstSynthRender(void* ud, float* out, u32 frames, u32 ch, u32) {
    const auto* st = static_cast<const ConstSynthState*>(ud);
    for (u32 f = 0u; f < frames; ++f) {
        out[static_cast<usize>(f) * ch] = st->left;
        if (ch > 1u) out[static_cast<usize>(f) * ch + 1u] = st->right;
    }
}

AudioSynthNode MakeSynthNode(const char* id, void* ud, AudioSynthRenderFn fn) noexcept {
    return AudioSynthNode{ENGINE_AUDIO_SYNTH_ABI_VERSION, static_cast<u32>(sizeof(AudioSynthNode)), id, ud, fn};
}

AudioClip MakeConstClip(u32 frames, f32 val, u32 ch = 1u, u32 sr = 48000u) {
    AudioClip c{};
    c.sample_rate = sr;
    c.channels = ch;
    c.pcm_interleaved.assign(static_cast<usize>(frames) * ch, val);
    return c;
}

std::vector<byte> MakeMinimalWav(u32 sr, u16 ch, u32 frames) {
    const u32 data_bytes = frames * ch * sizeof(i16);
    const u16 align = static_cast<u16>(ch * 2u);
    std::vector<byte> buf;
    buf.reserve(44u + data_bytes);
    auto put_str = [&](std::string_view s) {
        for (char c : s) buf.push_back(static_cast<byte>(c));
    };
    put_str("RIFF");
    fixtures::AppendLe32(buf, 36u + data_bytes);
    put_str("WAVEfmt ");
    fixtures::AppendLe32(buf, 16u);
    fixtures::AppendLe16(buf, 1u);
    fixtures::AppendLe16(buf, ch);
    fixtures::AppendLe32(buf, sr);
    fixtures::AppendLe32(buf, sr * align);
    fixtures::AppendLe16(buf, align);
    fixtures::AppendLe16(buf, 16u);
    put_str("data");
    fixtures::AppendLe32(buf, data_bytes);
    for (u32 f = 0; f < frames; ++f) {
        const auto s = static_cast<u16>(static_cast<i16>(std::sin(static_cast<f64>(f) * 0.1) * 12000.0));
        for (u16 c = 0; c < ch; ++c) fixtures::AppendLe16(buf, s);
    }
    return buf;
}

TEST_CASE("audio_test: wav_decode_10s_lock_free_mix_and_autovol_autopan_reverb") {
    const auto wav = MakeMinimalWav(48000, 2, 4800);
    auto decoded = DecodeAudioMemory(ByteSpan{wav.data(), wav.size()}, 48000, 2);
    REQUIRE((decoded.has_value() && decoded->pcm_interleaved.size() == 4800u * 2u));

    SoundWorld engine{48000, 2, 128, 512};
    SineSynthState synth_state{};
    REQUIRE(engine.AttachSynthNode(MakeSynthNode("test_sine_synth", &synth_state, &SineSynthRender)));
    const VoiceHandle bg = engine.PlayVoice(&(*decoded), Vec3{2.0f, 0.0f, 1.0f}, 0.8f, true);
    REQUIRE(bg.Valid());

    std::atomic<bool> stop{false};
    std::thread producer([&] {
        f32 x = 0.0f;
        for (u32 iter = 1u; !stop.load(std::memory_order_acquire); ++iter, x += 0.1f) {
            (void)engine.SetListener(Vec3{std::sin(x), 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f});
            if ((iter & 31u) == 0u) {
                (void)engine.SetVoiceAutoVol(bg, 0.6f + 0.2f * std::sin(x), 0.02f);
                (void)engine.SetVoiceAutoPan(bg, std::sin(x), 0.02f);
                engine.SetReverbEnabled(((iter >> 5u) & 1u) != 0u);
            }
            std::this_thread::yield();
        }
    });

    constexpr u32 kTotal = 48000u * 10u;
    constexpr u32 kBlock = 256u;
    std::vector<f32> out_buf(kBlock * 2u, 0.0f);
    f64 energy = 0.0;
    {
        RtAllocGuard rt;
        for (u32 done = 0; done < kTotal; done += kBlock) {
            engine.RenderAudioFrames(out_buf.data(), std::min(kBlock, kTotal - done), 2);
            energy += static_cast<f64>(std::abs(out_buf[0])) + static_cast<f64>(std::abs(out_buf[1]));
        }
        RtAllocGuard::AssertZero();
    }
    stop.store(true, std::memory_order_release);
    producer.join();
    REQUIRE((engine.RenderedFrames() == kTotal && engine.XrunCount() == 0u && energy > 10.0));

    // Zero-alloc AutoVol, AutoPan, and Reverb enable/disable.
    const AudioClip dc = MakeConstClip(4800u, 1.0f);
    const AudioClip burst = MakeConstClip(256u, 1.0f);
    std::vector<f32> ramp_buf(2400u * 2u, 0.0f);
    std::vector<f32> hold_buf(64u * 2u, 0.0f);
    std::vector<f32> dry_buf(256u * 2u, 0.0f);
    std::vector<f32> tail_buf(1024u * 2u, 0.0f);
    const f32 center = std::sqrt(0.5f);

    SoundWorld vol_eng{48000u, 2u, 16u, 512u};
    SoundWorld pan_eng{48000u, 2u, 16u, 512u};
    SoundWorld rev_off{48000u, 2u, 16u, 512u};
    SoundWorld rev_on{48000u, 2u, 16u, 512u};
    CHECK_FALSE(vol_eng.SetVoiceAutoVol(VoiceHandle{}, 0.5f, 0.05f));
    const VoiceHandle vh = vol_eng.PlayVoice(&dc, Vec3{0.0f}, 1.0f, false);
    REQUIRE((vh.Valid() && vol_eng.SetVoiceAutoVol(vh, 0.2f, 0.05f)));

    CHECK_FALSE(pan_eng.SetVoiceAutoPan(VoiceHandle{}, 0.0f, 0.05f));
    const VoiceHandle ph = pan_eng.PlayVoice(&dc, Vec3{0.0f}, 1.0f, false);
    REQUIRE((ph.Valid() && pan_eng.SetVoiceAutoPan(ph, -1.0f, 0.0f) && pan_eng.SetVoiceAutoPan(ph, 1.0f, 0.05f)));

    CHECK_FALSE(rev_off.ReverbEnabled());
    REQUIRE(rev_off.PlayClip(&burst, Vec3{0.0f}, 1.0f, false));
    rev_on.SetReverbEnabled(true);
    CHECK(rev_on.ReverbEnabled());
    REQUIRE(rev_on.PlayClip(&burst, Vec3{0.0f}, 1.0f, false));

    f32 vol_start = 0;
    f32 vol_mid = 0;
    f32 vol_end = 0;
    f32 vol_hold = 0;
    f32 pan_sl = 0;
    f32 pan_sr = 0;
    f32 pan_ml = 0;
    f32 pan_mr = 0;
    f32 pan_el = 0;
    f32 pan_er = 0;
    f32 rev_off_pk = 0;
    f32 rev_on_l = 0;
    f32 rev_on_r = 0;
    f32 rev_post_pk = 0;
    {
        RtAllocGuard rt;
        vol_eng.RenderAudioFrames(ramp_buf.data(), 2400u, 2u);
        vol_eng.RenderAudioFrames(hold_buf.data(), 64u, 2u);
        vol_start = ramp_buf[0];
        vol_mid = ramp_buf[2400u];
        vol_end = ramp_buf[4798u];
        vol_hold = hold_buf[0];

        pan_eng.RenderAudioFrames(ramp_buf.data(), 2400u, 2u);
        pan_eng.RenderAudioFrames(hold_buf.data(), 64u, 2u);
        pan_sl = ramp_buf[0];
        pan_sr = ramp_buf[1];
        pan_ml = ramp_buf[2400u];
        pan_mr = ramp_buf[2401u];
        pan_el = hold_buf[0];
        pan_er = hold_buf[1];

        rev_off.RenderAudioFrames(dry_buf.data(), 256u, 2u);
        rev_off.RenderAudioFrames(tail_buf.data(), 1024u, 2u);
        for (f32 s : tail_buf) rev_off_pk = std::max(rev_off_pk, std::abs(s));

        rev_on.RenderAudioFrames(dry_buf.data(), 256u, 2u);
        rev_on.RenderAudioFrames(tail_buf.data(), 1024u, 2u);
        for (usize i = 0; i < tail_buf.size(); i += 2u) {
            rev_on_l = std::max(rev_on_l, std::abs(tail_buf[i]));
            rev_on_r = std::max(rev_on_r, std::abs(tail_buf[i + 1u]));
        }
        rev_on.SetReverbEnabled(false);
        rev_on.RenderAudioFrames(tail_buf.data(), 1024u, 2u);
        rev_on.RenderAudioFrames(tail_buf.data(), 1024u, 2u);
        for (f32 s : tail_buf) rev_post_pk = std::max(rev_post_pk, std::abs(s));
        RtAllocGuard::AssertZero("AutoVol/AutoPan/Reverb performed RT heap allocations!");
    }

    CHECK((std::abs(vol_start - center) < 1e-3f && std::abs(vol_mid - 0.6f * center) < 2e-3f &&
           std::abs(vol_end - 0.2f * center) < 2e-3f && std::abs(vol_hold - 0.2f * center) < 1e-3f &&
           vol_start > vol_mid && vol_mid > vol_end));
    CHECK((pan_sl > 0.99f && std::abs(pan_sr) < 1e-3f && std::abs(pan_ml - pan_mr) < 1e-2f &&
           std::abs(pan_el) < 1e-3f && pan_er > 0.99f));
    CHECK(
        (!rev_on.ReverbEnabled() && rev_off_pk < 1e-6f && rev_on_l > 0.05f && rev_on_r > 0.05f && rev_post_pk < 1e-6f));
}

TEST_CASE("audio_test: sdl_audio_stream_callback_dummy_driver") {
    SoundWorld engine{48000, 2, 64, 512};
    SoundWorld other{48000, 2, 64, 512};
    SineSynthState st{};
    REQUIRE(engine.AttachSynthNode(MakeSynthNode("sdl_stream_sine", &st, &SineSynthRender)));
    REQUIRE(engine.OpenOutputStream());
    CHECK(engine.IsOutputStreamOpen());
    auto wait_frames = [](const SoundWorld& w) {
        const auto prev = w.RenderedFrames();
        for (int i = 0; i < 40 && w.RenderedFrames() == prev; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(w.RenderedFrames() > prev);
    };
    wait_frames(engine);
    CHECK((engine.AudibleFrames() > 0u && engine.XrunCount() == 0u));
    REQUIRE(other.OpenOutputStream());
    engine.CloseOutputStream();
    CHECK_FALSE(engine.IsOutputStreamOpen());
    wait_frames(other);
}

TEST_CASE("audio_test: constant_power_panning_and_mono_spatialization") {
    const AudioClip mono = MakeConstClip(64u, 1.0f);
    std::vector<f32> out(64u * 2u, 0.0f);
    {
        SoundWorld eng{48000u, 2u, 16u, 128u};
        REQUIRE((eng.SetListener(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}) && eng.PlayClip(&mono, Vec3{0.0f}, 1.0f, false)));
        eng.RenderAudioFrames(out.data(), 64u, 2u);
        const f32 exp = std::sqrt(0.5f);
        CHECK((std::abs(out[0] - exp) < 1e-4f && std::abs(out[1] - exp) < 1e-4f));
    }
    {
        SoundWorld eng{48000u, 2u, 16u, 128u};
        REQUIRE((eng.SetListener(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}) &&
                 eng.PlayClip(&mono, Vec3{10.0f, 0.0f, 0.0f}, 1.0f, false)));
        eng.RenderAudioFrames(out.data(), 64u, 2u);
        CHECK((std::abs(out[0]) < 1e-4f && out[1] > 0.45f));
    }
}

struct RefReverb {
    static constexpr usize kDelay = 2048u, kMask = kDelay - 1u, kDelayL = 557u, kDelayR = 677u;
    static constexpr f32 kWetMax = 0.35f, kFeedback = 0.55f, kDamp = 0.30f;
    std::vector<f32> dl = std::vector<f32>(kDelay, 0.0f), dr = std::vector<f32>(kDelay, 0.0f);
    usize cur = 0u;
    f32 lp_l = 0.0f, lp_r = 0.0f, wet = 0.0f;
    bool active = false;

    void Process(f32* buf, u32 frames, u32 ch, bool on, u32 sr) {
        if (!on && !active) return;
        if (on) active = true;
        const f32 step = kWetMax / std::max(1.0f, static_cast<f32>(sr) * 0.01f);
        const f32 tgt = on ? kWetMax : 0.0f;
        for (u32 f = 0; f < frames; ++f) {
            f32* out = buf + static_cast<usize>(f) * ch;
            wet = wet < tgt ? std::min(tgt, wet + step) : std::max(tgt, wet - step);
            const f32 del_l = dl[(cur + kDelay - kDelayL) & kMask];
            const f32 del_r = dr[(cur + kDelay - kDelayR) & kMask];
            lp_l = del_l * (1.0f - kDamp) + lp_l * kDamp;
            lp_r = del_r * (1.0f - kDamp) + lp_r * kDamp;
            if (std::abs(lp_l) < 1e-15f) lp_l = 0.0f;
            if (std::abs(lp_r) < 1e-15f) lp_r = 0.0f;
            if (ch == 2u) {
                const f32 dry_l = out[0];
                const f32 dry_r = out[1];
                dl[cur] = (on ? dry_l : 0.0f) + lp_l * kFeedback;
                dr[cur] = (on ? dry_r : 0.0f) + lp_r * kFeedback;
                out[0] = dry_l + del_l * wet;
                out[1] = dry_r + del_r * wet;
            } else {
                const f32 dry = out[0];
                const f32 wm = 0.5f * (del_l + del_r) * wet;
                dl[cur] = (on ? dry : 0.0f) + lp_l * kFeedback;
                dr[cur] = (on ? dry : 0.0f) + lp_r * kFeedback;
                for (u32 c = 0; c < ch; ++c) out[c] += wm;
            }
            cur = (cur + 1u) & kMask;
        }
        if (!on && wet <= 0.0f) {
            std::ranges::fill(dl, 0.0f);
            std::ranges::fill(dr, 0.0f);
            lp_l = lp_r = wet = 0.0f;
            cur = 0u;
            active = false;
        }
    }
};

TEST_CASE("audio_test: reverb_scalar_reference_parity_and_wrap_boundaries") {
    constexpr u32 kSr = 48000u;
    constexpr u32 kBlocks[] = {13u, 256u, 300u, 557u, 677u, 512u, 1024u, 777u, 600u, 512u, 512u, 512u};
    for (const u32 ch : {1u, 2u}) {
        SoundWorld eng{kSr, ch, 16u, 1024u};
        PhaseSynthState eng_st{};
        PhaseSynthState ref_st{};
        REQUIRE(eng.AttachSynthNode(MakeSynthNode("reverb_parity_synth", &eng_st, &PhaseSynthRender)));
        RefReverb ref{};
        std::vector<f32> eb(1024u * ch);
        std::vector<f32> rb(1024u * ch);
        f32 max_diff = 0.0f;
        f32 post_pk = 0.0f;
        u32 total = 0u;
        {
            RtAllocGuard rt;
            for (usize i = 0; i < std::size(kBlocks); ++i) {
                const u32 n = kBlocks[i];
                const bool on = i < 8u;
                eng_st.emit_signal = ref_st.emit_signal = i < 10u;
                eng.SetReverbEnabled(on);
                std::ranges::fill(eb, 0.0f);
                std::ranges::fill(rb, 0.0f);
                eng.RenderAudioFrames(eb.data(), n, ch);
                PhaseSynthRender(&ref_st, rb.data(), n, ch, kSr);
                ref.Process(rb.data(), n, ch, on, kSr);
                for (usize s = 0; s < static_cast<usize>(n) * ch; ++s) {
                    max_diff = std::max(max_diff, std::abs(eb[s] - rb[s]));
                    if (i >= 10u) post_pk = std::max(post_pk, std::abs(eb[s]));
                }
                total += n;
            }
            RtAllocGuard::AssertZero("Reverb parity test performed RT heap allocations!");
        }
        REQUIRE(total > 4096u);
        CHECK((max_diff < 1e-6f && post_pk < 1e-6f));
    }
}

TEST_CASE("audio_test: gain_ramp_pitched_pan_and_long_pan_ramp_trig_parity") {
    constexpr u32 kSr = 48000u;
    auto make_stereo = [&](u32 n, f32 fl, f32 fr) {
        AudioClip c{};
        c.sample_rate = kSr;
        c.channels = 2u;
        c.pcm_interleaved.resize(n * 2u);
        for (u32 f = 0; f < n; ++f) {
            c.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(static_cast<f32>(f) * fl);
            c.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(static_cast<f32>(f) * fr);
        }
        return c;
    };

    // 1. Gain-only ramp at constant pan.
    {
        const auto clip = make_stereo(1024u, 0.09f, 0.05f);
        SoundWorld eng{kSr, 2u, 16u, 1024u};
        const VoiceHandle vh = eng.PlayVoice(&clip, Vec3{0.0f}, 0.9f, false);
        REQUIRE((vh.Valid() && eng.SetVoiceAutoPan(vh, 0.37f, 0.0f) && eng.SetVoiceAutoVol(vh, 0.15f, 0.015f)));
        std::vector<f32> out(1024u * 2u, 0.0f);
        eng.RenderAudioFrames(out.data(), 1024u, 2u);
        const u32 rf = static_cast<u32>(std::round(0.015 * kSr));
        const f32 step = (0.15f - 0.9f) / static_cast<f32>(rf);
        const f32 ang = 1.37f * 0.25f * std::numbers::pi_v<f32>;
        f32 gain = 0.9f;
        f32 diff = 0.0f;
        for (u32 f = 0, rem = rf; f < 1024u; ++f) {
            const usize off = static_cast<usize>(f) * 2u;
            diff = std::max({diff, std::abs(out[off] - clip.pcm_interleaved[off] * gain * std::cos(ang)),
                             std::abs(out[off + 1u] - clip.pcm_interleaved[off + 1u] * gain * std::sin(ang))});
            if (rem > 0u) gain = (--rem == 0u) ? 0.15f : (gain + step);
        }
        CHECK(diff < 1e-5f);
    }

    // 2. Pitched looping voice + 3. Long multi-block pan ramp.
    const auto clip = make_stereo(256u, 0.11f, 0.07f);
    constexpr u32 kTotal = 4096u;
    constexpr u32 kBlk = 512u;
    std::vector<f32> out(kTotal * 2u, 0.0f);
    {
        SoundWorld eng{kSr, 2u, 16u, kBlk};
        const VoiceHandle pv = eng.PlayVoice(&clip, Vec3{0.0f}, 0.6f, true);
        REQUIRE((pv.Valid() && eng.SetVoicePan(pv, -0.31f) && eng.SetVoicePitchRatio(pv, 1.05f)));
        for (u32 d = 0; d < kTotal; d += kBlk) eng.RenderAudioFrames(out.data() + static_cast<usize>(d) * 2u, kBlk, 2u);
        const f32 ang = (-0.31f + 1.0f) * 0.25f * std::numbers::pi_v<f32>;
        const f32 gl = 0.6f * std::cos(ang);
        const f32 gr = 0.6f * std::sin(ang);
        f64 pos = 0.0;
        f32 diff = 0.0f;
        for (u32 f = 0; f < kTotal; ++f, pos += static_cast<f64>(1.05f)) {
            while (pos >= 256.0) pos -= 256.0;
            const auto i0 = static_cast<usize>(pos);
            const usize i1 = (i0 + 1u < 256u) ? (i0 + 1u) : 0u;
            const f32 fr = static_cast<f32>(pos - static_cast<f64>(i0));
            const f32 rl =
                (clip.pcm_interleaved[i0 * 2u] + (clip.pcm_interleaved[i1 * 2u] - clip.pcm_interleaved[i0 * 2u]) * fr) *
                gl;
            const f32 rr = (clip.pcm_interleaved[i0 * 2u + 1u] +
                            (clip.pcm_interleaved[i1 * 2u + 1u] - clip.pcm_interleaved[i0 * 2u + 1u]) * fr) *
                           gr;
            diff = std::max({diff, std::abs(out[static_cast<usize>(f) * 2u] - rl),
                             std::abs(out[static_cast<usize>(f) * 2u + 1u] - rr)});
        }
        CHECK(diff < 1e-6f);
    }
    {
        SoundWorld eng{kSr, 2u, 16u, kBlk};
        const VoiceHandle rv = eng.PlayVoice(&clip, Vec3{0.0f}, 0.6f, true);
        REQUIRE((rv.Valid() && eng.SetVoiceAutoPan(rv, -1.0f, 0.0f) && eng.SetVoiceAutoPan(rv, 1.0f, 0.05f)));
        std::ranges::fill(out, 0.0f);
        for (u32 d = 0; d < kTotal; d += kBlk) eng.RenderAudioFrames(out.data() + static_cast<usize>(d) * 2u, kBlk, 2u);
        f32 pan = -1.0f;
        f32 diff = 0.0f;
        for (u32 f = 0, rem = 2400u; f < kTotal; ++f) {
            const f32 a = (pan + 1.0f) * 0.25f * std::numbers::pi_v<f32>;
            const usize src = static_cast<usize>(f % 256u) * 2u;
            diff = std::max(
                {diff, std::abs(out[static_cast<usize>(f) * 2u] - clip.pcm_interleaved[src] * 0.6f * std::cos(a)),
                 std::abs(out[static_cast<usize>(f) * 2u + 1u] - clip.pcm_interleaved[src + 1u] * 0.6f * std::sin(a))});
            if (rem > 0u) pan = (--rem == 0u) ? 1.0f : (pan + 2.0f / 2400.0f);
        }
        CHECK(diff < 1e-6f);
    }
}

TEST_CASE("audio_test: simd_mix_scale_downmix_and_audible_parity") {
    const char* target = AudioSimdTargetName();
    REQUIRE((target != nullptr && std::strlen(target) > 0u));

    std::vector<f32> guard(8u, 3.25f);
    MixAddStereoSimd(nullptr, guard.data(), 4u, 0.5f, 0.5f);
    MixAddStereoSimd(guard.data(), nullptr, 4u, 0.5f, 0.5f);
    MixAddStereoSimd(nullptr, nullptr, 0u, 0.5f, 0.5f);
    MixAddStereoSimd(guard.data(), guard.data(), 0u, 0.5f, 0.5f);
    for (f32 s : guard) CHECK(s == 3.25f);

    constexpr usize kCounts[] = {0u, 1u, 2u, 3u, 4u, 7u, 8u, 15u, 16u, 17u, 31u, 32u, 33u, 256u, 1025u, 4096u};
    constexpr std::pair<f32, f32> kGains[] = {{0, 0},          {1, 1},           {0.65f, 0.35f},
                                              {-0.75f, 0.25f}, {0.125f, -1.25f}, {-0.5f, -0.875f}};
    for (usize frames : kCounts) {
        std::vector<f32> src(frames * 2u);
        std::vector<f32> base(frames * 2u);
        for (usize i = 0; i < frames; ++i) {
            const f32 t = static_cast<f32>(i);
            src[i * 2u] = std::sin(t * 0.13f) * 0.9f;
            src[i * 2u + 1u] = std::cos(t * 0.07f) * 0.85f;
            base[i * 2u] = std::cos(t * 0.03f) * 0.4f - 0.15f;
            base[i * 2u + 1u] = std::sin(t * 0.05f) * 0.3f + 0.2f;
        }
        for (const auto& [gl, gr] : kGains) {
            auto simd = base;
            auto ref = base;
            MixAddStereoSimd(simd.data(), src.data(), frames, gl, gr);
            f32 diff = 0.0f;
            for (usize f = 0; f < frames; ++f) {
                ref[f * 2u] += src[f * 2u] * gl;
                ref[f * 2u + 1u] += src[f * 2u + 1u] * gr;
                diff = std::max(
                    {diff, std::abs(simd[f * 2u] - ref[f * 2u]), std::abs(simd[f * 2u + 1u] - ref[f * 2u + 1u])});
            }
            CHECK_MESSAGE(diff < 1e-6f, "SIMD parity mismatch at frames=", frames, " target=", target);
        }
    }

    for (usize frames = 0u; frames <= 67u; ++frames) {
        std::vector<f32> mono(frames);
        std::vector<f32> simd(frames * 2u);
        std::vector<f32> ref(frames * 2u);
        for (usize i = 0u; i < frames; ++i) {
            mono[i] = std::sin(static_cast<f32>(i) * 0.21f) * 0.6f;
            simd[i * 2u] = ref[i * 2u] = (i % 5u == 0u) ? 0.0f : std::cos(static_cast<f32>(i) * 0.13f);
            simd[i * 2u + 1u] = ref[i * 2u + 1u] = (i % 5u == 0u) ? 0.0f : -std::sin(static_cast<f32>(i) * 0.09f);
        }
        MixAddMonoToStereoSimd(simd.data(), mono.data(), frames, 0.72f, 0.28f);
        for (usize i = 0u; i < frames; ++i) {
            ref[i * 2u] += mono[i] * 0.72f;
            ref[i * 2u + 1u] += mono[i] * 0.28f;
        }
        for (usize s = 0u; s < frames * 2u; ++s) CHECK(std::abs(simd[s] - ref[s]) < 1e-5f);

        ScaleBufferSimd(simd.data(), frames * 2u, 0.65f);
        for (f32& s : ref) s *= 0.65f;
        for (usize s = 0u; s < frames * 2u; ++s) CHECK(std::abs(simd[s] - ref[s]) < 1e-5f);

        u32 audible = 0u;
        for (usize i = 0u; i < frames; ++i)
            if (!math::NearZero(ref[i * 2u]) || !math::NearZero(ref[i * 2u + 1u])) ++audible;
        CHECK(CountAudibleFramesStereoSimd(ref.data(), frames, math::kEpsilon<f32>) == audible);

        DownmixStereoToMonoSimd(simd.data(), frames, 0.8f);
        for (usize i = 0u; i < frames; ++i) {
            const f32 mid = 0.5f * (ref[i * 2u] + ref[i * 2u + 1u]) * 0.8f;
            CHECK((std::abs(simd[i * 2u] - mid) < 1e-5f && std::abs(simd[i * 2u + 1u] - mid) < 1e-5f));
        }
    }
}

TEST_CASE("audio_test: multi_bus_synth_stop_voice_stop_all_and_trace_ring") {
    // 1. Multi-bus synth mixing, in-place replacement, gain, detach.
    {
        SoundWorld eng{48000u, 2u, 16u, 256u};
        ConstSynthState m{0.10f, 0.05f};
        ConstSynthState pl{0.20f, 0.15f};
        ConstSynthState g{0.30f, 0.25f};
        ConstSynthState m2{0.05f, 0.02f};
        const SynthBusHandle mb = eng.AttachSynthBus(MakeSynthNode("movie", &m, &ConstSynthRender));
        const SynthBusHandle pb = eng.AttachSynthBus(MakeSynthNode("playlist", &pl, &ConstSynthRender));
        SynthBusHandle gb{};
        REQUIRE((eng.AttachSynthNode(MakeSynthNode("game_synth", &g, &ConstSynthRender), &gb) && mb.Valid() &&
                 pb.Valid() && gb.Valid()));

        std::vector<f32> buf(128u * 2u, 0.0f);
        {
            RtAllocGuard rt;
            eng.RenderAudioFrames(buf.data(), 128u, 2u);
            RtAllocGuard::AssertZero();
        }
        CHECK(
            (eng.ActiveSynthBusCount() == 3u && std::abs(buf[0] - 0.60f) < 1e-5f && std::abs(buf[1] - 0.45f) < 1e-5f));

        const SynthBusHandle mb2 = eng.AttachSynthBus(MakeSynthNode("movie", &m2, &ConstSynthRender));
        REQUIRE((mb2.Valid() && eng.SetSynthBusGain(pb, 0.5f)));
        eng.RenderAudioFrames(buf.data(), 128u, 2u);
        CHECK(
            (eng.ActiveSynthBusCount() == 3u && std::abs(buf[0] - 0.45f) < 1e-5f && std::abs(buf[1] - 0.345f) < 1e-5f));

        REQUIRE(eng.DetachSynthBus(mb2));
        eng.RenderAudioFrames(buf.data(), 128u, 2u);
        CHECK(
            (eng.ActiveSynthBusCount() == 2u && std::abs(buf[0] - 0.40f) < 1e-5f && std::abs(buf[1] - 0.325f) < 1e-5f));

        REQUIRE(eng.DetachSynthNode());
        eng.RenderAudioFrames(buf.data(), 128u, 2u);
        CHECK((eng.ActiveSynthBusCount() == 0u && std::abs(buf[0]) < 1e-6f && std::abs(buf[1]) < 1e-6f));
    }

    // 2. StopVoice / StopAll deterministic cleanup.
    {
        const AudioClip a = MakeConstClip(256u, 0.5f);
        const AudioClip b = MakeConstClip(256u, 0.25f);
        SoundWorld eng{48000u, 2u, 16u, 256u};
        ConstSynthState st{0.1f, 0.1f};
        REQUIRE(eng.AttachSynthNode(MakeSynthNode("persist_bus", &st, &ConstSynthRender)));
        eng.SetReverbEnabled(true);
        const VoiceHandle h1 = eng.PlayVoice(&a, Vec3{0.0f}, 1.0f, true);
        const VoiceHandle h2 = eng.PlayVoice(&b, Vec3{0.0f}, 1.0f, true);
        REQUIRE((h1.Valid() && h2.Valid()));
        std::vector<f32> buf(256u * 2u, 0.0f);
        eng.RenderAudioFrames(buf.data(), 256u, 2u);
        CHECK(eng.MeterSnapshot().active_voices == 2u);

        CHECK_FALSE(eng.StopVoice(VoiceHandle{}));
        REQUIRE(eng.StopVoice(h1));
        eng.RenderAudioFrames(buf.data(), 256u, 2u);
        CHECK(eng.MeterSnapshot().active_voices == 1u);

        eng.SetReverbEnabled(false);
        REQUIRE(eng.StopAll(false));
        {
            RtAllocGuard rt;
            eng.RenderAudioFrames(buf.data(), 256u, 2u);
            RtAllocGuard::AssertZero();
        }
        const AudioMeterSnapshot snap = eng.MeterSnapshot();
        CHECK((snap.active_voices == 0u && eng.ActiveSynthBusCount() == 1u && std::abs(buf[0] - 0.1f) < 1e-5f));
        for (f32 lvl : snap.voice_levels) CHECK(lvl == 0.0f);

        REQUIRE(eng.StopAll(true));
        eng.RenderAudioFrames(buf.data(), 256u, 2u);
        CHECK(eng.ActiveSynthBusCount() == 0u);
        for (f32 s : buf) CHECK(std::abs(s) < 1e-6f);
    }

    // 3. Lock-free RT trace ring drain and overflow lost counter.
    {
        SoundWorld eng{48000u, 2u, 16u, 256u};
        ConstSynthState st{0.2f, 0.2f};
        REQUIRE(eng.AttachSynthNode(MakeSynthNode("trace_bus", &st, &ConstSynthRender)));
        eng.SetTraceEnabled(true);
        CHECK(eng.TraceEnabled());

        std::vector<f32> buf(64u * 2u, 0.0f);
        {
            RtAllocGuard rt;
            for (usize i = 0; i < 8u; ++i) eng.RenderAudioFrames(buf.data(), 64u, 2u);
            RtAllocGuard::AssertZero();
        }
        std::array<AudioTraceEvent, 32> drained{};
        REQUIRE(eng.DrainTraceEvents(drained) == 8u);
        CHECK(eng.LostTraceEvents() == 0u);
        for (usize i = 0; i < 8u; ++i)
            CHECK((drained[i].frames == 64u && drained[i].active_synth_buses == 1u && drained[i].start_us > 0u));

        constexpr usize kOverflow = kAudioTraceRingCapacity + 37u;
        constexpr usize kUsable = kAudioTraceRingCapacity - 1u;
        {
            RtAllocGuard rt;
            for (usize i = 0; i < kOverflow; ++i) eng.RenderAudioFrames(buf.data(), 32u, 2u);
            RtAllocGuard::AssertZero();
        }
        CHECK(eng.LostTraceEvents() == (kOverflow - kUsable));
        std::vector<AudioTraceEvent> full(kAudioTraceRingCapacity);
        CHECK((eng.DrainTraceEvents(full) == kUsable && eng.DrainTraceEvents(full) == 0u));
        eng.ResetLostTraceEvents();
        CHECK(eng.LostTraceEvents() == 0u);
    }
}

TEST_CASE("AudioDsp: -1.313 dBTP limiter, ImpactDucker envelope/hysteresis, and SoundWorld mastering parity") {
    using core::dsp::ImpactDucker;
    using core::dsp::StereoLookaheadLimiter;

    // 1. StereoLookaheadLimiter -1.313 dBTP ceiling on hot inter-sample impulses.
    {
        StereoLookaheadLimiter limiter{};
        limiter.Configure(48000.0f);
        limiter.Reset();

        constexpr usize kTotalFrames = 320u;
        std::vector<f32> out_l(kTotalFrames, 0.0f);
        std::vector<f32> out_r(kTotalFrames, 0.0f);
        for (usize i = 0u; i < kTotalFrames; ++i) {
            // Alternating +2, +2, -2, -2 pattern generates strong inter-sample overshoot (>2.4 linear).
            const f32 sign = ((i / 2u) % 2u == 0u) ? 2.0f : -2.0f;
            const f32 hot = (i < 160u) ? sign : 0.0f;
            f32 l = hot;
            f32 r = hot;
            limiter.ProcessFrame(l, r);
            out_l[i] = l;
            out_r[i] = r;
        }

        f32 max_true_peak = 0.0f;
        for (usize i = 3u; i < kTotalFrames; ++i) {
            max_true_peak = std::max(max_true_peak, StereoLookaheadLimiter::EstimateTruePeak4(
                                                        out_l[i - 3u], out_l[i - 2u], out_l[i - 1u], out_l[i]));
            max_true_peak = std::max(max_true_peak, StereoLookaheadLimiter::EstimateTruePeak4(
                                                        out_r[i - 3u], out_r[i - 2u], out_r[i - 1u], out_r[i]));
        }
        CHECK(max_true_peak > 0.5f);
        CHECK(max_true_peak <= 0.865f);

        limiter.Reset();
        f32 zl = 0.0f;
        f32 zr = 0.0f;
        limiter.ProcessFrame(zl, zr);
        CHECK((zl == 0.0f && zr == 0.0f));
    }

    // 2. ImpactDucker 22 ms attack, 100 ms hold, 460 ms release, hysteresis, and clean reset.
    {
        constexpr f32 kSr = 48000.0f;
        ImpactDucker ducker{};
        ducker.Configure(kSr);
        ducker.Reset();

        f32 gain = 1.0f;
        ducker.ProcessFrame(0.0f, gain);
        CHECK(gain == doctest::Approx(1.0f));

        // Trigger sustained impact (0.50 >= 0.28 engage); must NOT retrigger while held above 0.14 rearm.
        constexpr u32 kFrames22Ms = 1056u;
        constexpr u32 kFrames100Ms = 4800u;
        constexpr u32 kFrames460Ms = 22080u;
        f32 gain_at_22ms = 1.0f;
        f32 gain_at_100ms = 1.0f;
        for (u32 f = 0u; f < kFrames100Ms; ++f) {
            ducker.ProcessFrame(0.50f, gain);
            if (f + 1u == kFrames22Ms) gain_at_22ms = gain;
        }
        gain_at_100ms = gain;
        CHECK(gain_at_22ms < 0.72f);
        CHECK(gain_at_22ms > 0.55f);
        CHECK(gain_at_100ms < 0.50f);

        // Keep energy high (0.50 > 0.14 rearm) for 460 ms: hysteresis must allow smooth release without retrigger.
        for (u32 f = 0u; f < kFrames460Ms; ++f) {
            ducker.ProcessFrame(0.50f, gain);
        }
        CHECK(gain > 0.75f);

        // Drop below rearm threshold (0.10 <= 0.14), then re-engage with a fresh impact (0.40 >= 0.28).
        for (u32 f = 0u; f < 32u; ++f) ducker.ProcessFrame(0.10f, gain);
        for (u32 f = 0u; f < kFrames22Ms; ++f) ducker.ProcessFrame(0.40f, gain);
        CHECK(gain < 0.72f);

        ducker.Reset();
        ducker.ProcessFrame(0.0f, gain);
        CHECK(gain == doctest::Approx(1.0f));
    }

    // 3. SoundWorld mastering: 0-LSB parity when disabled, -1.313 dBTP & 0 RT allocs when enabled, clean toggle reset.
    {
        struct HotBurstSynth {
            u32 frame = 0u;
        };
        auto hot_render = [](void* ud, f32* out, u32 frames, u32 ch, u32) noexcept {
            auto* st = static_cast<HotBurstSynth*>(ud);
            for (u32 f = 0u; f < frames; ++f) {
                const u32 idx = st->frame + f;
                const f32 sign = ((idx / 2u) % 2u == 0u) ? 2.0f : -2.0f;
                const f32 v = (idx < 256u) ? sign : 0.0f;
                for (u32 c = 0u; c < ch; ++c) out[static_cast<usize>(f) * ch + c] = v;
            }
            st->frame += frames;
        };

        SoundWorld base{48000u, 2u, 16u, 512u};
        SoundWorld tested{48000u, 2u, 16u, 512u};
        CHECK_FALSE(tested.StudioMastering());
        CHECK_FALSE(tested.AudioDucking());

        PhaseSynthState s_base{};
        PhaseSynthState s_tested{};
        REQUIRE(base.AttachSynthNode(MakeSynthNode("parity_bus", &s_base, &PhaseSynthRender)));
        REQUIRE(tested.AttachSynthNode(MakeSynthNode("parity_bus", &s_tested, &PhaseSynthRender)));

        std::vector<f32> out_base(512u * 2u, 0.0f);
        std::vector<f32> out_tested(512u * 2u, 0.0f);
        base.RenderAudioFrames(out_base.data(), 512u, 2u);
        tested.RenderAudioFrames(out_tested.data(), 512u, 2u);
        CHECK(std::memcmp(out_base.data(), out_tested.data(), out_base.size() * sizeof(f32)) == 0);

        // Enable StudioMastering + AudioDucking and verify zero RT allocs & -1.313 dBTP true-peak ceiling.
        SoundWorld hot_eng{48000u, 2u, 16u, 512u};
        HotBurstSynth hot_st{};
        REQUIRE(hot_eng.AttachSynthNode(MakeSynthNode("hot_bus", &hot_st, +hot_render)));
        hot_eng.SetStudioMastering(true);
        hot_eng.SetAudioDucking(true);
        CHECK((hot_eng.StudioMastering() && hot_eng.AudioDucking()));

        std::vector<f32> hot_out(512u * 2u, 0.0f);
        {
            RtAllocGuard rt;
            hot_eng.RenderAudioFrames(hot_out.data(), 512u, 2u);
            RtAllocGuard::AssertZero("SoundWorld StudioMastering performed RT heap allocations!");
        }
        f32 max_tp = 0.0f;
        for (usize i = 3u; i < 512u; ++i) {
            max_tp = std::max(max_tp,
                              StereoLookaheadLimiter::EstimateTruePeak4(hot_out[(i - 3u) * 2u], hot_out[(i - 2u) * 2u],
                                                                        hot_out[(i - 1u) * 2u], hot_out[i * 2u]));
        }
        CHECK(max_tp > 0.5f);
        CHECK(max_tp <= 0.865f);

        // Toggle mastering on and back off on `tested`: must reset cleanly and match `base` 0-LSB.
        tested.SetStudioMastering(true);
        tested.SetStudioMastering(false);
        base.RenderAudioFrames(out_base.data(), 512u, 2u);
        tested.RenderAudioFrames(out_tested.data(), 512u, 2u);
        CHECK(std::memcmp(out_base.data(), out_tested.data(), out_base.size() * sizeof(f32)) == 0);
    }
}

} // namespace
