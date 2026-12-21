#include "internal.hpp"

#include <chrono>
#include <iostream>

namespace engine::client {

bool Media::Playlist::open(const core::DynLib& adapter, cstr source, std::vector<Str>& names) {
    const auto create = reinterpret_cast<Open>(adapter.symbol("engine_open_media"));
    const auto close = reinterpret_cast<Close>(adapter.symbol("engine_close_media"));
    select = reinterpret_cast<Select>(adapter.symbol("engine_select_media"));
    if (!create || !close || !select) return true;
    Str error;
    library = std::unique_ptr<void, Close>{create(source, &names, &error, &movie_id), close};
    if (!library) {
        std::cerr << "Media catalog failed: " << error << '\n';
        return false;
    }
    return true;
}

Media::Playlist::Track Media::Playlist::decode(Select load, void* catalog, u32 id) {
    Track track;
    track.id = id;
    if (!load(catalog, id, &track.clip, &track.images, &track.fps, &track.loop, &track.error) && track.error.empty())
        track.error = "media selection failed";
    return track;
}

void Media::Playlist::update(const sim::RenderFrameOutput& frame) {
    if (frame.background_music != score.requested) score.request(frame.background_music);
    score.update(*this);
    if (frame.stop_media) preview.request(0);
    if (frame.media_selection) preview.request(frame.media_selection);
    if (preview.update(*this)) {
        video_position = 0;
        video = !preview.current().images.empty();
    }
}

void Media::Playlist::mix(void* user, float* output, u32 count, u32 channels, u32) {
    if (channels != 2) return;
    auto& self = *static_cast<Playlist*>(user);
    if (self.continuous) {
        // Accumulate a short lead on startup and after a missed callback.
        if (!self.primed && self.pcm.size() < 2048) return;
        self.primed = true;
        Vec2 value{};
        for (usize i = 0; i < count; ++i) {
            if (!self.pcm.pop(value)) {
                self.underruns.fetch_add(1, std::memory_order_relaxed);
                self.primed = false;
                break;
            }
            output[2 * i] = value.x;
            output[2 * i + 1] = value.y;
        }
        return;
    }
    const auto& background = self.score.acquire();
    const auto& selection = self.preview.acquire();
    const auto samples = usize{count} * channels;
    const f32 music_scale = self.music_gain.load(std::memory_order_relaxed);
    // A one-shot can end partway through the device buffer. Resume the
    // paused score at its next sample without a block of silence.
    const auto played = self.preview.render(selection, output, samples, music_scale);
    if (played < samples) self.score.render(background, output + played, samples - played, music_scale);
    self.active.store(played ? selection.id : background.id, std::memory_order_relaxed);
}

bool Media::Playlist::attach(AudioEngine& audio) {
    return audio.attach_synth_node({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "playlist", this, mix});
}

void Media::Playlist::Stream::request(Opt<u32> id) {
    requested = id;
    pending = true;
}

Media::Playlist::Track& Media::Playlist::Stream::current() {
    return tracks[published.load(std::memory_order_relaxed)];
}

void Media::Playlist::Stream::publish(Track track) {
    const u32 next = published.load(std::memory_order_relaxed) ^ 1u;
    tracks[next] = std::move(track);
    published.store(next, std::memory_order_release);
}

bool Media::Playlist::Stream::update(const Playlist& playlist) {
    if (published.load(std::memory_order_relaxed) != acquired.load(std::memory_order_acquire)) return false;
    if (pending && !requested.value_or(0)) {
        Track track;
        if (!requested) {
            track.startup = playlist.startup;
            track.loop = true;
        }
        publish(std::move(track));
        pending = false;
        return true;
    }
    if (decoding.valid()) {
        if (decoding.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return false;
        auto next = decoding.get();
        if (!next.error.empty()) {
            std::cerr << "Media decode failed: " << next.error << '\n';
        } else if (!pending && requested == next.id) {
            publish(std::move(next));
            return true;
        }
    }
    if (pending && playlist.library) {
        pending = false;
        decoding =
            std::async(std::launch::async, &Playlist::decode, playlist.select, playlist.library.get(), *requested);
    }
    return false;
}

const Media::Playlist::Track& Media::Playlist::Stream::acquire() {
    const auto slot = published.load(std::memory_order_acquire);
    if (slot != acquired.load(std::memory_order_relaxed)) {
        cursor = 0;
        acquired.store(slot, std::memory_order_release);
    }
    return tracks[slot];
}

usize Media::Playlist::Stream::render(const Track& track, float* output, usize count, f32 music_scale) {
    const auto& samples = (track.startup ? *track.startup : track.clip).pcm_interleaved;
    if (samples.empty()) return 0;
    const f32 gain = (track.loop ? 0.275f : 0.55f) * music_scale;
    for (usize i = 0; i < count; ++i) {
        if (cursor == samples.size()) {
            if (!track.loop) return i;
            cursor = 0;
        }
        output[i] = gain * samples[cursor++];
    }
    return count;
}

} // namespace engine::client
