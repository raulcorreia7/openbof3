#pragma once

#include <engine/base/dynlib.hpp>
#include <engine/client/audio.hpp>

#include "retro.hpp"

#include <array>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>

namespace client {

namespace fs = std::filesystem;
using namespace sim;

// Libretro v1 wire layouts and command numbers. No core is linked into the host.
// https://github.com/libretro/libretro-common/blob/master/include/libretro.h
struct RetroSystemInfo {
    cstr name, version, extensions;
    bool full_path, block_extract;
};
struct RetroGameInfo {
    cstr path;
    const void* data;
    usize size;
    cstr meta;
};
struct RetroGeometry {
    u32 width, height, max_width, max_height;
    f32 aspect;
};
struct RetroAVInfo {
    RetroGeometry geometry;
    f64 fps, rate;
};
struct RetroVariable {
    cstr key, value;
};
struct RetroSample {
    i16 left, right;
    u32 generation;
};

inline constexpr usize kMaxRetroState = 256u << 20u;
inline constexpr u32 kRetroJoypad = 1u;
inline constexpr u32 kRetroSaveRam = 0u;
// Libretro joypad order: B, Y, SELECT, START, UP, DOWN, LEFT, RIGHT, A, X, L, R, L2, R2, L3, R3.
inline constexpr auto kRetroButtons = std::to_array<u32>({
    HostInputConfirm,
    HostInputAuxWest,
    HostInputSelect | HostInputRewind,
    HostInputMenu,
    HostInputUp,
    HostInputDown,
    HostInputLeft,
    HostInputRight,
    HostInputCancel,
    HostInputAuxNorth,
    HostInputPrevious,
    HostInputNext,
    HostInputLeftTrigger | HostInputAction,
    HostInputRightTrigger | HostInputLeader,
    HostInputLeftStick,
    HostInputRightStick,
});

struct Retro::State {
    // The synchronous ABI has no userdata parameter. SDL uses explicit userdata.
    inline static thread_local State* current = nullptr;
    SPSCRingBuffer<RetroSample, 8192> samples;
    core::DynLib library;
    Str core_path, content_path, directory, system, content, status;
    fs::path card, snapshot;
    std::map<Str, Str> defaults;
    RetroAVInfo av{};
    RenderImage image{};
    u64 frames = 0, saves = 0, loads = 0, submitted = 0, dropped = 0;
    std::unique_ptr<client::SoundWorld> audio;

    void (*deinit)() = nullptr;
    void (*unload)() = nullptr;
    void (*run)() = nullptr;
    usize (*memory_size)(u32) = nullptr;
    void* (*memory_data)(u32) = nullptr;
    usize (*state_size)() = nullptr;
    bool (*serialize)(void*, usize) = nullptr;
    bool (*unserialize)(const void*, usize) = nullptr;

    Str last_card;
    std::atomic<u32> generation{0};
    u32 format = 0, input = 0;
    bool initialized = false, loaded = false, shutdown = false, failed = false;
    bool card_ready = false;

    ~State();

    template <class Fn> Fn symbol(cstr name) const {
        const auto fn = reinterpret_cast<Fn>(library.symbol(name));
        if (!fn) throw std::runtime_error(Str("Missing core function ") + name);
        return fn;
    }

    enum class EnvResult : u8 { Unhandled, Ok, Fail };

    void options(const RetroVariable* list);
    static EnvResult environment_query(State& self, u32 command, void* data);
    static EnvResult environment_configure(State& self, u32 command, void* data);
    static bool environment(u32 command, void* data) noexcept;
    static void video(const void* data, u32 width, u32 height, usize pitch) noexcept;
    static void sample(i16 left, i16 right);
    static usize batch(const i16* pcm, usize count);
    static void mix(void* userdata, float* out, u32 count, u32 channels, u32);
    static i16 button(u32 port, u32 device, u32 index, u32 id);

    MutSpan<char> memory() const;
    void restore_card();
    void flush();
    void state(bool saving);
    void bind_symbols();
    void configure_callbacks(RetroSystemInfo& info);
    void init_audio();
    void open(const Str& path, const Str& source, const Str& profile);
    void tick(HostBridge& bridge);
};

} // namespace client
