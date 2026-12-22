#include "internal.hpp"

#include <chrono>
#include <iostream>

namespace client {

bool Media::Playlist::OpenCatalog(const core::DynLib& adapter, cstr source, std::vector<Str>& names) {
    const auto create = reinterpret_cast<Open>(adapter.Symbol("engine_open_media"));
    const auto close = reinterpret_cast<Close>(adapter.Symbol("engine_close_media"));
    select = reinterpret_cast<Select>(adapter.Symbol("engine_select_media"));
    if (!create || !close || !select) return true;
    Str error;
    library = std::unique_ptr<void, Close>{create(source, &names, &error, &movie_id), close};
    if (!library) {
        std::cerr << "Media catalog failed: " << error << '\n';
        return false;
    }
    return true;
}

Media::Playlist::Track Media::Playlist::Decode(Select load, void* catalog, u32 id) {
    Track track;
    track.id = id;
    if (!load(catalog, id, &track.clip, &track.images, &track.fps, &track.loop, &track.error) && track.error.empty())
        track.error = "media selection failed";
    return track;
}

void Media::Playlist::Update(const sim::RenderFrameOutput& frame) {
    if (frame.background_music != score.requested) score.Request(frame.background_music);
    score.Update(*this);
    if (frame.stop_media) preview.Request(0);
    if (frame.media_selection) preview.Request(frame.media_selection);
    if (preview.Update(*this)) {
        video_position = 0;
        video = !preview.Current().images.empty();
    }
}

void Media::Playlist::Mix(void* user, float* output, u32 count, u32 channels, u32) {
    if (channels != 2) return;
    auto& self = *static_cast<Playlist*>(user);
    if (self.continuous) {
        // Accumulate a short lead on startup and after a missed callback.
        if (!self.primed && self.pcm.size() < 2048) return;
        self.primed = true;
        Vec2 value{};
        for (usize i = 0; i < count; ++i) {
            if (!self.pcm.Pop(value)) {
                self.underruns.fetch_add(1, std::memory_order_relaxed);
                self.primed = false;
                break;
            }
            output[2 * i] = value.x;
            output[2 * i + 1] = value.y;
        }
        return;
    }
    const auto& background = self.score.Acquire();
    const auto& selection = self.preview.Acquire();
    const auto samples = usize{count} * channels;
    const f32 music_scale = self.music_gain.load(std::memory_order_relaxed);
    // A one-shot can end partway through the device buffer. Resume the
    // paused score at its next sample without a block of silence.
    const auto played = self.preview.Render(selection, output, samples, music_scale);
    if (played < samples) self.score.Render(background, output + played, samples - played, music_scale);
    self.active.store(played ? selection.id : background.id, std::memory_order_relaxed);
}

bool Media::Playlist::Attach(SoundWorld& audio) {
    return audio.AttachSynthNode({ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "playlist", this, Mix});
}

void Media::Playlist::Stream::Request(Opt<u32> id) {
    requested = id;
    pending = true;
}

Media::Playlist::Track& Media::Playlist::Stream::Current() {
    return tracks[published.load(std::memory_order_relaxed)];
}

void Media::Playlist::Stream::Publish(Track track) {
    const u32 next = published.load(std::memory_order_relaxed) ^ 1u;
    tracks[next] = std::move(track);
    published.store(next, std::memory_order_release);
}

bool Media::Playlist::Stream::Update(const Playlist& playlist) {
    if (published.load(std::memory_order_relaxed) != acquired.load(std::memory_order_acquire)) return false;
    if (pending && !requested.value_or(0)) {
        Track track;
        if (!requested) {
            track.startup = playlist.startup;
            track.loop = true;
        }
        Publish(std::move(track));
        pending = false;
        return true;
    }
    if (decoding.valid()) {
        if (decoding.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return false;
        auto next = decoding.get();
        if (!next.error.empty()) {
            std::cerr << "Media decode failed: " << next.error << '\n';
        } else if (!pending && requested == next.id) {
            Publish(std::move(next));
            return true;
        }
    }
    if (pending && playlist.library) {
        pending = false;
        decoding =
            std::async(std::launch::async, &Playlist::Decode, playlist.select, playlist.library.get(), *requested);
    }
    return false;
}

const Media::Playlist::Track& Media::Playlist::Stream::Acquire() {
    const auto slot = published.load(std::memory_order_acquire);
    if (slot != acquired.load(std::memory_order_relaxed)) {
        cursor = 0;
        acquired.store(slot, std::memory_order_release);
    }
    return tracks[slot];
}

usize Media::Playlist::Stream::Render(const Track& track, float* output, usize count, f32 music_scale) {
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

} // namespace client
