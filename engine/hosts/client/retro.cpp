#include "retro.hpp"

#include <engine/client/audio.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/dynlib.hpp>
#include <foundation/host/files.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace engine::client {
namespace {
namespace fs = std::filesystem;
using namespace sim;
using core::StrView;
using foundation::host::read_file;
using foundation::host::replace_file;

// Libretro v1 wire layouts and command numbers. No core is linked into the host.
// https://github.com/libretro/libretro-common/blob/master/include/libretro.h
struct SystemInfo {
    cstr name, version, extensions;
    bool full_path, block_extract;
};
struct GameInfo {
    cstr path;
    const void* data;
    usize size;
    cstr meta;
};
struct Geometry {
    u32 width, height, max_width, max_height;
    f32 aspect;
};
struct AVInfo {
    Geometry geometry;
    f64 fps, rate;
};
struct Variable {
    cstr key, value;
};

constexpr usize max_state = 256u << 20u;
constexpr u32 joypad = 1;
constexpr u32 save_ram = 0;
// Libretro joypad order: B, Y, SELECT, START, UP, DOWN, LEFT, RIGHT, A, X, L, R, L2, R2, L3, R3.
constexpr auto buttons = std::to_array<u32>({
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

template <typename T> T pixel(const byte* ptr) {
    T value;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

void convert(const byte* src, byte* dst, u32 width, u32 format) {
    for (u32 x = 0; x < width; ++x, dst += 4) {
        if (format == 1 || format == 3) {
            const u32 value = pixel<u32>(src + x * 4);
            const u32 bits = format == 1 ? 8u : 10u;
            dst[0] = static_cast<byte>((value >> (bits * 3 - 8)) & 255u);
            dst[1] = static_cast<byte>((value >> (bits * 2 - 8)) & 255u);
            dst[2] = static_cast<byte>((value >> (bits - 8)) & 255u);
        } else {
            const u32 value = pixel<u16>(src + x * 2);
            const u32 green = format == 2 ? 63u : 31u;
            dst[0] = static_cast<byte>(((value >> (format == 2 ? 11 : 10)) & 31u) * 255 / 31);
            dst[1] = static_cast<byte>(((value >> 5) & green) * 255 / green);
            dst[2] = static_cast<byte>((value & 31u) * 255 / 31);
        }
        dst[3] = byte{255};
    }
}

struct Sample {
    i16 left, right;
    u32 generation;
};
} // namespace

struct Retro::State {
    // The synchronous ABI has no userdata parameter. SDL uses explicit userdata.
    inline static thread_local State* current = nullptr;
    SpscRingBuffer<Sample, 8192> samples;
    core::DynLib library;
    Str core_path, content_path, directory, system, content, status;
    fs::path card, snapshot;
    std::map<Str, Str> defaults;
    AVInfo av{};
    RenderImage image{};
    u64 frames = 0, saves = 0, loads = 0, submitted = 0, dropped = 0;
    std::unique_ptr<AudioEngine> audio;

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

    ~State() {
        audio.reset();
        if (loaded) {
            try {
                flush();
            } catch (const std::exception& e) {
                std::cerr << "Memory card save failed: " << e.what() << '\n';
            }
            unload();
        }
        if (initialized) deinit();
        if (current == this) current = nullptr;
    }

    template <class Fn> Fn symbol(cstr name) const {
        const auto fn = reinterpret_cast<Fn>(library.symbol(name));
        if (!fn) throw std::runtime_error(Str("Missing core function ") + name);
        return fn;
    }

    void options(const Variable* list) {
        defaults.clear();
        for (; list->key && list->value; ++list) {
            const StrView description{list->value};
            const auto delim = description.find("; ");
            if (delim == StrView::npos) continue;
            const auto values = description.substr(delim + 2);
            defaults.emplace(list->key, values.substr(0, values.find('|')));
        }
    }

    enum class EnvResult { Unhandled, Ok, Fail };

    static EnvResult environment_query(State& self, u32 command, void* data) {
        switch (command) {
        case 3: // Duplicate the last frame on a null video callback.
            *static_cast<bool*>(data) = true;
            return EnvResult::Ok;
        case 9:
            *static_cast<cstr*>(data) = self.system.c_str();
            return EnvResult::Ok;
        case 15: {
            auto& var = *static_cast<Variable*>(data);
            const auto it = self.defaults.find(var.key);
            var.value = it == self.defaults.end() ? nullptr : it->second.c_str();
            return var.value != nullptr ? EnvResult::Ok : EnvResult::Fail;
        }
        case 17:
            *static_cast<bool*>(data) = false;
            return EnvResult::Ok;
        case 19:
            *static_cast<cstr*>(data) = self.core_path.c_str();
            return EnvResult::Ok;
        case 30:
        case 31:
            *static_cast<cstr*>(data) = self.directory.c_str();
            return EnvResult::Ok;
        case 39: // English
        case 52: // Legacy option defaults
            *static_cast<u32*>(data) = 0;
            return EnvResult::Ok;
        case 0x1002f:
            *static_cast<int*>(data) = 3; // Audio and video enabled.
            return EnvResult::Ok;
        default:
            return EnvResult::Unhandled;
        }
    }

    static EnvResult environment_configure(State& self, u32 command, void* data) {
        switch (command) {
        case 10: {
            const auto format = pixel<u32>(static_cast<const byte*>(data));
            if (format > 3) return EnvResult::Fail; // SDR output cannot preserve HDR transfer functions.
            self.format = format;
            return EnvResult::Ok;
        }
        case 16:
            self.options(static_cast<const Variable*>(data));
            return EnvResult::Ok;
        case 32: {
            const auto& av = *static_cast<const AVInfo*>(data);
            if (self.audio && av.rate != self.av.rate) return EnvResult::Fail;
            self.av = av;
            return EnvResult::Ok;
        }
        case 37:
            self.av.geometry = *static_cast<const Geometry*>(data);
            return EnvResult::Ok;
        default:
            return EnvResult::Unhandled;
        }
    }

    static bool environment(u32 command, void* data) noexcept try {
        auto& self = *current;
        if (command == 7) {
            self.shutdown = true;
            return true;
        }
        if (command == 0x10033) return true; // Joypad bitmasks, no destination.
        if (!data) return false;
        const EnvResult query = environment_query(self, command, data);
        if (query != EnvResult::Unhandled) return query == EnvResult::Ok;
        return environment_configure(self, command, data) == EnvResult::Ok;
    } catch (...) {
        current->failed = true;
        return false;
    }

    static void video(const void* data, u32 width, u32 height, usize pitch) noexcept try {
        if (!data) return;
        auto& self = *current;
        const usize stride = self.format == 1 || self.format == 3 ? 4u : 2u;
        if (!width || !height || u64{width} * height > std::numeric_limits<u32>::max() / 4 || pitch < width * stride ||
            pitch > std::numeric_limits<usize>::max() / height ||
            reinterpret_cast<uptr>(data) == std::numeric_limits<uptr>::max()) {
            self.failed = true;
            return;
        }
        auto& image = self.image;
        image.width = width;
        image.height = height;
        image.rgba.resize(usize{width} * height * 4);
        for (usize y = 0; y < height; ++y)
            convert(static_cast<const byte*>(data) + y * pitch, image.rgba.data() + y * width * 4, width, self.format);
    } catch (...) {
        current->failed = true;
    }

    static void sample(i16 left, i16 right) {
        auto& self = *current;
        ++self.submitted;
        // An unpaced offscreen run can outstrip the audio device. Bound latency
        // without blocking the emulation thread on the device callback.
        if (!self.samples.push({left, right, self.generation.load(std::memory_order_relaxed)})) ++self.dropped;
    }

    static usize batch(const i16* pcm, usize count) {
        for (usize i = 0; i < count; ++i) sample(pcm[2 * i], pcm[2 * i + 1]);
        return count;
    }

    static void mix(void* userdata, float* out, u32 count, u32 channels, u32) {
        auto& self = *static_cast<State*>(userdata);
        const auto epoch = self.generation.load(std::memory_order_acquire);
        Sample value{};
        for (usize i = 0; i < count && channels == 2;) {
            if (!self.samples.pop(value)) break;
            if (value.generation != epoch) continue;
            out[2 * i] = static_cast<f32>(value.left) / 32768.0f;
            out[2 * i + 1] = static_cast<f32>(value.right) / 32768.0f;
            ++i;
        }
    }

    static i16 button(u32 port, u32 device, u32 index, u32 id) {
        if (port || device != joypad || index) return 0;
        const u32 mask = current->input;
        if (id < buttons.size()) return (mask & buttons[id]) ? 1 : 0;
        if (id != 256) return 0;
        u32 bits = 0;
        for (usize i = 0; i < buttons.size(); ++i)
            if (mask & buttons[i]) bits |= 1u << i;
        return std::bit_cast<i16>(static_cast<u16>(bits));
    }

    MutSpan<char> memory() const {
        const usize size = memory_size(save_ram);
        if (!size) return {};
        auto* data = static_cast<char*>(memory_data(save_ram));
        if (!data || size > max_state) throw std::runtime_error("Invalid core save memory");
        return {data, size};
    }

    void restore_card() {
        card_ready = false;
        const auto data = memory();
        if (data.empty()) return;
        if (fs::exists(card)) {
            last_card = read_file(card, data.size());
            if (last_card.size() != data.size()) throw std::runtime_error("Incompatible memory card size");
            std::memcpy(data.data(), last_card.data(), data.size());
        }
        card_ready = true;
    }

    void flush() {
        if (!card_ready) return;
        const auto data = memory();
        if (data.empty() || (!last_card.empty() && data.size() != last_card.size()))
            throw std::runtime_error("Core changed memory card size");
        const StrView bytes{data.data(), data.size()};
        if (bytes == last_card) return;
        replace_file(card, bytes);
        last_card.assign(bytes);
    }

    void state(bool saving) {
        const auto size = state_size();
        if (!size || size > max_state) throw std::runtime_error("Unsupported core state size");
        if (saving) {
            Str buffer(size, '\0');
            if (!serialize(buffer.data(), size)) throw std::runtime_error("Core state save failed");
            flush();
            replace_file(snapshot, buffer);
            ++saves;
            status = "State saved";
            return;
        }
        const auto buffer = read_file(snapshot, size);
        if (buffer.size() != size) throw std::runtime_error("Incompatible core state size");
        // Loading a snapshot must not rewind the player's persistent card.
        flush();
        const bool ok = unserialize(buffer.data(), size);
        restore_card();
        if (!ok) throw std::runtime_error("Core rejected the saved state");
        generation.fetch_add(1, std::memory_order_release);
        ++loads;
        status = "State loaded";
    }

    void bind_symbols() {
        deinit = symbol<decltype(deinit)>("retro_deinit");
        unload = symbol<decltype(unload)>("retro_unload_game");
        run = symbol<decltype(run)>("retro_run");
        memory_size = symbol<decltype(memory_size)>("retro_get_memory_size");
        memory_data = symbol<decltype(memory_data)>("retro_get_memory_data");
        state_size = symbol<decltype(state_size)>("retro_serialize_size");
        serialize = symbol<decltype(serialize)>("retro_serialize");
        unserialize = symbol<decltype(unserialize)>("retro_unserialize");
    }

    void configure_callbacks(SystemInfo& info) {
        current = this;
        symbol<void (*)(bool (*)(u32, void*))>("retro_set_environment")(environment);
        symbol<void (*)(SystemInfo*)>("retro_get_system_info")(&info);
        symbol<void (*)(void (*)(const void*, u32, u32, usize))>("retro_set_video_refresh")(video);
        symbol<void (*)(decltype(&sample))>("retro_set_audio_sample")(sample);
        symbol<void (*)(decltype(&batch))>("retro_set_audio_sample_batch")(batch);
        symbol<void (*)(void (*)())>("retro_set_input_poll")([] {});
        symbol<void (*)(decltype(&button))>("retro_set_input_state")(button);
        symbol<void (*)()>("retro_init")();
        initialized = true;
    }

    void init_audio() {
        if (failed || !std::isfinite(av.rate) || av.rate < 1 || av.rate > 768000 || av.fps <= 0 ||
            !std::isfinite(av.fps)) {
            throw std::runtime_error("Invalid core timing or video configuration");
        }
        audio = std::make_unique<AudioEngine>(static_cast<u32>(std::lround(av.rate)));
        if (!audio->attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "compat", this, mix}) ||
            !audio->open_sdl_stream()) {
            throw std::runtime_error("Cannot open compatibility audio");
        }
    }

    void open(const Str& path, const Str& source, const Str& profile) {
        if (current || path.empty() || source.empty() || profile.empty())
            throw std::runtime_error("Specify a core, source and profile for one compatibility session");
        core_path = fs::absolute(path).string();
        content_path = fs::absolute(source).string();
        if (!fs::is_regular_file(content_path)) throw std::runtime_error("Missing content file");
        if (!fs::is_regular_file(core_path) || !library.open(core_path)) throw std::runtime_error("Cannot open core");
        if (symbol<u32 (*)()>("retro_api_version")() != 1) throw std::runtime_error("Unsupported core ABI");
        directory = (fs::absolute(profile) / "compat").string();
        system = (fs::path(directory) / "system").string();
        fs::create_directories(system);
        const auto stem = fs::path(content_path).stem().string();
        card = fs::path(directory) / (stem + ".srm");
        snapshot = fs::path(directory) / (stem + ".state");
        bind_symbols();
        SystemInfo info{};
        configure_callbacks(info);
        GameInfo game{content_path.c_str(), nullptr, 0, nullptr};
        if (!info.full_path) {
            content = read_file(content_path, std::numeric_limits<usize>::max());
            game.data = content.data();
            game.size = content.size();
        }
        if (!symbol<bool (*)(const GameInfo*)>("retro_load_game")(&game))
            throw std::runtime_error("Core could not load content");
        loaded = true;
        symbol<void (*)(u32, u32)>("retro_set_controller_port_device")(0, joypad);
        symbol<void (*)(AVInfo*)>("retro_get_system_av_info")(&av);
        init_audio();
        restore_card();
        status = info.name ? info.name : "Compatibility";
    }

    void tick(HostBridge& bridge) {
        // Reclaim the previous frame before the core runs. A null video callback
        // repeats those pixels. Ownership moves without a per-tick RGBA copy.
        auto& images = bridge.frame.images;
        if (!images.empty()) image = std::move(images.front());
        images.clear();
        input = bridge.input.held_mask | bridge.input.pressed_mask;
        if (bridge.input.pressed_mask & (HostInputSave | HostInputLoad)) {
            try {
                state((bridge.input.pressed_mask & HostInputSave) != 0);
            } catch (const std::exception& e) {
                status = e.what();
                std::cerr << "Compatibility state: " << status << '\n';
            }
        }
        run();
        if (failed) throw std::runtime_error("Core callback failed");
        if (++frames % 300 == 0) flush();
        if (shutdown) bridge.request_quit = true;
        auto& frame = bridge.frame;
        frame.active_mode = "Compat";
        frame.status_banner = status;
        frame.save_count = saves;
        frame.clear_color = {0, 0, 0, 1};
        frame.counters = {
            {"frames", frames}, {"loads", loads},         {"width", image.width},         {"height", image.height},
            {"pcm", submitted}, {"dropped_pcm", dropped}, {"card", memory_size(save_ram)}};
        if (image.rgba.empty() || !bridge.width || !bridge.height) return;
        const auto aspect = av.geometry.aspect > 0 ? av.geometry.aspect
                                                   : static_cast<f32>(image.width) / static_cast<f32>(image.height);
        const auto ratio = aspect * static_cast<f32>(bridge.height) / static_cast<f32>(bridge.width);
        image.w = std::min(1.0f, ratio);
        image.h = std::min(1.0f, 1.0f / ratio);
        image.x = (1.0f - image.w) * 0.5f;
        image.y = (1.0f - image.h) * 0.5f;
        images.push_back(std::move(image));
    }
};

Retro::Retro() = default;
Retro::~Retro() = default;

void Retro::open(const Str& core_path, const Str& source, const Str& profile) {
    auto state = std::make_unique<State>();
    state->open(core_path, source, profile);
    state_ = std::move(state);
}

void Retro::tick(HostBridge& bridge) {
    state_->tick(bridge);
}
f64 Retro::fps() const {
    return state_->av.fps;
}
u64 Retro::rendered_frames() const {
    return state_->audio->rendered_frames();
}
u64 Retro::audible_frames() const {
    return state_->audio->audible_frames();
}
u64 Retro::xrun_count() const {
    return state_->audio->xrun_count();
}

} // namespace engine::client
