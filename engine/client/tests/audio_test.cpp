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

TEST_CASE("audio_test: wav_decode, zero_alloc_rt_mix, autovol_autopan_reverb, and sdl_stream") {
    const auto wav = MakeMinimalWav(48000, 2, 1024);
    auto decoded = DecodeAudioMemory(ByteSpan{wav.data(), wav.size()}, 48000, 2);
    REQUIRE((decoded.has_value() && decoded->pcm_interleaved.size() == 1024u * 2u));

    SoundWorld engine{48000, 2, 128, 512};
    SineSynthState synth_state{};
    REQUIRE(engine.AttachSynthNode(MakeSynthNode("test_sine_synth", &synth_state, &SineSynthRender)));
    const VoiceHandle bg = engine.PlayVoice(&(*decoded), Vec3{2.0f, 0.0f, 1.0f}, 0.8f, true);
    REQUIRE(bg.Valid());

    std::atomic<bool> stop{false};
    std::thread producer([&] {
        for (u32 iter = 1u; !stop.load(std::memory_order_acquire); ++iter) {
            (void)engine.SetListener(Vec3{std::sin(static_cast<f32>(iter) * 0.1f), 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f});
            if ((iter & 15u) == 0u) {
                (void)engine.SetVoiceAutoVol(bg, 0.6f, 0.02f);
                (void)engine.SetVoiceAutoPan(bg, 0.5f, 0.02f);
                engine.SetReverbEnabled(((iter >> 4u) & 1u) != 0u);
            }
            std::this_thread::yield();
        }
    });
    constexpr u32 kTotal = 48000u;
    std::vector<f32> out_buf(256u * 2u, 0.0f);
    f64 energy = 0.0;
    {
        RtAllocGuard rt;
        for (u32 done = 0; done < kTotal; done += 256u) {
            engine.RenderAudioFrames(out_buf.data(), std::min(256u, kTotal - done), 2);
            energy += static_cast<f64>(std::abs(out_buf[0])) + static_cast<f64>(std::abs(out_buf[1]));
        }
        RtAllocGuard::AssertZero();
    }
    stop.store(true, std::memory_order_release);
    producer.join();
    REQUIRE((engine.RenderedFrames() == kTotal && engine.XrunCount() == 0u && energy > 1.0));

    // Constant-power panning + AutoVol/AutoPan + Reverb tail.
    const AudioClip dc = MakeConstClip(2560u, 1.0f);
    std::vector<f32> ramp(2400u * 2u, 0.0f);
    SoundWorld pan_eng{48000u, 2u, 16u, 512u};
    const VoiceHandle ph = pan_eng.PlayVoice(&dc, Vec3{0.0f}, 1.0f, false);
    REQUIRE((ph.Valid() && pan_eng.SetVoiceAutoPan(ph, -1.0f, 0.0f) && pan_eng.SetVoiceAutoPan(ph, 1.0f, 0.05f)));
    pan_eng.RenderAudioFrames(ramp.data(), 2400u, 2u);
    CHECK((ramp[0] > 0.99f && std::abs(ramp[1]) < 1e-3f && std::abs(ramp[2400u] - ramp[2401u]) < 1e-2f));

    SoundWorld rev_on{48000u, 2u, 16u, 512u};
    rev_on.SetReverbEnabled(true);
    CHECK(rev_on.ReverbEnabled());
    const AudioClip burst = MakeConstClip(256u, 1.0f);
    const VoiceHandle bh = rev_on.PlayVoice(&burst, Vec3{0.0f}, 1.0f, false);
    REQUIRE(bh.Valid());
    std::vector<f32> dry(256u * 2u), tail(1024u * 2u);
    rev_on.RenderAudioFrames(dry.data(), 256u, 2u);
    rev_on.RenderAudioFrames(tail.data(), 1024u, 2u);
    (void)rev_on.StopVoice(bh);
    f32 pk = 0.0f;
    for (f32 s : tail) pk = std::max(pk, std::abs(s));
    CHECK(pk > 0.05f);

    // SDL output stream dummy driver.
    REQUIRE(engine.OpenOutputStream());
    const auto prev = engine.RenderedFrames();
    for (int i = 0; i < 40 && engine.RenderedFrames() == prev; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK((engine.RenderedFrames() > prev && engine.XrunCount() == 0u));
    engine.CloseOutputStream();
    CHECK_FALSE(engine.IsOutputStreamOpen());
}

TEST_CASE("audio_test: simd_mix_scale_downmix, multi_bus_synth, stop_all, and trace_ring") {
    REQUIRE(AudioSimdTargetName() != nullptr);
    for (const usize frames : {usize{0u}, usize{1u}, usize{7u}, usize{16u}, usize{33u}, usize{256u}}) {
        std::vector<f32> src(frames * 2u, 0.4f), simd(frames * 2u, 0.1f), ref(frames * 2u, 0.1f), mono(frames, 0.5f);
        MixAddStereoSimd(simd.data(), src.data(), frames, 0.65f, 0.35f);
        MixAddMonoToStereoSimd(simd.data(), mono.data(), frames, 0.72f, 0.28f);
        ScaleBufferSimd(simd.data(), frames * 2u, 0.5f);
        for (usize i = 0u; i < frames; ++i) {
            ref[i * 2u] = (ref[i * 2u] + src[i * 2u] * 0.65f + mono[i] * 0.72f) * 0.5f;
            ref[i * 2u + 1u] = (ref[i * 2u + 1u] + src[i * 2u + 1u] * 0.35f + mono[i] * 0.28f) * 0.5f;
            CHECK((std::abs(simd[i * 2u] - ref[i * 2u]) < 1e-5f &&
                   std::abs(simd[i * 2u + 1u] - ref[i * 2u + 1u]) < 1e-5f));
        }
        CHECK(CountAudibleFramesStereoSimd(ref.data(), frames, math::kEpsilon<f32>) == frames);
        DownmixStereoToMonoSimd(simd.data(), frames, 0.8f);
        if (frames > 0u) CHECK(std::abs(simd[0] - 0.5f * (ref[0] + ref[1]) * 0.8f) < 1e-5f);
    }

    // Multi-bus synth mixing + StopAll + RT trace ring overflow.
    SoundWorld eng{48000u, 2u, 16u, 256u};
    ConstSynthState m{0.10f, 0.05f}, pl{0.20f, 0.15f};
    const SynthBusHandle mb = eng.AttachSynthBus(MakeSynthNode("movie", &m, &ConstSynthRender));
    const SynthBusHandle pb = eng.AttachSynthBus(MakeSynthNode("playlist", &pl, &ConstSynthRender));
    REQUIRE((mb.Valid() && pb.Valid() && eng.SetSynthBusGain(pb, 0.5f)));
    std::vector<f32> buf(64u * 2u, 0.0f);
    eng.SetTraceEnabled(true);
    CHECK(eng.TraceEnabled());
    {
        RtAllocGuard rt;
        eng.RenderAudioFrames(buf.data(), 64u, 2u);
        RtAllocGuard::AssertZero();
    }
    CHECK((std::abs(buf[0] - 0.20f) < 1e-5f && std::abs(buf[1] - 0.125f) < 1e-5f));
    CHECK(eng.DetachSynthBus(mb));
    REQUIRE(eng.StopAll(true));
    eng.RenderAudioFrames(buf.data(), 64u, 2u);
    CHECK(eng.ActiveSynthBusCount() == 0u);

    constexpr usize kOverflow = kAudioTraceRingCapacity + 10u;
    for (usize i = 0; i < kOverflow; ++i) eng.RenderAudioFrames(buf.data(), 32u, 2u);
    CHECK(eng.LostTraceEvents() > 0u);
    eng.ResetLostTraceEvents();
    CHECK(eng.LostTraceEvents() == 0u);
    std::vector<AudioTraceEvent> full(kAudioTraceRingCapacity);
    CHECK(eng.DrainTraceEvents(full) == kAudioTraceRingCapacity - 1u);
}

TEST_CASE("AudioDsp: -1.313 dBTP limiter, ImpactDucker hysteresis, and 0-LSB vanilla mastering parity") {
    using core::dsp::ImpactDucker;
    using core::dsp::StereoLookaheadLimiter;

    StereoLookaheadLimiter limiter{};
    limiter.Configure(48000.0f);
    std::vector<f32> out_l(320u), out_r(320u);
    for (usize i = 0u; i < 320u; ++i) {
        const f32 hot = (i < 160u) ? (((i / 2u) % 2u == 0u) ? 2.0f : -2.0f) : 0.0f;
        f32 l = hot, r = hot;
        limiter.ProcessFrame(l, r);
        out_l[i] = l;
        out_r[i] = r;
    }
    f32 max_tp = 0.0f;
    for (usize i = 3u; i < 320u; ++i)
        max_tp = std::max(
            max_tp, StereoLookaheadLimiter::EstimateTruePeak4(out_l[i - 3u], out_l[i - 2u], out_l[i - 1u], out_l[i]));
    CHECK((max_tp > 0.5f && max_tp <= 0.865f));

    ImpactDucker ducker{};
    ducker.Configure(48000.0f);
    f32 gain = 1.0f;
    for (u32 f = 0u; f < 4800u; ++f) ducker.ProcessFrame(0.50f, gain);
    CHECK(gain < 0.50f);
    for (u32 f = 0u; f < 22080u; ++f) ducker.ProcessFrame(0.50f, gain); // hysteresis allows release
    CHECK(gain > 0.75f);
    for (u32 f = 0u; f < 32u; ++f) ducker.ProcessFrame(0.10f, gain); // re-arm below 0.14
    for (u32 f = 0u; f < 1056u; ++f) ducker.ProcessFrame(0.40f, gain);
    CHECK(gain < 0.72f);

    // 0-LSB vanilla parity when mastering disabled + 0 RT allocs when enabled.
    SoundWorld base{48000u, 2u, 16u, 512u}, tested{48000u, 2u, 16u, 512u};
    PhaseSynthState s1{}, s2{};
    REQUIRE((base.AttachSynthNode(MakeSynthNode("p", &s1, &PhaseSynthRender)) &&
             tested.AttachSynthNode(MakeSynthNode("p", &s2, &PhaseSynthRender))));
    std::vector<f32> b1(512u * 2u), b2(512u * 2u);
    base.RenderAudioFrames(b1.data(), 512u, 2u);
    tested.RenderAudioFrames(b2.data(), 512u, 2u);
    CHECK(std::memcmp(b1.data(), b2.data(), b1.size() * sizeof(f32)) == 0);

    tested.SetStudioMastering(true);
    tested.SetAudioDucking(true);
    CHECK((tested.StudioMastering() && tested.AudioDucking()));
    {
        RtAllocGuard rt;
        tested.RenderAudioFrames(b2.data(), 512u, 2u);
        RtAllocGuard::AssertZero("StudioMastering performed RT heap allocations!");
    }
    CHECK(tested.MeterSnapshot().active_voices == 0u);
}

} // namespace
