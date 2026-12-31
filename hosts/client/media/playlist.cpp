#include "internal.hpp"

#include <chrono>
#include <cstring>
#include <iostream>

namespace client {

bool Media::Playlist::OpenCatalog(const platform::os::DynLib& adapter, cstr source, std::vector<Str>& names) {
    const auto create = reinterpret_cast<Open>(adapter.Symbol("engine_adapter_open_media"));
    const auto name_at = reinterpret_cast<NameAt>(adapter.Symbol("engine_adapter_media_name"));
    const auto close = reinterpret_cast<Close>(adapter.Symbol("engine_adapter_close_media"));
    media_api.select = reinterpret_cast<Select>(adapter.Symbol("engine_adapter_select_media"));
    media_api.info = reinterpret_cast<TrackInfo>(adapter.Symbol("engine_adapter_media_track_info"));
    media_api.frame = reinterpret_cast<TrackFrame>(adapter.Symbol("engine_adapter_media_track_frame"));
    media_api.release = reinterpret_cast<ReleaseTrack>(adapter.Symbol("engine_adapter_release_media_track"));
    if (!create || !name_at || !close || !media_api.select || !media_api.info || !media_api.frame ||
        !media_api.release) {
        return true;
    }
    constexpr usize kErrorBufferBytes = 512u;
    usize count = 0u;
    char err_buf[kErrorBufferBytes]{};
    library = std::unique_ptr<void, Close>{create(source, &count, &movie_id, err_buf, sizeof(err_buf)), close};
    if (!library) {
        std::cerr << "Media catalog failed: " << err_buf << '\n';
        return false;
    }
    names.clear();
    names.reserve(count);
    for (usize i = 0u; i < count; ++i) {
        const cstr label = name_at(library.get(), i);
        names.emplace_back(label ? label : "");
    }
    return true;
}

Media::Playlist::Track Media::Playlist::Decode(MediaApi api, void* catalog, u32 id) {
    Track track;
    track.id = id;
    if (!api.select || !api.info || !api.frame || !api.release) {
        track.error = "media adapter unavailable";
        return track;
    }
    constexpr usize kErrorBufferBytes = 512u;
    char err_buf[kErrorBufferBytes]{};
    const std::unique_ptr<void, ReleaseTrack> raw(api.select(catalog, id, err_buf, sizeof(err_buf)), api.release);
    if (!raw) {
        track.error = err_buf[0] != '\0' ? Str{err_buf} : Str{"media selection failed"};
        return track;
    }
    u32 sample_rate = 0u;
    u32 channels = 0u;
    const f32* samples = nullptr;
    usize sample_count = 0u;
    usize frame_count = 0u;
    if (!api.info(raw.get(), &sample_rate, &channels, &samples, &sample_count, &frame_count, &track.fps, &track.loop)) {
        track.error = "media track info failed";
        return track;
    }
    track.clip.sample_rate = sample_rate;
    track.clip.channels = channels;
    if (samples && sample_count > 0u) track.clip.pcm_interleaved.assign(samples, samples + sample_count);
    track.images.reserve(frame_count);
    for (usize i = 0u; i < frame_count; ++i) {
        u32 width = 0u;
        u32 height = 0u;
        const u8* rgba = nullptr;
        usize rgba_size = 0u;
        u32 layer = 0u;
        if (!api.frame(raw.get(), i, &width, &height, &rgba, &rgba_size, &layer)) continue;
        sim::RenderImage img{};
        img.width = width;
        img.height = height;
        img.layer = layer;
        if (rgba && rgba_size > 0u) {
            img.rgba.resize(rgba_size);
            std::memcpy(img.rgba.data(), rgba, rgba_size);
        }
        track.images.push_back(std::move(img));
    }
    return track;
}

void Media::Playlist::Update(const sim::RenderFrameOutput& frame) {
    if (frame.background_music != score.requested) score.Request(frame.background_music);
    score.Update(*this, !skip_audio_decode);
    if (frame.stop_media) preview.Request(0);
    if (frame.media_selection) preview.Request(frame.media_selection);
    if (preview.Update(*this)) {
        video_position = 0;
        video = !preview.Current().images.empty();
    }
}

void Media::Playlist::MixContinuousPcmRt(float* output, u32 count, u32 channels) noexcept {
    constexpr usize kPcmPrimeFrames = 2048u;
    if (!primed && pcm.size() < kPcmPrimeFrames) {
        pcm_ramp.RenderUnderrunInterleaved(output, count, channels);
        return;
    }
    if (!primed) {
        primed = true;
        pcm_ramp.TriggerFadeIn(1.0f);
    }
    Vec2 value{};
    for (u32 i = 0u; i < count; ++i) {
        if (!pcm.Pop(value)) {
            underruns.fetch_add(1, std::memory_order_relaxed);
            primed = false;
            pcm_ramp.BeginUnderrunDecay();
            pcm_ramp.RenderUnderrunInterleaved(output + static_cast<usize>(i) * 2u, count - i, channels);
            return;
        }
        f32 l = value.x;
        f32 r = value.y;
        pcm_ramp.ProcessStereoFrame(l, r);
        output[static_cast<usize>(i) * 2u] = l;
        output[static_cast<usize>(i) * 2u + 1u] = r;
    }
}

void Media::Playlist::MixTracksRt(float* output, u32 count, u32 channels) noexcept {
    const auto& background = score.Acquire();
    const auto& selection = preview.Acquire();
    const auto samples = usize{count} * channels;
    const f32 music_scale = music_gain.load(std::memory_order_relaxed);
    // A one-shot can end partway through the device buffer. Resume the
    // paused score at its next sample without a block of silence, applying a cosine fade on transitions.
    const auto played = preview.Render(selection, output, samples, music_scale);
    const u32 active_id = played ? selection.id : background.id;
    if (active_id != last_active_id) {
        last_active_id = active_id;
        track_ramp.TriggerFadeIn(1.0f);
    }
    if (played > 0u) {
        track_ramp.ProcessInterleaved(output, static_cast<u32>(played / channels), channels);
    }
    if (played < samples) {
        if (played > 0u) track_ramp.TriggerFadeIn(1.0f);
        const auto score_rendered = score.Render(background, output + played, samples - played, music_scale);
        if (score_rendered > 0u) {
            track_ramp.ProcessInterleaved(output + played, static_cast<u32>(score_rendered / channels), channels);
        }
    }
    active.store(active_id, std::memory_order_relaxed);
}

void Media::Playlist::Mix(void* user, float* output, u32 count, u32 channels, u32 sample_rate) {
    if (channels != 2 || count == 0u) return;
    auto& self = *static_cast<Playlist*>(user);
    const u32 effective_rate = sample_rate > 0u ? sample_rate : core::audio::kDefaultRampSampleRateHz;
    if (self.ramp_sample_rate != effective_rate) {
        self.ramp_sample_rate = effective_rate;
        self.pcm_ramp.Configure(effective_rate);
        self.track_ramp.Configure(effective_rate);
    }
    if (self.continuous) {
        self.MixContinuousPcmRt(output, count, channels);
        return;
    }
    self.MixTracksRt(output, count, channels);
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

bool Media::Playlist::Stream::Update(const Playlist& playlist, bool allow_async_decode) {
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
        if (!allow_async_decode) return false;
        pending = false;
        decoding =
            std::async(std::launch::async, &Playlist::Decode, playlist.media_api, playlist.library.get(), *requested);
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
