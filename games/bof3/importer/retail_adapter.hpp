#pragma once
#include <bof3/schema/content.hpp>

// Optional Breath of Fire III retail importer plugin (bof3_importer.{dll,so,dylib}).
// Strictly optional: games/bof3/ native game links ZERO bof3_retail or bof3_importer.{dll,so,dylib}.

#include <bof3/importer/disc_source.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/audio_clip.hpp>
#include <engine/core/audio_synth.h>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace bof3::importer {

using namespace core;
using namespace core::literals;
using core::Str;
using core::StrID;
using core::StrView;

inline constexpr StrID kFormatBof3Emi = "bof3.emi"_id;
inline constexpr StrID kFormatBof3AreaMap = "bof3.area_map"_id;
inline constexpr StrID kFormatBof3Cells = "bof3.cells"_id;
inline constexpr StrID kFormatBof3Texture = "bof3.texture"_id;
inline constexpr StrID kFormatBof3Sprite = "bof3.sprite"_id;
inline constexpr StrID kFormatBof3Table = "bof3.table"_id;
inline constexpr StrID kFormatBof3Text = "bof3.text"_id;
inline constexpr StrID kFormatBof3Script = "bof3.script"_id;
inline constexpr StrID kFormatBof3Vab = "bof3.vab"_id;
inline constexpr StrID kFormatBof3Sep = "bof3.sep"_id;
inline constexpr StrID kFormatBof3Xa = "bof3.xa"_id;

struct CookedAreaSummary {
    Str emi_path;
    usize emi_entry_count = 0;
    u32 map_width = 0;
    u32 map_height = 0;
    usize tile_count = 0;
    usize cell_count = 0;
    bool has_area_map = false;
    bool from_disk_cache = false;
};

struct SpuSynthState {
    // The producer retains the decoded SPU clip until the callback has stopped.
    const core::AudioClip* clip = nullptr;
    f32 gain = 1.0f;
    u64 rendered_frames = 0;
};

// Registers all 11 optional retail FormatAdapters into core::FormatRegistry.
void RegisterRetailFormatAdapters(core::FormatRegistry& registry);

// Streams a retail area .EMI asynchronously from a read-only DiscSource on JobSystem worker threads,
// decodes its EMI entries + AreaMap, and caches neutral metadata to `cache_dir` when non-empty.
[[nodiscard]] Expected<CookedAreaSummary, Str> StreamAndCookAreaAsync(const DiscSource& disc, StrView emi_path,
                                                                      core::JobSystem& jobs, StrView cache_dir = {});

// Builds an AudioSynthNode C-ABI custom synth hook for SPU ADPCM/voice playback.
[[nodiscard]] AudioSynthNode MakeSpuSynthNode(SpuSynthState* state) noexcept;

// Decode the score and effect bank to immutable 48 kHz stereo clips. Slot zero is the looping score.
extern "C" bool engine_load_audio(const char* source, std::vector<core::AudioClip>* clips, Str* error);

} // namespace bof3::importer

extern "C" bool engine_load_content(const char* source, sim::ContentPackage* package, core::Str* error);

// Load the entire catalog transactionally so failed reads leave the previous scene intact.
extern "C" bool engine_load_areas(const char* source, std::vector<bof3::FieldMap>* areas, core::Str* error);
extern "C" bool engine_load_area(const char* source, core::u32 area_index, bof3::FieldMap* out, core::Str* error);
extern "C" bool engine_load_sprites(const char* source, std::vector<sim::RenderImage>* sprites, core::Str* error);
extern "C" bool engine_load_items(const char* source, std::vector<bof3::Item>* items, core::Str* error);

// The caller owns the catalog and must close it before unloading the adapter.
extern "C" void* engine_open_media(const char* source, std::vector<core::Str>* names, core::Str* error,
                                   core::u32* movie_id = nullptr);
extern "C" void engine_opening_policy(core::u32* frame_limit, core::u32* skip_mask);
extern "C" void engine_close_media(void* catalog);
extern "C" bool engine_select_media(void* catalog, core::u32 id, core::AudioClip* clip,
                                    std::vector<sim::RenderImage>* frames, core::f32* fps, bool* loop,
                                    core::Str* error);
extern "C" bool engine_load_art(const char* source, std::vector<sim::RenderImage>* out, core::Str* error);
extern "C" bool engine_load_enemies(const char* source, std::vector<sim::RenderImage>* out, core::Str* error);
extern "C" bool engine_load_abilities(const char* source, std::vector<bof3::Ability>* out, core::Str* error);
extern "C" bool engine_load_stores(const char* source, std::vector<bof3::Shop>* out, core::Str* error);
extern "C" bool engine_load_party(const char* source, sim::PrototypeDb* out, core::Str* error);
