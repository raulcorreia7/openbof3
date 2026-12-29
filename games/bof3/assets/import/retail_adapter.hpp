#pragma once
#include <bof3/assets/schema/content.hpp>

// Optional Breath of Fire III retail importer plugin (bof3_importer.{dll,so,dylib}).
// Strictly optional: games/bof3/ native game links ZERO bof3_retail or bof3_importer.{dll,so,dylib}.

#include <bof3/assets/import/disc_source.hpp>
#include <engine/core/audio_clip.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace bof3::assets::import {

using ::core::Expected;
using ::core::f32;
using ::core::Str;
using ::core::StrID;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::usize;

// Decode the score and effect bank to immutable 48 kHz stereo clips. Slot zero is the looping score.
extern "C" bool engine_load_audio(const char* source, std::vector<core::AudioClip>* clips, Str* error);

} // namespace bof3::assets::import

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
