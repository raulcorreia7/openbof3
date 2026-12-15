#include <engine/client/audio.hpp>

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
std::atomic<std::uint64_t> g_rt_allocs{0};
} // namespace

#  if defined(__GNUC__) || defined(__clang__)
#    define AUDIO_TEST_NOINLINE __attribute__((noinline))
#  else
#    define AUDIO_TEST_NOINLINE
#  endif

AUDIO_TEST_NOINLINE void* operator new(std::size_t size) {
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
AUDIO_TEST_NOINLINE void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace engine::client;

struct SineSynthState {
    f64 phase = 0.0;
    f64 freq = 440.0;
};

extern "C" void sine_synth_render(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                                  uint32_t sample_rate) {
    auto* st = static_cast<SineSynthState*>(userdata);
    const f64 step = 2.0 * std::numbers::pi * st->freq / static_cast<f64>(sample_rate);
    for (uint32_t f = 0; f < frames; ++f) {
        const auto s = static_cast<float>(std::sin(st->phase) * 0.25);
        st->phase += step;
        for (uint32_t c = 0; c < channels; ++c) {
            out_interleaved[static_cast<usize>(f) * channels + c] = s;
        }
    }
}

std::vector<byte> make_minimal_wav(u32 sample_rate, u16 channels, u32 frames) {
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
    const auto wav = make_minimal_wav(48000, 2, 4800);
    auto decoded = decode_audio_memory(ByteSpan{wav.data(), wav.size()}, 48000, 2);
    REQUIRE_MESSAGE(decoded.has_value(), "miniaudio WAV decode failed");
    REQUIRE_MESSAGE(decoded->pcm_interleaved.size() == 4800u * 2u, "decoded WAV frame count mismatch");

    // 2. Render 10 seconds of 48 kHz stereo audio (480,000 frames) with concurrent game-thread SPSC commands
    AudioEngine engine{48000, 2, 128, 512};
    SineSynthState synth_state{};
    AudioSynthNode synth{};
    synth.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    synth.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    synth.node_id = "test_sine_synth";
    synth.userdata = &synth_state;
    synth.render_fn = &sine_synth_render;

    REQUIRE_MESSAGE(engine.attach_synth_node(synth), "attach_synth_node failed");
    REQUIRE_MESSAGE(engine.play_clip(&(*decoded), Vec3{2.0f, 0.0f, 1.0f}, 0.8f, true), "play_clip failed");

    std::atomic<bool> stop_producer{false};
    std::thread producer([&] {
        f32 x = 0.0f;
        while (!stop_producer.load(std::memory_order_acquire)) {
            x += 0.1f;
            (void)engine.set_listener(Vec3{std::sin(x), 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f});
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
        engine.render_audio_frames(out_buf.data(), n, 2);
        energy += static_cast<f64>(std::abs(out_buf[0])) + static_cast<f64>(std::abs(out_buf[1]));
    }

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_in_rt_audio = false;
    const u64 rt_allocs = g_rt_allocs.load(std::memory_order_acquire);
    REQUIRE_MESSAGE(rt_allocs == 0u, "RT audio thread performed heap allocations!");
#endif

    stop_producer.store(true, std::memory_order_release);
    producer.join();

    REQUIRE_MESSAGE(engine.rendered_frames() == kTotalFrames, "rendered_frames count mismatch");
    REQUIRE_MESSAGE(engine.xrun_count() == 0u, "audio xruns detected");
    REQUIRE_MESSAGE(energy > 10.0, "mixed audio output was silent");
}

TEST_CASE("audio_test: sdl_audio_stream_callback_dummy_driver") {
    AudioEngine engine{48000, 2, 64, 512};
    SineSynthState synth_state{};
    AudioSynthNode synth{};
    synth.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    synth.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    synth.node_id = "sdl_stream_sine";
    synth.userdata = &synth_state;
    synth.render_fn = &sine_synth_render;
    REQUIRE(engine.attach_synth_node(synth));

    REQUIRE_MESSAGE(engine.open_sdl_stream(), "open_sdl_stream failed under SDL_AUDIO_DRIVER=dummy");
    CHECK(engine.is_sdl_stream_open());

    // Wait briefly for the dummy SDL_AudioStream thread to pull frames through our lock-free callback.
    for (int i = 0; i < 40 && engine.rendered_frames() == 0u; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    CHECK(engine.rendered_frames() > 0u);
    CHECK(engine.audible_frames() > 0u);
    CHECK(engine.xrun_count() == 0u);
    engine.close_sdl_stream();
    CHECK(!engine.is_sdl_stream_open());
}

TEST_CASE("audio_test: constant_power_panning_and_mono_spatialization") {
    AudioClip mono{};
    mono.sample_rate = 48000u;
    mono.channels = 1u;
    mono.pcm_interleaved.assign(64u, 1.0f);

    // Center pan: constant-power cos(pi/4) = sin(pi/4) ~= 0.7071 (zero -3 dB dip).
    {
        AudioEngine eng{48000u, 2u, 16u, 128u};
        REQUIRE(eng.set_listener(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}));
        REQUIRE(eng.play_clip(&mono, Vec3{0.0f}, 1.0f, false));
        std::vector<f32> out(64u * 2u, 0.0f);
        eng.render_audio_frames(out.data(), 64u, 2u);
        const f32 expected = std::sqrt(0.5f);
        CHECK(std::abs(out[0] - expected) < 1e-4f);
        CHECK(std::abs(out[1] - expected) < 1e-4f);
    }

    // Hard-right mono voice: right channel carries energy while left channel is silent.
    {
        AudioEngine eng{48000u, 2u, 16u, 128u};
        REQUIRE(eng.set_listener(Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}));
        REQUIRE(eng.play_clip(&mono, Vec3{10.0f, 0.0f, 0.0f}, 1.0f, false));
        std::vector<f32> out(64u * 2u, 0.0f);
        eng.render_audio_frames(out.data(), 64u, 2u);
        CHECK(std::abs(out[0]) < 1e-4f);
        CHECK(out[1] > 0.45f);
    }
}

} // namespace
