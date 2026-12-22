#include "media/internal.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace engine::client {

bool Media::Playlist::load_audio_assets(const core::DynLib& adapter, cstr source, std::vector<AudioClip>& clips,
                                          std::vector<Str>* catalog) {
    if (!source || !*source || !adapter.is_loaded()) return true;
    using LoadAudio = bool (*)(cstr, std::vector<AudioClip>*, Str*);
    const auto load = reinterpret_cast<LoadAudio>(adapter.symbol("engine_load_audio"));
    Str error;
    if (load && !load(source, &clips, &error)) {
        std::cerr << "Audio asset decoding failed: " << error << '\n';
        return false;
    }
    std::vector<Str> names;
    return open(adapter, source, catalog ? *catalog : names);
}

bool Media::Playlist::open_disc_intro(const core::DynLib& adapter, u32& opening_skip_mask) {
    if (!movie_id) {
        std::cerr << "The content adapter has no supported movie decoder or movie asset.\n";
        return false;
    }
    auto intro = decode(select, library.get(), movie_id);
    if (intro.images.empty()) {
        std::cerr << "Intro movie failed: " << intro.error << '\n';
        return false;
    }
    using Policy = void (*)(u32*, u32*);
    const auto policy = reinterpret_cast<Policy>(adapter.symbol("engine_opening_policy"));
    if (policy) {
        u32 limit = 0;
        policy(&limit, &opening_skip_mask);
        if (limit && limit < intro.images.size()) intro.images.resize(limit);
    }
    preview.publish(std::move(intro));
    video = true;
    return true;
}

bool Media::Playlist::open_configured_movie(const core::DynLib& adapter, cstr movie_path,
                                              std::unique_ptr<Movie>& movie_out, AudioEngine& audio,
                                              u32& opening_skip_mask) {
    const core::StrView movie = movie_path ? movie_path : "";
    if (movie == "disc" || (movie.empty() && movie_id)) {
        return open_disc_intro(adapter, opening_skip_mask);
    }
    if (!movie.empty() && movie != "none") {
        movie_out = std::make_unique<Movie>();
        return movie_out->open(movie_path, audio);
    }
    return true;
}

Media::Media() : playlist_(std::make_unique<Playlist>()) {}
Media::~Media() = default;

bool Media::open(const core::DynLib& adapter, cstr source, cstr movie_path, std::vector<Str>* catalog, bool mute_audio,
                 u32 stream_rate) {
    if (audio_ && audio_->is_sdl_stream_open()) return false;
    playlist_->continuous = stream_rate != 0;
    audio_ = std::make_unique<AudioEngine>(stream_rate ? stream_rate : 48000u);
    if (!playlist_->load_audio_assets(adapter, source, clips_, catalog)) return false;
    if (!clips_.empty()) {
        playlist_->startup = &clips_.front();
        playlist_->score.request(std::nullopt);
        playlist_->score.update(*playlist_);
    }
    if (!playlist_->open_configured_movie(adapter, movie_path, movie_, *audio_, opening_skip_mask_)) return false;
    if (!movie_ && !playlist_->attach(*audio_)) return false;
    opening_ = playing_movie();
    return mute_audio ? true : audio_->open_sdl_stream();
}

u32 Media::active_selection() const {
    return playlist_->active.load(std::memory_order_relaxed);
}

bool Media::playing_movie() const {
    return playlist_->video || (movie_ && movie_->decoder);
}

bool Media::should_skip(const sim::InputSnapshot& input) const {
    if (!playing_movie()) return false;
    if (opening_skip_mask_) return ((input.held_mask | input.pressed_mask) & opening_skip_mask_) != 0;
    return (input.pressed_mask & (sim::HostInputConfirm | sim::HostInputCancel)) != 0;
}

void Media::skip_movie() {
    opening_ = false;
    opening_skip_mask_ = 0;
    if (playlist_->video) {
        // Only the main thread uses images. Release them now even if a muted device
        // never acknowledges the audio slot change.
        playlist_->preview.current().images.clear();
        playlist_->video = false;
        playlist_->preview.request(0);
    } else if (movie_ && movie_->decoder) {
        movie_->decoder.reset();
        (void)playlist_->attach(*audio_);
    }
}

namespace {
void present(sim::RenderFrameOutput& frame, const sim::RenderImage& image, u32 width, u32 height) {
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.clear_color = {0, 0, 0, 1};
    if (!image.width || !image.height || !width || !height) return;
    auto& out = frame.images.emplace_back(image);
    const auto scale = std::min(static_cast<f32>(width) / static_cast<f32>(out.width),
                                static_cast<f32>(height) / static_cast<f32>(out.height));
    out.w = scale * static_cast<f32>(out.width) / static_cast<f32>(width);
    out.h = scale * static_cast<f32>(out.height) / static_cast<f32>(height);
    out.x = (1.0f - out.w) * 0.5f;
    out.y = (1.0f - out.h) * 0.5f;
}
} // namespace

void Media::submit(Span<const i16> stereo, sim::RenderFrameOutput& frame, Playback mode) {
    if (!playlist_->continuous || !audio_->is_sdl_stream_open() || (movie_ && movie_->decoder)) return;
    auto& sink = *playlist_;
    sink.submitted += stereo.size() / 2u;
    for (usize i = 0; i + 1 < stereo.size(); i += 2) {
        const Vec2 sample{static_cast<f32>(stereo[i]) / 32768.0f, static_cast<f32>(stereo[i + 1]) / 32768.0f};
        if (sink.pcm.push(sample)) continue;
        if (mode == Playback::Live) {
            sink.dropped += (stereo.size() - i) / 2u;
            break;
        }
        // An unpaced script can generate seconds of audio before the device
        // consumes its first buffer. Only the script producer may wait.
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!sink.pcm.push(sample)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("audio device stopped draining offscreen playback");
            }
            std::this_thread::sleep_for(4ms);
        }
    }
    frame.counters.emplace_back("pcm", sink.submitted);
    frame.counters.emplace_back("dropped_pcm", sink.dropped);
    frame.counters.emplace_back("pcm_underruns", sink.underruns.load(std::memory_order_relaxed));
}

bool Media::present_opening(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    return opening_ && present_video(frame, dt, width, height);
}

bool Media::present_video(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    const auto elapsed = std::clamp(dt, 0.0, 0.25);
    if (movie_ && movie_->decoder) {
        const bool active = movie_->step(elapsed);
        movie_frames_ = movie_->frames;
        if (active) {
            present(frame, movie_->image, width, height);
            return true;
        }
        skip_movie();
    }
    if (playlist_->video) {
        const auto& track = playlist_->preview.current();
        const auto index = static_cast<usize>(playlist_->video_position);
        playlist_->video_position += elapsed * track.fps;
        if (index < track.images.size()) {
            movie_frames_ = index + 1;
            present(frame, track.images[index], width, height);
            return true;
        }
        skip_movie();
    }
    return false;
}

void Media::update(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    audio_->set_bus_mix(frame.audio_mix.master, frame.audio_mix.sfx, frame.audio_mix.mono);
    playlist_->music_gain.store(std::clamp(frame.audio_mix.music, 0.0f, 2.0f), std::memory_order_relaxed);
    (void)audio_->set_listener(frame.audio_mix.listener_pos, frame.audio_mix.listener_right);
    playlist_->update(frame);
    if (present_video(frame, dt, width, height)) return;
    for (const auto& trigger : frame.audio_triggers) {
        const usize index = static_cast<usize>(trigger.sound_id) + 1;
        const Vec3 pos = trigger.spatial ? trigger.world_pos : frame.audio_mix.listener_pos;
        if (index < clips_.size()) (void)audio_->play_clip(&clips_[index], pos, trigger.gain);
    }
}

} // namespace engine::client
