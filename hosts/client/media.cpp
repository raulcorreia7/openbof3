#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/source.hpp>

#include "media/internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <chrono>
#include <format>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace client {

namespace {

Opt<std::vector<byte>> ReadVfsBytes(const io::Vfs& snap, StrView path, usize max_bytes) {
    const auto st = snap.Stat(path);
    if (!st || st->directory) return std::nullopt;
    if (max_bytes > 0u && st->size > static_cast<u64>(max_bytes)) return std::nullopt;
    std::vector<byte> buf(static_cast<usize>(st->size));
    if (st->size > 0u) {
        const auto read = snap.ReadRange(path, 0u, std::span<std::byte>{buf});
        if (!read || *read != buf.size()) return std::nullopt;
    }
    return buf;
}

Opt<std::vector<byte>> ReadMountBytes(const io::Mount& mount, StrView path, usize max_bytes) {
    const auto st = mount.Stat(path);
    if (!st || st->directory) return std::nullopt;
    if (max_bytes > 0u && st->size > static_cast<u64>(max_bytes)) return std::nullopt;
    auto opened = mount.Open(path);
    if (!opened) return std::nullopt;
    std::vector<byte> buf(static_cast<usize>(st->size));
    if (!buf.empty() && !io::ReadExact(**opened, 0u, std::span<std::byte>{buf})) return std::nullopt;
    return buf;
}

Opt<AudioClip> TryDecodeSemanticAudio(const io::Vfs& snap, StrView logical_id, u32 sample_rate, bool& found_any) {
    found_any = false;
    const auto& spec = core::GetSemanticNamespaceSpec(core::SemanticNamespace::Audio);
    Str tried_path;
    if (const auto hit = core::ResolveSemanticPath(snap, core::SemanticNamespace::Audio, logical_id)) {
        found_any = true;
        tried_path = hit->path;
        if (const auto bytes = ReadVfsBytes(snap, hit->path, spec.max_asset_bytes)) {
            if (auto clip = DecodeAudioMemory(*bytes, sample_rate, 2u)) return std::move(*clip);
        }
    }
    // Mount-first capability fallback: if the primary format in the winning mount could not decode,
    // probe remaining supported extensions within higher-priority mounts before descending.
    const auto candidates = core::BuildSemanticCandidates(core::SemanticNamespace::Audio, logical_id);
    if (!candidates) return std::nullopt;
    for (const auto& slot : snap.Mounts()) {
        if (!slot.provider) continue;
        for (const auto& cand : *candidates) {
            if (cand.path == tried_path) continue;
            const auto bytes = ReadMountBytes(*slot.provider, cand.path, spec.max_asset_bytes);
            if (!bytes) continue;
            found_any = true;
            if (auto clip = DecodeAudioMemory(*bytes, sample_rate, 2u)) return std::move(*clip);
        }
    }
    return std::nullopt;
}

void LoadVfsAudioClips(const io::AsyncVFS& vfs, u32 sample_rate, std::vector<AudioClip>& clips) {
    constexpr u32 kMaxSfxSlots = 512u;
    const auto snap = vfs.Snapshot();
    bool found_startup = false;
    if (auto clip = TryDecodeSemanticAudio(snap, "startup", sample_rate, found_startup)) {
        clips.push_back(std::move(*clip));
    }
    if (clips.empty()) {
        clips.emplace_back();
    }
    for (u32 i = 1u; i <= kMaxSfxSlots; ++i) {
        const Str logical_id = std::format("sfx/{:04}", i);
        bool found_slot = false;
        auto clip = TryDecodeSemanticAudio(snap, logical_id, sample_rate, found_slot);
        if (!found_slot) break;
        if (clip) {
            clips.push_back(std::move(*clip));
        } else {
            clips.emplace_back();
        }
    }
}

bool LoadAdapterAudioClips(const platform::os::DynLib& adapter, cstr source, std::vector<AudioClip>& clips) {
    using OpenAudio = void* (*)(cstr, usize*, char*, usize);
    using GetClip = bool (*)(void*, usize, u32*, u32*, const f32**, usize*);
    using CloseAudio = void (*)(void*);
    const auto open_audio = reinterpret_cast<OpenAudio>(adapter.Symbol("engine_adapter_open_audio"));
    const auto get_clip = reinterpret_cast<GetClip>(adapter.Symbol("engine_adapter_get_audio_clip"));
    const auto close_audio = reinterpret_cast<CloseAudio>(adapter.Symbol("engine_adapter_close_audio"));
    if (!open_audio || !get_clip || !close_audio) return true;
    usize count = 0u;
    constexpr usize kAudioErrBufBytes = 512u;
    char err_buf[kAudioErrBufBytes]{};
    const std::unique_ptr<void, CloseAudio> audio_handle(open_audio(source, &count, err_buf, sizeof(err_buf)),
                                                         close_audio);
    if (!audio_handle) {
        std::cerr << "Audio asset decoding failed: " << err_buf << '\n';
        return false;
    }
    clips.clear();
    clips.reserve(count);
    for (usize i = 0u; i < count; ++i) {
        u32 sample_rate = 0u;
        u32 channels = 0u;
        const f32* samples = nullptr;
        usize sample_count = 0u;
        if (!get_clip(audio_handle.get(), i, &sample_rate, &channels, &samples, &sample_count)) {
            clips.emplace_back();
            continue;
        }
        AudioClip clip{};
        clip.sample_rate = sample_rate;
        clip.channels = channels;
        if (samples && sample_count > 0u) clip.pcm_interleaved.assign(samples, samples + sample_count);
        clips.push_back(std::move(clip));
    }
    return true;
}

} // namespace

bool Media::Playlist::LoadAudioAssets(const platform::os::DynLib& adapter, cstr source, std::vector<AudioClip>& clips,
                                      std::vector<Str>* catalog, bool load_clips) {
    if (!source || !*source || !adapter.IsLoaded()) return true;
    if (load_clips && !LoadAdapterAudioClips(adapter, source, clips)) return false;
    std::vector<Str> names;
    return OpenCatalog(adapter, source, catalog ? *catalog : names);
}

bool Media::Playlist::OpenDiscIntro(const platform::os::DynLib& adapter, u32& opening_skip_mask) {
    if (!movie_id) {
        std::cerr << "The content adapter has no supported movie decoder or movie asset.\n";
        return false;
    }
    auto intro = Decode(media_api, library.get(), movie_id);
    if (intro.images.empty()) {
        std::cerr << "Intro movie failed: " << intro.error << '\n';
        return false;
    }
    using Policy = void (*)(u32*, u32*);
    const auto policy = reinterpret_cast<Policy>(adapter.Symbol("engine_opening_policy"));
    if (policy) {
        u32 limit = 0;
        policy(&limit, &opening_skip_mask);
        if (limit && limit < intro.images.size()) intro.images.resize(limit);
    }
    preview.Publish(std::move(intro));
    video = true;
    return true;
}

bool Media::Playlist::OpenConfiguredMovie(const platform::os::DynLib& adapter, cstr movie_path,
                                          core::memory::HeapBox<Movie>& movie_out, SoundWorld& audio,
                                          u32& opening_skip_mask) {
    const core::StrView movie = movie_path ? movie_path : "";
    if (movie == "disc" || (movie.empty() && movie_id)) {
        return OpenDiscIntro(adapter, opening_skip_mask);
    }
    if (!movie.empty() && movie != "none") {
        movie_out = core::MakeHeapBox<Movie>();
        return movie_out->Open(movie_path, audio);
    }
    return true;
}

struct Media::VideoStreams {
    struct Entry {
        std::unique_ptr<core::IMovieSource> decoder;
        std::vector<byte> rgba;
        f64 pts_seconds = 0.0;
    };

    const io::AsyncVFS* vfs = nullptr;
    u64 next_handle = 1u;
    ankerl::unordered_dense::map<u64, Entry> active;

    static u64 CbOpen(void* ctx, contract::StrView path) noexcept {
        auto* self = static_cast<VideoStreams*>(ctx);
        if (!self || !path.utf8 || path.size == 0u || !core::HasAv1MovieCapability()) return 0u;
        try {
            const StrView path_sv{path.utf8, path.size};
            if (self->vfs == nullptr) return 0u;
            const auto snap = self->vfs->Snapshot();
            const usize max_movie_bytes =
                core::GetSemanticNamespaceSpec(core::SemanticNamespace::Movies).max_asset_bytes;
            Str resolved_path;
            if (const auto hit = core::ResolveSemanticPath(snap, core::SemanticNamespace::Movies, path_sv)) {
                resolved_path = hit->path;
            } else {
                resolved_path = Str(path_sv);
            }
            auto vfs_source = snap.Open(resolved_path);
            if (!vfs_source || (*vfs_source)->size() == 0u ||
                (*vfs_source)->size() > static_cast<u64>(max_movie_bytes)) {
                return 0u;
            }
            std::shared_ptr<const io::ByteSource> streaming_source{std::move(*vfs_source)};
            auto opened = core::OpenWebmAv1Movie(std::move(streaming_source));
            if (!opened) return 0u;
            const u64 handle = self->next_handle++;
            self->active.emplace(handle, Entry{std::move(*opened), {}, 0.0});
            return handle;
        } catch (...) {
            return 0u;
        }
    }

    static bool CbReadFrame(void* ctx, u64 handle, contract::VideoFrame* out_frame) noexcept {
        auto* self = static_cast<VideoStreams*>(ctx);
        if (!self || handle == 0u || !out_frame) return false;
        const auto it = self->active.find(handle);
        if (it == self->active.end() || !it->second.decoder || it->second.decoder->HasEnded()) return false;
        try {
            auto& entry = it->second;
            if (!entry.decoder->DecodeNextFrameRgba(entry.rgba)) return false;
            const u32 w = entry.decoder->Width();
            const u32 h = entry.decoder->Height();
            const f64 fps = entry.decoder->Framerate() > 0.0 ? entry.decoder->Framerate() : 30.0;
            out_frame->width = w;
            out_frame->height = h;
            out_frame->rgba8 = reinterpret_cast<const u8*>(entry.rgba.data());
            out_frame->byte_count = entry.rgba.size();
            out_frame->pts_seconds = entry.pts_seconds;
            out_frame->end_of_stream = entry.decoder->HasEnded();
            entry.pts_seconds += 1.0 / fps;
            return true;
        } catch (...) {
            return false;
        }
    }

    static void CbClose(void* ctx, u64 handle) noexcept {
        auto* self = static_cast<VideoStreams*>(ctx);
        if (!self || handle == 0u) return;
        try {
            self->active.erase(handle);
        } catch (...) {
            return;
        }
    }
};

struct Media::Impl {
    Playlist playlist{};
    VideoStreams video_streams{};
};

Media::Media() : m_impl(core::MakeHeapBox<Impl>()) {}
Media::~Media() = default;

void Media::BindVideoProvider(sim::HostBridge& bridge, const io::AsyncVFS* vfs) noexcept {
    if (!m_impl) return;
    m_impl->video_streams.vfs = vfs;
    bridge.video_provider.context = &m_impl->video_streams;
    bridge.video_provider.open = &VideoStreams::CbOpen;
    bridge.video_provider.read_frame = &VideoStreams::CbReadFrame;
    bridge.video_provider.close = &VideoStreams::CbClose;
}

void Media::SyncFrameAudioAssets(sim::RenderFrameOutput& frame) {
    if (m_audio) {
        for (const auto& bank : frame.audio_banks) {
            if (bank.bank_id == 0u || bank.bytes.empty()) continue;
            if (auto decoded = DecodeAudioMemory(bank.bytes, m_audio->SampleRate(), m_audio->Channels())) {
                m_bank_clips.insert_or_assign(bank.bank_id, std::move(*decoded));
            }
        }
        for (const auto& synth : frame.audio_synths) {
            if (synth.fn == nullptr || synth.name.empty()) continue;
            m_attached_synth_name = synth.name;
            const AudioSynthNode node{ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode),
                                      m_attached_synth_name.c_str(), synth.user_data, synth.fn};
            (void)m_audio->AttachSynthNode(node);
        }
    }
    frame.audio_banks.clear();
    frame.audio_synths.clear();
}

void Media::PlayVoiceCommand(const sim::AudioCommand& cmd, const Vec3& listener_pos) {
    if (!m_audio) return;
    const AudioClip* clip = nullptr;
    if (const auto it = m_bank_clips.find(cmd.id); it != m_bank_clips.end()) {
        clip = &it->second;
    } else if (cmd.id < m_clips.size()) {
        clip = &m_clips[static_cast<usize>(cmd.id)];
    }
    if (clip == nullptr) return;
    const Vec3 pos = cmd.spatial ? cmd.position : listener_pos;
    const VoiceHandle vh = m_audio->PlayVoice(clip, pos, cmd.gain, cmd.loop);
    if (vh.Valid()) m_voice_handles.insert_or_assign(cmd.id, vh);
}

void Media::ApplyVoiceParams(const sim::AudioCommand& cmd) {
    if (!m_audio) return;
    VoiceHandle vh{static_cast<u32>(cmd.id)};
    if (const auto it = m_voice_handles.find(cmd.id); it != m_voice_handles.end()) {
        vh = it->second;
    }
    if (!vh.Valid()) return;
    (void)m_audio->SetVoiceAutoVol(vh, cmd.gain, 0.0f);
    (void)m_audio->SetVoicePitchRatio(vh, cmd.pitch);
    (void)m_audio->SetVoicePan(vh, cmd.pan);
}

void Media::ApplyAudioCommand(const sim::AudioCommand& cmd, sim::RenderFrameOutput& frame) {
    switch (cmd.kind) {
    case sim::AudioCommand::Kind::PlayMusic:
        frame.background_music = static_cast<u32>(cmd.id);
        frame.stop_media = false;
        break;
    case sim::AudioCommand::Kind::StopMusic:
        frame.background_music = 0u;
        frame.stop_media = true;
        break;
    case sim::AudioCommand::Kind::PlaySound:
        frame.audio_triggers.push_back({static_cast<u32>(cmd.id), cmd.gain, cmd.position, cmd.spatial});
        break;
    case sim::AudioCommand::Kind::PlayVoice:
        PlayVoiceCommand(cmd, frame.audio_mix.listener_pos);
        break;
    case sim::AudioCommand::Kind::SetReverb:
        if (m_audio) m_audio->SetReverbEnabled(cmd.mode != 0u);
        break;
    case sim::AudioCommand::Kind::SetVoiceParams:
        ApplyVoiceParams(cmd);
        break;
    }
}

void Media::ApplyFrameAudio(sim::RenderFrameOutput& frame) {
    SyncFrameAudioAssets(frame);
    if (frame.audio_commands.empty()) return;
    for (const auto& cmd : frame.audio_commands) {
        ApplyAudioCommand(cmd, frame);
    }
    frame.audio_commands.clear();
}

bool Media::Open(const platform::os::DynLib& adapter, cstr source, cstr movie_path, std::vector<Str>* catalog,
                 bool mute_audio, u32 stream_rate, const io::AsyncVFS* vfs, bool capture_pcm) {
    if (m_audio && m_audio->IsOutputStreamOpen()) return false;
    const bool skip_audio_synth = mute_audio && !capture_pcm;
    m_impl->playlist.skip_audio_decode = skip_audio_synth;
    m_impl->playlist.continuous = stream_rate != 0;
    const u32 target_rate = stream_rate ? stream_rate : 48000u;
    m_audio = core::MakeHeapBox<SoundWorld>(target_rate);
    if (!m_impl->playlist.LoadAudioAssets(adapter, source, m_clips, catalog, !skip_audio_synth)) return false;
    if (!skip_audio_synth && m_clips.empty() && vfs != nullptr && !adapter.IsLoaded()) {
        LoadVfsAudioClips(*vfs, target_rate, m_clips);
    }
    if (!m_clips.empty() && !m_clips.front().pcm_interleaved.empty()) {
        m_impl->playlist.startup = &m_clips.front();
        m_impl->playlist.score.Request(std::nullopt);
        m_impl->playlist.score.Update(m_impl->playlist);
    }
    if (!m_impl->playlist.OpenConfiguredMovie(adapter, movie_path, m_movie, *m_audio, m_opening_skip_mask))
        return false;
    if (!m_movie && !m_impl->playlist.Attach(*m_audio)) return false;
    m_movie_state = PlayingMovie() ? MoviePlaybackState::Opening : MoviePlaybackState::Idle;
    if (!mute_audio && !m_audio->OpenOutputStream()) {
        std::cerr << "Warning: audio output unavailable on this host; continuing in silent mode.\n";
    }
    return true;
}

u32 Media::RequestedScore() const noexcept {
    return m_impl->playlist.score.requested.value_or(0u);
}

u32 Media::ActiveSelection() const {
    return m_impl->playlist.active.load(std::memory_order_relaxed);
}

bool Media::PlayingMovie() const {
    return m_impl->playlist.video || (m_movie && m_movie->decoder);
}

bool Media::ShouldSkip(const sim::InputSnapshot& input) const {
    if (!PlayingMovie()) return false;
    if (m_opening_skip_mask) return ((input.held_mask | input.pressed_mask) & m_opening_skip_mask) != 0;
    return (input.pressed_mask & (sim::HostInputConfirm | sim::HostInputCancel)) != 0;
}

void Media::SkipMovie() {
    m_movie_state = MoviePlaybackState::Stopping;
    m_opening_skip_mask = 0;
    if (m_impl->playlist.video) {
        // Only the main thread uses images. Release them now even if a muted device
        // never acknowledges the audio slot change.
        m_impl->playlist.preview.Current().images.clear();
        m_impl->playlist.video = false;
        m_impl->playlist.preview.Request(0);
    } else if (m_movie && m_movie->decoder) {
        m_movie->decoder.reset();
        (void)m_impl->playlist.Attach(*m_audio);
    }
    m_movie_state = MoviePlaybackState::Idle;
}

namespace {
void Present(sim::RenderFrameOutput& frame, const sim::RenderImage& image, u32 width, u32 height) {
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

void Media::Submit(Span<const i16> stereo, sim::RenderFrameOutput& frame, Playback mode) {
    if (stereo.empty() || !m_audio->IsOutputStreamOpen() || (m_movie && m_movie->decoder)) return;
    m_impl->playlist.continuous = true;
    auto& sink = m_impl->playlist;
    sink.submitted += stereo.size() / 2u;
    for (usize i = 0; i + 1 < stereo.size(); i += 2) {
        const Vec2 sample{static_cast<f32>(stereo[i]) / 32768.0f, static_cast<f32>(stereo[i + 1]) / 32768.0f};
        if (sink.pcm.Push(sample)) continue;
        if (mode == Playback::Live) {
            sink.dropped += (stereo.size() - i) / 2u;
            break;
        }
        // An unpaced script can generate seconds of audio before the device
        // consumes its first buffer. Only the script producer may wait.
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!sink.pcm.Push(sample)) {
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

bool Media::PresentOpening(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    if (m_movie_state != MoviePlaybackState::Opening) return false;
    if (PresentVideo(frame, dt, width, height)) return true;
    // Clean transition clear: prevent stale RGB24/RGBA frame flashes when switching to gameplay.
    frame.images.clear();
    frame.clear_color = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    return false;
}

bool Media::PresentVideo(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    const auto elapsed = std::clamp(dt, 0.0, 0.25);
    if (m_movie && m_movie->decoder) {
        const bool active = m_movie->Step(elapsed);
        m_movie_frames = m_movie->frames;
        if (active) {
            if (m_movie_state == MoviePlaybackState::Idle) m_movie_state = MoviePlaybackState::InGameStream;
            Present(frame, m_movie->image, width, height);
            return true;
        }
        SkipMovie();
        frame.images.clear();
        frame.clear_color = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    if (m_impl->playlist.video) {
        const auto& track = m_impl->playlist.preview.Current();
        const auto index = static_cast<usize>(m_impl->playlist.video_position);
        m_impl->playlist.video_position += elapsed * track.fps;
        if (index < track.images.size()) {
            if (m_movie_state == MoviePlaybackState::Idle) m_movie_state = MoviePlaybackState::InGameStream;
            m_movie_frames = index + 1;
            Present(frame, track.images[index], width, height);
            return true;
        }
        SkipMovie();
        frame.images.clear();
        frame.clear_color = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    return false;
}

void Media::Update(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    m_last_trigger_count = 0u;
    m_audio->SetBusMix(frame.audio_mix.master, frame.audio_mix.sfx, frame.audio_mix.mono);
    m_impl->playlist.music_gain.store(std::clamp(frame.audio_mix.music, 0.0f, 2.0f), std::memory_order_relaxed);
    (void)m_audio->SetListener(frame.audio_mix.listener_pos, frame.audio_mix.listener_right);
    m_impl->playlist.Update(frame);
    if (PresentVideo(frame, dt, width, height)) {
        frame.audio_triggers.clear();
        return;
    }
    m_last_trigger_count = frame.audio_triggers.size();
    for (const auto& trigger : frame.audio_triggers) {
        const usize index = static_cast<usize>(trigger.sound_id) + 1;
        const Vec3 pos = trigger.spatial ? trigger.world_pos : frame.audio_mix.listener_pos;
        if (index < m_clips.size()) (void)m_audio->PlayClip(&m_clips[index], pos, trigger.gain);
    }
    frame.audio_triggers.clear();
}

void Media::Shutdown() noexcept {
    if (m_audio) {
        (void)m_audio->DetachSynthNode();
        m_audio.reset();
    }
    m_attached_synth_name.clear();
}

} // namespace client
