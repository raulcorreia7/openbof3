#include <bof3/assets/import/bof3_asset_extractor.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <engine/platform/fs/source_mount.hpp>

#include "importer_abi_internal.hpp"

#include <exception>
#include <memory>
#include <vector>

namespace {

using namespace core;
using bof3::assets::import::CollectAbiModPaths;
using bof3::assets::import::WriteAbiError;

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

} // namespace

extern "C" {

/* Game-agnostic pure C11 adapter entry points consumed by engine/hosts/client via dlsym. */
// NOLINTBEGIN(readability-identifier-naming)
bool engine_adapter_cook_zip(const char* source_path, const char* const* mod_paths, usize mod_count,
                             const char* output_zip_path, char* error_buf, usize error_capacity) {
    return bof3_importer_cook_zip(source_path, mod_paths, mod_count, output_zip_path, error_buf, error_capacity);
}

bool engine_adapter_extract_ui_assets(const char* source_path, const char* const* mod_paths, usize mod_count,
                                      bool (*on_asset)(void* ctx, const char* virtual_path, u32 width, u32 height,
                                                       const u8* rgba, usize rgba_bytes),
                                      void* ctx, char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (!source_path || !*source_path || !on_asset) {
        WriteAbiError(error_buf, error_capacity, "invalid arguments to engine_adapter_extract_ui_assets");
        return false;
    }
    try {
        auto reader = std::make_shared<bof3::assets::import::DiscSource>();
        if (const auto ok = reader->Open(source_path); !ok) {
            WriteAbiError(error_buf, error_capacity, ok.error());
            return false;
        }
        const auto index = reader->ListFiles();
        auto mounted = bof3::assets::import::MakeDiscMount(reader);
        if (!mounted) {
            WriteAbiError(error_buf, error_capacity, "cannot index disc source for UI assets");
            return false;
        }
        io::Vfs files;
        files.Add(std::move(*mounted));
        io::Vfs overlays;
        bool has_overlays = false;
        for (const Str& path : CollectAbiModPaths(mod_paths, mod_count)) {
            if (auto layer = platform::MakeSourceMount(path); layer) {
                if (const auto root = (*layer)->Stat("emi"); root && root->directory) {
                    overlays.Add(std::move(*layer));
                    has_overlays = true;
                }
            }
        }
        const bof3::assets::import::CatalogSource disc(files, index, has_overlays ? &overlays : nullptr);
        auto assets = bof3::assets::import::DecodeUiChromeAssets(disc);
        if (!assets) {
            WriteAbiError(error_buf, error_capacity, assets.error());
            return false;
        }
        for (const auto& item : *assets) {
            if (!on_asset(ctx, item.virtual_path.c_str(), item.width, item.height,
                          reinterpret_cast<const u8*>(item.rgba.data()), item.rgba.size())) {
                WriteAbiError(error_buf, error_capacity, "UI asset callback rejected asset");
                return false;
            }
        }
        return true;
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error extracting UI assets");
        return false;
    }
}

bool engine_adapter_load_content(const char* source_path, const char* const* mod_paths, usize mod_count,
                                 u64* out_schema, const void** out_data, void** out_handle, void (**out_release)(void*),
                                 char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (!source_path || !*source_path || !out_schema || !out_data || !out_handle || !out_release) {
        WriteAbiError(error_buf, error_capacity, "invalid arguments to engine_adapter_load_content");
        return false;
    }
    *out_schema = 0u;
    *out_data = nullptr;
    *out_handle = nullptr;
    *out_release = nullptr;
    try {
        auto holder = std::make_unique<ContentHolder>();
        Str err;
        const auto mods = CollectAbiModPaths(mod_paths, mod_count);
        const bool ok = mods.empty() ? engine_load_content(source_path, &holder->package, &err)
                                     : engine_load_content_with_mods(source_path, mods, &holder->package, &err);
        if (!ok || !holder->package.data) {
            WriteAbiError(error_buf, error_capacity, err.empty() ? StrView{"content load failed"} : StrView{err});
            return false;
        }
        *out_schema = holder->package.schema;
        *out_data = holder->package.data.get();
        *out_handle = holder.release();
        *out_release = &ReleaseContentHolder;
        return true;
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error loading content");
        return false;
    }
}

void* engine_adapter_open_audio(const char* source_path, usize* out_clip_count, char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (out_clip_count) *out_clip_count = 0u;
    if (!source_path || !*source_path || !out_clip_count) {
        WriteAbiError(error_buf, error_capacity, "invalid arguments to engine_adapter_open_audio");
        return nullptr;
    }
    try {
        auto handle = std::make_unique<AudioCatalogHandle>();
        Str err;
        if (!bof3::assets::import::engine_load_audio(source_path, &handle->clips, &err)) {
            WriteAbiError(error_buf, error_capacity, err.empty() ? StrView{"audio decode failed"} : StrView{err});
            return nullptr;
        }
        *out_clip_count = handle->clips.size();
        return handle.release();
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error loading audio");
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
    WriteAbiError(error_buf, error_capacity, {});
    if (out_name_count) *out_name_count = 0u;
    if (out_movie_id) *out_movie_id = 0u;
    if (!source_path || !*source_path) {
        WriteAbiError(error_buf, error_capacity, "missing media source path");
        return nullptr;
    }
    try {
        auto wrapper = std::make_unique<MediaCatalogWrapper>();
        Str err;
        u32 movie_id = 0u;
        wrapper->raw_catalog = engine_open_media(source_path, &wrapper->names, &err, &movie_id);
        if (!wrapper->raw_catalog) {
            WriteAbiError(error_buf, error_capacity, err.empty() ? StrView{"media catalog failed"} : StrView{err});
            return nullptr;
        }
        if (out_name_count) *out_name_count = wrapper->names.size();
        if (out_movie_id) *out_movie_id = movie_id;
        return wrapper.release();
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error opening media catalog");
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
    WriteAbiError(error_buf, error_capacity, {});
    if (!catalog) {
        WriteAbiError(error_buf, error_capacity, "null media catalog");
        return nullptr;
    }
    try {
        const auto& wrapper = *static_cast<const MediaCatalogWrapper*>(catalog);
        auto track = std::make_unique<MediaTrackHandle>();
        Str err;
        if (!engine_select_media(wrapper.raw_catalog, id, &track->clip, &track->frames, &track->fps, &track->loop,
                                 &err)) {
            WriteAbiError(error_buf, error_capacity, err.empty() ? StrView{"media selection failed"} : StrView{err});
            return nullptr;
        }
        return track.release();
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error selecting media");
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
