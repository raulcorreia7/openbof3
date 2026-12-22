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
using platform::ReadFile;
using platform::ReplaceFile;

Retro::State::~State() {
    audio.reset();
    if (loaded) {
        try {
            Flush();
        } catch (const std::exception& e) {
            std::cerr << "Memory card save failed: " << e.what() << '\n';
        }
        unload();
    }
    if (initialized) deinit();
    if (current == this) current = nullptr;
}

MutSpan<char> Retro::State::Memory() const {
    const usize size = memory_size(kRetroSaveRam);
    if (!size) return {};
    auto* data = static_cast<char*>(memory_data(kRetroSaveRam));
    if (!data || size > kMaxRetroState) throw std::runtime_error("Invalid core save memory");
    return {data, size};
}

void Retro::State::RestoreCard() {
    card_ready = false;
    const auto data = Memory();
    if (data.empty()) return;
    if (fs::exists(card)) {
        last_card = ReadFile(card, data.size());
        if (last_card.size() != data.size()) throw std::runtime_error("Incompatible memory card size");
        std::memcpy(data.data(), last_card.data(), data.size());
    }
    card_ready = true;
}

void Retro::State::Flush() {
    if (!card_ready) return;
    const auto data = Memory();
    if (data.empty() || (!last_card.empty() && data.size() != last_card.size()))
        throw std::runtime_error("Core changed memory card size");
    const StrView bytes{data.data(), data.size()};
    if (bytes == last_card) return;
    ReplaceFile(card, bytes);
    last_card.assign(bytes);
}

void Retro::State::SaveOrLoadState(bool saving) {
    const auto size = state_size();
    if (!size || size > kMaxRetroState) throw std::runtime_error("Unsupported core state size");
    if (saving) {
        Str buffer(size, '\0');
        if (!serialize(buffer.data(), size)) throw std::runtime_error("Core state save failed");
        Flush();
        ReplaceFile(snapshot, buffer);
        ++saves;
        status = "State saved";
        return;
    }
    const auto buffer = ReadFile(snapshot, size);
    if (buffer.size() != size) throw std::runtime_error("Incompatible core state size");
    // Loading a snapshot must not rewind the player's persistent card.
    Flush();
    const bool ok = unserialize(buffer.data(), size);
    RestoreCard();
    if (!ok) throw std::runtime_error("Core rejected the saved state");
    generation.fetch_add(1, std::memory_order_release);
    ++loads;
    status = "State loaded";
}

void Retro::State::BindSymbols() {
    deinit = Symbol<decltype(deinit)>("retro_deinit");
    unload = Symbol<decltype(unload)>("retro_unload_game");
    run = Symbol<decltype(run)>("retro_run");
    memory_size = Symbol<decltype(memory_size)>("retro_get_memory_size");
    memory_data = Symbol<decltype(memory_data)>("retro_get_memory_data");
    state_size = Symbol<decltype(state_size)>("retro_serialize_size");
    serialize = Symbol<decltype(serialize)>("retro_serialize");
    unserialize = Symbol<decltype(unserialize)>("retro_unserialize");
}

void Retro::State::ConfigureCallbacks(RetroSystemInfo& info) {
    current = this;
    Symbol<void (*)(bool (*)(u32, void*))>("retro_set_environment")(Environment);
    Symbol<void (*)(RetroSystemInfo*)>("retro_get_system_info")(&info);
    Symbol<void (*)(void (*)(const void*, u32, u32, usize))>("retro_set_video_refresh")(Video);
    Symbol<void (*)(decltype(&Sample))>("retro_set_audio_sample")(Sample);
    Symbol<void (*)(decltype(&Batch))>("retro_set_audio_sample_batch")(Batch);
    Symbol<void (*)(void (*)())>("retro_set_input_poll")([] {});
    Symbol<void (*)(decltype(&Button))>("retro_set_input_state")(Button);
    Symbol<void (*)()>("retro_init")();
    initialized = true;
}

void Retro::State::InitAudio() {
    if (failed || !std::isfinite(av.rate) || av.rate < 1 || av.rate > 768000 || av.fps <= 0 || !std::isfinite(av.fps)) {
        throw std::runtime_error("Invalid core timing or video configuration");
    }
    audio = std::make_unique<client::SoundWorld>(static_cast<u32>(std::lround(av.rate)));
    if (!audio->AttachSynthNode({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "compat", this, Mix}) ||
        !audio->OpenSdlStream()) {
        throw std::runtime_error("Cannot open compatibility audio");
    }
}

void Retro::State::Open(const Str& path, const Str& source, const Str& profile) {
    if (current || path.empty() || source.empty() || profile.empty())
        throw std::runtime_error("Specify a core, source and profile for one compatibility session");
    core_path = fs::absolute(path).string();
    content_path = fs::absolute(source).string();
    if (!fs::is_regular_file(content_path)) throw std::runtime_error("Missing content file");
    if (!fs::is_regular_file(core_path) || !library.Open(core_path)) throw std::runtime_error("Cannot open core");
    if (Symbol<u32 (*)()>("retro_api_version")() != 1) throw std::runtime_error("Unsupported core ABI");
    directory = (fs::absolute(profile) / "compat").string();
    system = (fs::path(directory) / "system").string();
    fs::create_directories(system);
    const auto stem = fs::path(content_path).stem().string();
    card = fs::path(directory) / (stem + ".srm");
    snapshot = fs::path(directory) / (stem + ".state");
    BindSymbols();
    RetroSystemInfo info{};
    ConfigureCallbacks(info);
    RetroGameInfo game{content_path.c_str(), nullptr, 0, nullptr};
    if (!info.full_path) {
        content = ReadFile(content_path, std::numeric_limits<usize>::max());
        game.data = content.data();
        game.size = content.size();
    }
    if (!Symbol<bool (*)(const RetroGameInfo*)>("retro_load_game")(&game))
        throw std::runtime_error("Core could not load content");
    loaded = true;
    Symbol<void (*)(u32, u32)>("retro_set_controller_port_device")(0, kRetroJoypad);
    Symbol<void (*)(RetroAVInfo*)>("retro_get_system_av_info")(&av);
    InitAudio();
    RestoreCard();
    status = info.name ? info.name : "Compatibility";
}

void Retro::State::Tick(HostBridge& bridge) {
    // Reclaim the previous frame before the core runs. A null video callback
    // repeats those pixels. Ownership moves without a per-tick RGBA copy.
    auto& images = bridge.frame.images;
    if (!images.empty()) image = std::move(images.front());
    images.clear();
    input = bridge.input.held_mask | bridge.input.pressed_mask;
    if (bridge.input.pressed_mask & (HostInputSave | HostInputLoad)) {
        try {
            SaveOrLoadState((bridge.input.pressed_mask & HostInputSave) != 0);
        } catch (const std::exception& e) {
            status = e.what();
            std::cerr << "Compatibility state: " << status << '\n';
        }
    }
    run();
    if (failed) throw std::runtime_error("Core callback failed");
    if (++frames % 300 == 0) Flush();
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

void Retro::Open(const Str& core_path, const Str& source, const Str& profile) {
    auto state = std::make_unique<State>();
    state->Open(core_path, source, profile);
    m_state = std::move(state);
}

void Retro::Tick(HostBridge& bridge) {
    m_state->Tick(bridge);
}
f64 Retro::Fps() const {
    return m_state->av.fps;
}
u64 Retro::RenderedFrames() const {
    return m_state->audio->RenderedFrames();
}
u64 Retro::AudibleFrames() const {
    return m_state->audio->AudibleFrames();
}
u64 Retro::XrunCount() const {
    return m_state->audio->XrunCount();
}

} // namespace client
