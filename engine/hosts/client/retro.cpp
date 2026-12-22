#include <engine/base/platform/files.hpp>
#include <engine/client/platform.hpp>

#include "retro_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace client {

using core::StrView;
using platform::read_file;
using platform::replace_file;

Retro::State::~State() {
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

MutSpan<char> Retro::State::memory() const {
    const usize size = memory_size(kRetroSaveRam);
    if (!size) return {};
    auto* data = static_cast<char*>(memory_data(kRetroSaveRam));
    if (!data || size > kMaxRetroState) throw std::runtime_error("Invalid core save memory");
    return {data, size};
}

void Retro::State::restore_card() {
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

void Retro::State::flush() {
    if (!card_ready) return;
    const auto data = memory();
    if (data.empty() || (!last_card.empty() && data.size() != last_card.size()))
        throw std::runtime_error("Core changed memory card size");
    const StrView bytes{data.data(), data.size()};
    if (bytes == last_card) return;
    replace_file(card, bytes);
    last_card.assign(bytes);
}

void Retro::State::state(bool saving) {
    const auto size = state_size();
    if (!size || size > kMaxRetroState) throw std::runtime_error("Unsupported core state size");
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

void Retro::State::bind_symbols() {
    deinit = symbol<decltype(deinit)>("retro_deinit");
    unload = symbol<decltype(unload)>("retro_unload_game");
    run = symbol<decltype(run)>("retro_run");
    memory_size = symbol<decltype(memory_size)>("retro_get_memory_size");
    memory_data = symbol<decltype(memory_data)>("retro_get_memory_data");
    state_size = symbol<decltype(state_size)>("retro_serialize_size");
    serialize = symbol<decltype(serialize)>("retro_serialize");
    unserialize = symbol<decltype(unserialize)>("retro_unserialize");
}

void Retro::State::configure_callbacks(RetroSystemInfo& info) {
    current = this;
    symbol<void (*)(bool (*)(u32, void*))>("retro_set_environment")(environment);
    symbol<void (*)(RetroSystemInfo*)>("retro_get_system_info")(&info);
    symbol<void (*)(void (*)(const void*, u32, u32, usize))>("retro_set_video_refresh")(video);
    symbol<void (*)(decltype(&sample))>("retro_set_audio_sample")(sample);
    symbol<void (*)(decltype(&batch))>("retro_set_audio_sample_batch")(batch);
    symbol<void (*)(void (*)())>("retro_set_input_poll")([] {});
    symbol<void (*)(decltype(&button))>("retro_set_input_state")(button);
    symbol<void (*)()>("retro_init")();
    initialized = true;
}

void Retro::State::init_audio() {
    if (failed || !std::isfinite(av.rate) || av.rate < 1 || av.rate > 768000 || av.fps <= 0 || !std::isfinite(av.fps)) {
        throw std::runtime_error("Invalid core timing or video configuration");
    }
    audio = std::make_unique<audio::AudioEngine>(static_cast<u32>(std::lround(av.rate)));
    if (!audio->attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "compat", this, mix}) ||
        !audio->open_sdl_stream()) {
        throw std::runtime_error("Cannot open compatibility audio");
    }
}

void Retro::State::open(const Str& path, const Str& source, const Str& profile) {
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
    RetroSystemInfo info{};
    configure_callbacks(info);
    RetroGameInfo game{content_path.c_str(), nullptr, 0, nullptr};
    if (!info.full_path) {
        content = read_file(content_path, std::numeric_limits<usize>::max());
        game.data = content.data();
        game.size = content.size();
    }
    if (!symbol<bool (*)(const RetroGameInfo*)>("retro_load_game")(&game))
        throw std::runtime_error("Core could not load content");
    loaded = true;
    symbol<void (*)(u32, u32)>("retro_set_controller_port_device")(0, kRetroJoypad);
    symbol<void (*)(RetroAVInfo*)>("retro_get_system_av_info")(&av);
    init_audio();
    restore_card();
    status = info.name ? info.name : "Compatibility";
}

void Retro::State::tick(HostBridge& bridge) {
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
    frame.counters = {{"frames", frames},
                      {"loads", loads},
                      {"width", image.width},
                      {"height", image.height},
                      {"pcm", submitted},
                      {"dropped_pcm", dropped},
                      {"card", memory_size(kRetroSaveRam)}};
    if (image.rgba.empty() || !bridge.width || !bridge.height) return;
    const auto aspect =
        av.geometry.aspect > 0 ? av.geometry.aspect : static_cast<f32>(image.width) / static_cast<f32>(image.height);
    const auto ratio = aspect * static_cast<f32>(bridge.height) / static_cast<f32>(bridge.width);
    image.w = std::min(1.0f, ratio);
    image.h = std::min(1.0f, 1.0f / ratio);
    image.x = (1.0f - image.w) * 0.5f;
    image.y = (1.0f - image.h) * 0.5f;
    images.push_back(std::move(image));
}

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

} // namespace client
