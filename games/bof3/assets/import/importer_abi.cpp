#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

extern "C" bool engine_load_content_with_mods(const char* source, core::Span<const core::Str> paths,
                                              sim::ContentPackage* package, core::Str* error);

namespace bof3::assets::import {
extern "C" bool engine_cook_pack(const char* source, core::Span<const core::Str> mods, const char* output_zip,
                                 core::Str* error);
} // namespace bof3::assets::import

namespace {

using namespace core;

void WriteError(char* buf, usize capacity, StrView msg) noexcept {
    if (!buf || capacity == 0u) return;
    const usize copy_len = std::min(msg.size(), capacity - 1u);
    if (copy_len > 0u) std::memcpy(buf, msg.data(), copy_len);
    buf[copy_len] = '\0';
}

struct ContentHolder {
    sim::ContentPackage package;
};

void ReleaseContentHolder(void* raw) noexcept {
    std::unique_ptr<ContentHolder> owned{static_cast<ContentHolder*>(raw)};
    owned.reset();
}

struct AudioCatalogHandle {
    std::vector<core::AudioClip> clips;
};

struct MediaCatalogWrapper {
    void* raw_catalog = nullptr;
    std::vector<Str> names;
};

struct MediaTrackHandle {
    core::AudioClip clip;
    std::vector<sim::RenderImage> frames;
    f32 fps = 0.0f;
    bool loop = false;
};

constexpr u64 kCookedHeaderByteSize = sizeof(u64) + sizeof(u32) + sizeof(u64) + sizeof(u32) + sizeof(u32);
constexpr u64 kRenderImageFixedBytes = sizeof(f32) * 4u + sizeof(u32) * 4u;

bool ParseAreaChunkIndex(StrView path, u32& out_index) noexcept {
    constexpr StrView kPrefix{"cooked/bof3/areas/"};
    constexpr StrView kAreaPrefix{"area_"};
    constexpr StrView kSuffix{".bin"};
    if (!path.starts_with(kPrefix) || !path.ends_with(kSuffix)) return false;
    StrView digits = path.substr(kPrefix.size(), path.size() - kPrefix.size() - kSuffix.size());
    if (digits.starts_with(kAreaPrefix)) digits.remove_prefix(kAreaPrefix.size());
    if (digits.empty()) return false;
    constexpr u32 kDecimalRadix = 10u;
    u64 val = 0u;
    for (const char ch : digits) {
        if (ch < '0' || ch > '9') return false;
        val = val * kDecimalRadix + static_cast<u64>(ch - '0');
        if (val > std::numeric_limits<u32>::max()) return false;
    }
    out_index = static_cast<u32>(val);
    return true;
}

[[nodiscard]] u64 ComputeRenderImageTableSize(Span<const sim::RenderImage> images, bool sparse) noexcept {
    u64 total = sizeof(u8) + sizeof(u32);
    if (sparse) total += sizeof(u32);
    for (const sim::RenderImage& img : images) {
        const u64 pixels = static_cast<u64>(img.view.empty() ? img.rgba.size() : img.view.size());
        if (sparse && pixels == 0u && img.width == 0u) continue;
        if (sparse) total += sizeof(u32);
        total += kRenderImageFixedBytes + pixels;
    }
    return total;
}

bool EncodeRequestedChunk(const bof3::GameContent& content, StrView path, std::vector<byte>& out_bytes,
                          Str& out_error) {
    if (path == bof3::kCookedHeaderPath) {
        const bof3::CookedContentHeader hdr{bof3::GameContent::kSchema, static_cast<u32>(content.AreaCount()), 0u};
        out_bytes = bof3::EncodeCookedHeader(hdr);
        return true;
    }
    if (path == bof3::kCookedCatalogPath) {
        out_bytes = bof3::EncodeCookedCatalog(content);
        return true;
    }
    if (path == bof3::kCookedSpritesPath) {
        out_bytes = bof3::EncodeRenderImageTable(content.sprites, false);
        return true;
    }
    if (path == bof3::kCookedArtPath) {
        out_bytes = bof3::EncodeRenderImageTable(content.art, false);
        return true;
    }
    if (path == bof3::kCookedEnemiesPath) {
        out_bytes = bof3::EncodeRenderImageTable(content.enemies, true);
        return true;
    }
    u32 area_idx = 0u;
    if (ParseAreaChunkIndex(path, area_idx)) {
        bof3::FieldMap area{};
        if (!content.LoadArea(area_idx, area, &out_error)) {
            if (out_error.empty()) out_error = "failed to decode area";
            return false;
        }
        out_bytes = bof3::EncodeFieldMap(area);
        return true;
    }
    out_error = "unknown cooked chunk path";
    return false;
}

std::vector<Str> CollectModPaths(const char* const* mod_paths, usize mod_count) {
    std::vector<Str> mods;
    if (!mod_paths || mod_count == 0u) return mods;
    mods.reserve(mod_count);
    for (usize i = 0u; i < mod_count; ++i) {
        if (mod_paths[i]) mods.emplace_back(mod_paths[i]);
    }
    return mods;
}

} // namespace

struct bof3_importer_handle {
    Str source_path;
    sim::ContentPackage package;
    std::vector<byte> last_chunk;
    std::shared_ptr<const std::vector<byte>> active_chunk;
    core::StringMap<u64> stat_cache;
};

namespace bof3::assets::import {

bool ImporterChunkExists(const Bof3ImporterHandle* handle, StrView chunk_path) noexcept {
    if (handle == nullptr || handle->package.schema != bof3::GameContent::kSchema || !handle->package.data) {
        return false;
    }
    if (chunk_path == bof3::kCookedHeaderPath || chunk_path == bof3::kCookedCatalogPath ||
        chunk_path == bof3::kCookedSpritesPath || chunk_path == bof3::kCookedArtPath ||
        chunk_path == bof3::kCookedEnemiesPath) {
        return true;
    }
    u32 area_idx = 0u;
    if (ParseAreaChunkIndex(chunk_path, area_idx)) {
        const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
        return area_idx < content.AreaCount();
    }
    return false;
}

bool ImporterStatChunk(Bof3ImporterHandle* handle, StrView chunk_path, u64& out_size) {
    out_size = 0u;
    if (!ImporterChunkExists(handle, chunk_path)) return false;
    if (chunk_path == bof3::kCookedHeaderPath) {
        out_size = kCookedHeaderByteSize;
        return true;
    }
    const Str key{chunk_path};
    if (const auto it = handle->stat_cache.find(key); it != handle->stat_cache.end()) {
        out_size = it->second;
        return true;
    }
    const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
    if (chunk_path == bof3::kCookedSpritesPath) {
        out_size = ComputeRenderImageTableSize(content.sprites, false);
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    if (chunk_path == bof3::kCookedArtPath) {
        out_size = ComputeRenderImageTableSize(content.art, false);
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    if (chunk_path == bof3::kCookedEnemiesPath) {
        out_size = ComputeRenderImageTableSize(content.enemies, true);
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    u32 area_idx = 0u;
    if (ParseAreaChunkIndex(chunk_path, area_idx) && content.area_source_ctx != nullptr) {
        std::shared_ptr<const std::vector<byte>> encoded;
        Str err;
        if (!LoadLazyAreaEncoded(content, area_idx, encoded, &err)) return false;
        out_size = static_cast<u64>(encoded->size());
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    std::vector<byte> encoded;
    Str err;
    if (!EncodeRequestedChunk(content, chunk_path, encoded, err)) return false;
    out_size = static_cast<u64>(encoded.size());
    handle->stat_cache.emplace(key, out_size);
    return true;
}

std::vector<Str> ImporterListChunks(const Bof3ImporterHandle* handle, StrView prefix) {
    std::vector<Str> out;
    if (handle == nullptr || handle->package.schema != bof3::GameContent::kSchema || !handle->package.data) {
        return out;
    }
    const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
    const auto push_if = [&](Str path) {
        if (prefix.empty() || path.starts_with(prefix)) out.push_back(std::move(path));
    };
    push_if(Str{bof3::kCookedHeaderPath});
    push_if(Str{bof3::kCookedCatalogPath});
    push_if(Str{bof3::kCookedSpritesPath});
    push_if(Str{bof3::kCookedArtPath});
    push_if(Str{bof3::kCookedEnemiesPath});
    const usize area_count = content.AreaCount();
    for (usize i = 0u; i < area_count; ++i) {
        push_if(bof3::CookedAreaPath(static_cast<u32>(i)));
    }
    return out;
}

} // namespace bof3::assets::import

extern "C" {

Bof3ImporterHandle* bof3_importer_open(const char* source_path, char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (!source_path || !*source_path) {
        WriteError(error_buf, error_capacity, "missing retail source path");
        return nullptr;
    }
    try {
        auto handle = std::make_unique<Bof3ImporterHandle>();
        handle->source_path = source_path;
        Str err;
        if (!engine_load_content(source_path, &handle->package, &err)) {
            WriteError(error_buf, error_capacity, err.empty() ? StrView{"failed to open retail source"} : StrView{err});
            return nullptr;
        }
        return handle.release();
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error opening retail source");
        return nullptr;
    }
}

bool bof3_importer_read_chunk(Bof3ImporterHandle* handle, const char* chunk_path, Bof3ImporterByteView* out_view,
                              char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (out_view) *out_view = {nullptr, 0u};
    if (!handle || !chunk_path || !*chunk_path || !out_view) {
        WriteError(error_buf, error_capacity, "invalid arguments to bof3_importer_read_chunk");
        return false;
    }
    if (handle->package.schema != bof3::GameContent::kSchema || !handle->package.data) {
        WriteError(error_buf, error_capacity, "importer handle has no loaded content");
        return false;
    }
    try {
        const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
        const StrView path_view{chunk_path};
        u32 area_idx = 0u;
        if (ParseAreaChunkIndex(path_view, area_idx) && content.area_source_ctx != nullptr) {
            std::shared_ptr<const std::vector<byte>> encoded;
            Str err;
            if (!bof3::assets::import::LoadLazyAreaEncoded(content, area_idx, encoded, &err)) {
                WriteError(error_buf, error_capacity, err.empty() ? StrView{"failed to decode area"} : StrView{err});
                return false;
            }
            handle->active_chunk = std::move(encoded);
            handle->stat_cache[Str{path_view}] = static_cast<u64>(handle->active_chunk->size());
            out_view->data =
                handle->active_chunk->empty() ? nullptr : reinterpret_cast<const u8*>(handle->active_chunk->data());
            out_view->size = handle->active_chunk->size();
            return true;
        }
        handle->active_chunk.reset();
        Str err;
        if (!EncodeRequestedChunk(content, path_view, handle->last_chunk, err)) {
            WriteError(error_buf, error_capacity, err);
            return false;
        }
        handle->stat_cache[Str{path_view}] = static_cast<u64>(handle->last_chunk.size());
        out_view->data = handle->last_chunk.empty() ? nullptr : reinterpret_cast<const u8*>(handle->last_chunk.data());
        out_view->size = handle->last_chunk.size();
        return true;
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error reading cooked chunk");
        return false;
    }
}

bool bof3_importer_cook_zip(const char* source_path, const char* const* mod_paths, usize mod_count,
                            const char* output_zip_path, char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (!source_path || !*source_path || !output_zip_path || !*output_zip_path) {
        WriteError(error_buf, error_capacity, "missing source or output pack path");
        return false;
    }
    try {
        std::vector<Str> mods;
        mods.reserve(mod_count);
        for (usize i = 0u; i < mod_count; ++i) {
            if (mod_paths && mod_paths[i]) mods.emplace_back(mod_paths[i]);
        }
        Str err;
        if (!bof3::assets::import::engine_cook_pack(source_path, mods, output_zip_path, &err)) {
            WriteError(error_buf, error_capacity, err.empty() ? StrView{"pack cooking failed"} : StrView{err});
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error cooking zip");
        return false;
    }
}

bool bof3_importer_verify_zip(const char* zip_path, char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (!zip_path || !*zip_path) {
        WriteError(error_buf, error_capacity, "missing zip path");
        return false;
    }
    try {
        auto mount = platform::MakeZipMount(core::PathFromUtf8(zip_path), platform::ZipLimits::MovieCapable());
        if (!mount) {
            WriteError(error_buf, error_capacity, "cannot open zip archive");
            return false;
        }
        io::Vfs vfs;
        vfs.Add(std::move(*mount));
        const auto read_entry = [&](StrView rel_path) -> Opt<std::vector<byte>> {
            const auto st = vfs.Stat(rel_path);
            if (!st || st->directory) return std::nullopt;
            std::vector<byte> data(static_cast<usize>(st->size));
            if (st->size > 0u) {
                const auto got = vfs.ReadRange(rel_path, 0u, std::span<byte>{data});
                if (!got || *got != data.size()) return std::nullopt;
            }
            return data;
        };
        if (!read_entry("pack.toml")) {
            WriteError(error_buf, error_capacity, "zip missing pack.toml");
            return false;
        }
        const auto hdr_bytes = read_entry(bof3::kCookedHeaderPath);
        if (!hdr_bytes) {
            WriteError(error_buf, error_capacity, "zip missing cooked header");
            return false;
        }
        const auto hdr = bof3::DecodeCookedHeader(*hdr_bytes);
        if (!hdr) {
            WriteError(error_buf, error_capacity, hdr.error());
            return false;
        }
        if (hdr->schema != bof3::GameContent::kSchema) {
            WriteError(error_buf, error_capacity, "zip cooked header schema mismatch");
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error verifying zip");
        return false;
    }
}

void bof3_importer_close(Bof3ImporterHandle* handle) {
    std::unique_ptr<Bof3ImporterHandle> owned{handle};
    owned.reset();
}

/* Game-agnostic pure C11 adapter entry points consumed by engine/hosts/client via dlsym. */
// NOLINTBEGIN(readability-identifier-naming)
bool engine_adapter_cook_zip(const char* source_path, const char* const* mod_paths, usize mod_count,
                             const char* output_zip_path, char* error_buf, usize error_capacity) {
    return bof3_importer_cook_zip(source_path, mod_paths, mod_count, output_zip_path, error_buf, error_capacity);
}

bool engine_adapter_load_content(const char* source_path, const char* const* mod_paths, usize mod_count,
                                 u64* out_schema, const void** out_data, void** out_handle, void (**out_release)(void*),
                                 char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (!source_path || !*source_path || !out_schema || !out_data || !out_handle || !out_release) {
        WriteError(error_buf, error_capacity, "invalid arguments to engine_adapter_load_content");
        return false;
    }
    *out_schema = 0u;
    *out_data = nullptr;
    *out_handle = nullptr;
    *out_release = nullptr;
    try {
        auto holder = std::make_unique<ContentHolder>();
        Str err;
        const auto mods = CollectModPaths(mod_paths, mod_count);
        const bool ok = mods.empty() ? engine_load_content(source_path, &holder->package, &err)
                                     : engine_load_content_with_mods(source_path, mods, &holder->package, &err);
        if (!ok || !holder->package.data) {
            WriteError(error_buf, error_capacity, err.empty() ? StrView{"content load failed"} : StrView{err});
            return false;
        }
        *out_schema = holder->package.schema;
        *out_data = holder->package.data.get();
        *out_handle = holder.release();
        *out_release = &ReleaseContentHolder;
        return true;
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error loading content");
        return false;
    }
}

void* engine_adapter_open_audio(const char* source_path, usize* out_clip_count, char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (out_clip_count) *out_clip_count = 0u;
    if (!source_path || !*source_path || !out_clip_count) {
        WriteError(error_buf, error_capacity, "invalid arguments to engine_adapter_open_audio");
        return nullptr;
    }
    try {
        auto handle = std::make_unique<AudioCatalogHandle>();
        Str err;
        if (!bof3::assets::import::engine_load_audio(source_path, &handle->clips, &err)) {
            WriteError(error_buf, error_capacity, err.empty() ? StrView{"audio decode failed"} : StrView{err});
            return nullptr;
        }
        *out_clip_count = handle->clips.size();
        return handle.release();
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error loading audio");
        return nullptr;
    }
}

bool engine_adapter_get_audio_clip(void* audio_handle, usize index, u32* out_sample_rate, u32* out_channels,
                                   const float** out_samples, usize* out_sample_count) {
    if (!audio_handle || !out_sample_rate || !out_channels || !out_samples || !out_sample_count) return false;
    const auto& handle = *static_cast<const AudioCatalogHandle*>(audio_handle);
    if (index >= handle.clips.size()) return false;
    const auto& clip = handle.clips[index];
    *out_sample_rate = clip.sample_rate;
    *out_channels = clip.channels;
    *out_samples = clip.pcm_interleaved.empty() ? nullptr : clip.pcm_interleaved.data();
    *out_sample_count = clip.pcm_interleaved.size();
    return true;
}

void engine_adapter_close_audio(void* audio_handle) {
    std::unique_ptr<AudioCatalogHandle> owned{static_cast<AudioCatalogHandle*>(audio_handle)};
    owned.reset();
}

void* engine_adapter_open_media(const char* source_path, usize* out_name_count, u32* out_movie_id, char* error_buf,
                                usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (out_name_count) *out_name_count = 0u;
    if (out_movie_id) *out_movie_id = 0u;
    if (!source_path || !*source_path) {
        WriteError(error_buf, error_capacity, "missing media source path");
        return nullptr;
    }
    try {
        auto wrapper = std::make_unique<MediaCatalogWrapper>();
        Str err;
        u32 movie_id = 0u;
        wrapper->raw_catalog = engine_open_media(source_path, &wrapper->names, &err, &movie_id);
        if (!wrapper->raw_catalog) {
            WriteError(error_buf, error_capacity, err.empty() ? StrView{"media catalog failed"} : StrView{err});
            return nullptr;
        }
        if (out_name_count) *out_name_count = wrapper->names.size();
        if (out_movie_id) *out_movie_id = movie_id;
        return wrapper.release();
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error opening media catalog");
        return nullptr;
    }
}

const char* engine_adapter_media_name(void* catalog, usize index) {
    if (!catalog) return nullptr;
    const auto& wrapper = *static_cast<const MediaCatalogWrapper*>(catalog);
    if (index >= wrapper.names.size()) return nullptr;
    return wrapper.names[index].c_str();
}

void* engine_adapter_select_media(void* catalog, u32 id, char* error_buf, usize error_capacity) {
    WriteError(error_buf, error_capacity, {});
    if (!catalog) {
        WriteError(error_buf, error_capacity, "null media catalog");
        return nullptr;
    }
    try {
        const auto& wrapper = *static_cast<const MediaCatalogWrapper*>(catalog);
        auto track = std::make_unique<MediaTrackHandle>();
        Str err;
        if (!engine_select_media(wrapper.raw_catalog, id, &track->clip, &track->frames, &track->fps, &track->loop,
                                 &err)) {
            WriteError(error_buf, error_capacity, err.empty() ? StrView{"media selection failed"} : StrView{err});
            return nullptr;
        }
        return track.release();
    } catch (const std::exception& e) {
        WriteError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteError(error_buf, error_capacity, "unexpected error selecting media");
        return nullptr;
    }
}

bool engine_adapter_media_track_info(void* track_ptr, u32* out_sample_rate, u32* out_channels,
                                     const float** out_samples, usize* out_sample_count, usize* out_frame_count,
                                     float* out_fps, bool* out_loop) {
    if (!track_ptr || !out_sample_rate || !out_channels || !out_samples || !out_sample_count || !out_frame_count ||
        !out_fps || !out_loop) {
        return false;
    }
    const auto& track = *static_cast<const MediaTrackHandle*>(track_ptr);
    *out_sample_rate = track.clip.sample_rate;
    *out_channels = track.clip.channels;
    *out_samples = track.clip.pcm_interleaved.empty() ? nullptr : track.clip.pcm_interleaved.data();
    *out_sample_count = track.clip.pcm_interleaved.size();
    *out_frame_count = track.frames.size();
    *out_fps = track.fps;
    *out_loop = track.loop;
    return true;
}

bool engine_adapter_media_track_frame(void* track_ptr, usize frame_index, u32* out_width, u32* out_height,
                                      const u8** out_rgba, usize* out_rgba_size, u32* out_layer) {
    if (!track_ptr || !out_width || !out_height || !out_rgba || !out_rgba_size || !out_layer) return false;
    const auto& track = *static_cast<const MediaTrackHandle*>(track_ptr);
    if (frame_index >= track.frames.size()) return false;
    const auto& img = track.frames[frame_index];
    *out_width = img.width;
    *out_height = img.height;
    const auto span = img.view.empty() ? ByteSpan{img.rgba} : img.view;
    *out_rgba = span.empty() ? nullptr : reinterpret_cast<const u8*>(span.data());
    *out_rgba_size = span.size();
    *out_layer = img.layer;
    return true;
}

void engine_adapter_release_media_track(void* track_ptr) {
    std::unique_ptr<MediaTrackHandle> owned{static_cast<MediaTrackHandle*>(track_ptr)};
    owned.reset();
}

void engine_adapter_close_media(void* catalog) {
    std::unique_ptr<MediaCatalogWrapper> wrapper{static_cast<MediaCatalogWrapper*>(catalog)};
    if (!wrapper) return;
    if (wrapper->raw_catalog) engine_close_media(wrapper->raw_catalog);
}
// NOLINTEND(readability-identifier-naming)

} // extern "C"
