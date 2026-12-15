#pragma once

// Lock-free 3D audio mixer, SPSC command ring buffer (zero RT-thread allocations/mutexes),
// C-ABI AudioSynthNode custom DSP hook, WAV/FLAC/OGG decoding via miniaudio,
// portable auto-vectorized stereo mixing, and optional SDL_AudioStream output seam.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#ifdef __cplusplus
extern "C" {
#endif

#define ENGINE_AUDIO_SYNTH_ABI_VERSION 1u

typedef void (*AudioSynthRenderFn)(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                                   uint32_t sample_rate);

typedef struct AudioSynthNode {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* node_id;
    void* userdata;
    AudioSynthRenderFn render_fn;
} AudioSynthNode;

#ifdef __cplusplus
}
#endif

namespace engine::audio {

using namespace engine::types;
using engine::core::Str;

// Lock-free single-producer single-consumer ring buffer (TSan-clean acquire/release).
template <class T, usize Capacity> class SpscRingBuffer {
    static_assert((Capacity & (Capacity - 1u)) == 0 && Capacity >= 2, "SpscRingBuffer Capacity must be power of two");

public:
    bool push(const T& item) noexcept {
        const usize w = write_.load(std::memory_order_relaxed);
        const usize next = (w + 1u) & (Capacity - 1u);
        if (next == read_.load(std::memory_order_acquire)) {
            return false; // full
        }
        buf_[w] = item;
        write_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(T& out) noexcept {
        const usize r = read_.load(std::memory_order_relaxed);
        if (r == write_.load(std::memory_order_acquire)) {
            return false; // empty
        }
        out = buf_[r];
        read_.store((r + 1u) & (Capacity - 1u), std::memory_order_release);
        return true;
    }

    [[nodiscard]] usize size() const noexcept {
        const usize w = write_.load(std::memory_order_acquire);
        const usize r = read_.load(std::memory_order_acquire);
        return (w - r) & (Capacity - 1u);
    }

    [[nodiscard]] usize free_space() const noexcept { return (Capacity - 1u) - size(); }

private:
    alignas(64) std::atomic<usize> write_{0};
    alignas(64) std::atomic<usize> read_{0};
    std::array<T, Capacity> buf_{};
};

struct AudioClip {
    u32 sample_rate = 48000;
    u32 channels = 2;
    std::vector<f32> pcm_interleaved;
};

struct VoiceHandle {
    u32 id = 0;

    [[nodiscard]] constexpr bool valid() const noexcept { return id != 0u; }
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return valid(); }
    [[nodiscard]] constexpr bool operator==(const VoiceHandle&) const noexcept = default;
};

// Decodes WAV / FLAC / OGG / MP3 from memory into interleaved float32 PCM via miniaudio.
[[nodiscard]] Expected<AudioClip, Str> decode_audio_memory(ByteSpan encoded_bytes, u32 target_sample_rate = 48000,
                                                           u32 target_channels = 2);

// Runtime-dispatched SIMD stereo interleaved mix: dst[i] += src[i] * gain (Highway HWY_DYNAMIC_DISPATCH, scalar
// fallback).
void mix_add_stereo_simd(f32* dst, const f32* src, usize frame_count, f32 gain_l, f32 gain_r) noexcept;

// Returns the active runtime-dispatched Highway SIMD target name (e.g. "AVX2", "AVX3", "NEON", "Scalar").
[[nodiscard]] const char* audio_simd_target_name() noexcept;

class AudioEngine {
public:
    explicit AudioEngine(u32 sample_rate = 48000, u32 channels = 2, usize initial_voice_capacity = 256,
                         u32 max_block_frames = 2048);
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Game-thread API (pushes lock-free commands over SPSC ring; never blocks RT audio thread).
    [[nodiscard]] bool play_clip(const AudioClip* clip, Vec3 world_pos, f32 gain = 1.0f, bool looping = false,
                                 VoiceHandle* out_handle = nullptr) noexcept;
    [[nodiscard]] VoiceHandle play_voice(const AudioClip* clip, Vec3 world_pos, f32 gain = 1.0f,
                                         bool looping = false) noexcept;
    // Smoothly ramps a playing voice's linear gain or stereo pan (-1..+1) inside the RT audio mix callback.
    [[nodiscard]] bool set_voice_auto_vol(VoiceHandle h, f32 target_gain, f32 duration_sec) noexcept;
    [[nodiscard]] bool set_voice_auto_pan(VoiceHandle h, f32 target_pan, f32 duration_sec) noexcept;
    // Toggles the pre-allocated stereo feedback comb reverb send with a click-free wet ramp.
    void set_reverb_enabled(bool enabled) noexcept;
    [[nodiscard]] bool reverb_enabled() const noexcept { return reverb_enabled_.load(std::memory_order_acquire); }
    [[nodiscard]] bool set_listener(Vec3 position, Vec3 right_axis) noexcept;
    [[nodiscard]] bool attach_synth_node(const AudioSynthNode& node) noexcept;
    [[nodiscard]] bool detach_synth_node() noexcept;
    // Lock-free atomic master/SFX bus gains and mono downmix toggle (safe to call from game thread).
    void set_bus_mix(f32 master_gain, f32 sfx_gain, bool mono) noexcept;

    // Real-time audio callback: ZERO heap allocations, ZERO mutexes, ZERO syscalls.
    void render_audio_frames(f32* out_interleaved, u32 frames, u32 channels) noexcept;

    // Optional SDL3 SDL_AudioStream output seam (safe under SDL_AUDIO_DRIVER=dummy).
    [[nodiscard]] bool open_sdl_stream();
    void close_sdl_stream() noexcept;
    [[nodiscard]] bool is_sdl_stream_open() const noexcept { return sdl_stream_ != nullptr; }

    [[nodiscard]] u32 sample_rate() const noexcept { return sample_rate_; }
    [[nodiscard]] u32 channels() const noexcept { return channels_; }
    [[nodiscard]] u64 xrun_count() const noexcept { return xrun_count_.load(std::memory_order_acquire); }
    [[nodiscard]] u64 audible_frames() const noexcept { return audible_frames_.load(std::memory_order_acquire); }
    [[nodiscard]] u64 rendered_frames() const noexcept { return rendered_frames_.load(std::memory_order_acquire); }

private:
    static constexpr usize kReverbDelayFrames = 2048u;

    enum class CmdKind : u8 {
        PlayVoice = 0,
        SetListener,
        AttachSynth,
        DetachSynth,
        SetVoiceAutoVol,
        SetVoiceAutoPan,
    };

    struct AudioCommand {
        CmdKind kind = CmdKind::PlayVoice;
        VoiceHandle handle{};
        const AudioClip* clip = nullptr;
        Vec3 pos{0.0f};
        Vec3 right{1.0f, 0.0f, 0.0f};
        f32 gain = 1.0f;
        f32 target_value = 0.0f;
        f32 duration_sec = 0.0f;
        bool looping = false;
        AudioSynthNode synth{};
    };

    struct Voice {
        bool active = false;
        bool looping = false;
        bool use_manual_pan = false;
        VoiceHandle handle{};
        const AudioClip* clip = nullptr;
        usize frame_cursor = 0;
        Vec3 pos{0.0f};
        f32 gain = 1.0f;
        f32 target_gain = 1.0f;
        f32 gain_step = 0.0f;
        u32 gain_ramp_frames = 0;
        f32 pan = 0.0f;
        f32 target_pan = 0.0f;
        f32 pan_step = 0.0f;
        u32 pan_ramp_frames = 0;
    };

    struct ReverbCombState {
        std::array<f32, kReverbDelayFrames> delay_l{};
        std::array<f32, kReverbDelayFrames> delay_r{};
        usize cursor = 0;
        f32 lp_l = 0.0f;
        f32 lp_r = 0.0f;
        f32 wet = 0.0f;
        bool active = false;
    };

    [[nodiscard]] VoiceHandle allocate_voice_handle() noexcept;
    void drain_commands_rt() noexcept;
    void apply_reverb_rt(f32* out_interleaved, u32 frames, u32 channels) noexcept;

    SpscRingBuffer<AudioCommand, 1024> cmd_ring_{};
    std::atomic<u32> next_voice_id_{1};
    std::atomic<u64> xrun_count_{0};
    std::atomic<u64> rendered_frames_{0};
    std::atomic<u64> audible_frames_{0};
    std::atomic<f32> master_gain_{1.0f};
    std::atomic<f32> sfx_gain_{1.0f};
    std::atomic<bool> mono_{false};
    std::atomic<bool> reverb_enabled_{false};
    void* sdl_stream_ = nullptr;
    bool sdl_audio_inited_ = false;
    std::vector<Voice> voices_;
    std::vector<f32> synth_scratch_;
    std::vector<f32> sdl_callback_scratch_;
    ReverbCombState reverb_{};
    AudioSynthNode active_synth_{};
    u32 sample_rate_ = 48000;
    u32 channels_ = 2;
    Vec3 listener_pos_{0.0f};
    Vec3 listener_right_{1.0f, 0.0f, 0.0f};
    bool has_synth_ = false;
};

} // namespace engine::audio

namespace engine::client {
using namespace engine::audio;
} // namespace engine::client
