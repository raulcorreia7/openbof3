#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/source.hpp>

#include "media/internal.hpp"

#include <format>
#include <iostream>
#include <memory>
#include <utility>

namespace client {

namespace {

using core::byte;
using core::f32;
using core::Opt;
using core::StrView;
using core::u8;
using core::usize;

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
    const auto candidates = core::BuildSemanticCandidates(core::SemanticNamespace::Audio, logical_id);
    if (!candidates) return std::nullopt;
    for (const auto& slot : snap.Mounts()) {
        if (!slot.provider) continue;
        for (const auto& cand : *candidates) {
            if (cand.path == tried_path) continue;
            const auto bytes = io::ReadBoundedFromMount(*slot.provider, cand.path, spec.max_asset_bytes);
            if (!bytes) continue;
            found_any = true;
            if (auto clip = DecodeAudioMemory(*bytes, sample_rate, 2u)) return std::move(*clip);
        }
    }
    return std::nullopt;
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
        clips.push_back(clip ? std::move(*clip) : AudioClip{});
    }
}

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
    const StrView movie = movie_path ? movie_path : "";
    if (movie == "disc" || (movie.empty() && movie_id)) {
        return OpenDiscIntro(adapter, opening_skip_mask);
    }
    if (!movie.empty() && movie != "none") {
        movie_out = core::MakeHeapBox<Movie>();
        return movie_out->Open(movie_path, audio);
    }
    return true;
}

u64 Media::VideoStreams::CbOpen(void* ctx, contract::StrView path) noexcept {
    auto* self = static_cast<VideoStreams*>(ctx);
    if (!self || !path.utf8 || path.size == 0u || !core::HasAv1MovieCapability()) return 0u;
    try {
        const StrView path_sv{path.utf8, path.size};
        if (self->vfs == nullptr) return 0u;
        const auto snap = self->vfs->Snapshot();
        const usize max_movie_bytes = core::GetSemanticNamespaceSpec(core::SemanticNamespace::Movies).max_asset_bytes;
        Str resolved_path;
        if (const auto hit = core::ResolveSemanticPath(snap, core::SemanticNamespace::Movies, path_sv)) {
            resolved_path = hit->path;
        } else {
            resolved_path = Str(path_sv);
        }
        auto vfs_source = snap.Open(resolved_path);
        if (!vfs_source || (*vfs_source)->size() == 0u || (*vfs_source)->size() > static_cast<u64>(max_movie_bytes)) {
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

bool Media::VideoStreams::CbReadFrame(void* ctx, u64 handle, contract::VideoFrame* out_frame) noexcept {
    auto* self = static_cast<VideoStreams*>(ctx);
    if (!self || handle == 0u || !out_frame) return false;
    const auto it = self->active.find(handle);
    if (it == self->active.end() || !it->second.decoder || it->second.decoder->HasEnded()) return false;
    try {
        auto& entry = it->second;
        if (!entry.decoder->DecodeNextFrameRgba(entry.rgba)) return false;
        const f64 fps = entry.decoder->Framerate() > 0.0 ? entry.decoder->Framerate() : 30.0;
        out_frame->width = entry.decoder->Width();
        out_frame->height = entry.decoder->Height();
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

void Media::VideoStreams::CbClose(void* ctx, u64 handle) noexcept {
    auto* self = static_cast<VideoStreams*>(ctx);
    if (!self || handle == 0u) return;
    try {
        self->active.erase(handle);
    } catch (...) {
        return;
    }
}

void Media::BindVideoProvider(sim::HostBridge& bridge, const io::AsyncVFS* vfs) noexcept {
    if (!m_impl) return;
    m_impl->video_streams.vfs = vfs;
    bridge.video_provider.context = &m_impl->video_streams;
    bridge.video_provider.open = &VideoStreams::CbOpen;
    bridge.video_provider.read_frame = &VideoStreams::CbReadFrame;
    bridge.video_provider.close = &VideoStreams::CbClose;
}

} // namespace client
