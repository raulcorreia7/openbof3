#pragma once
#include <bof3/content.hpp>

// Optional Breath of Fire III retail adapter plugin (game_legacy.{dll,so,dylib}).
// Strictly optional: games/bof3/ and games/sandbox/ link ZERO sdk_content_retail or game_legacy.{dll,so,dylib}.

#include <engine/core/asset_store.hpp>
#include <engine/core/audio_clip.hpp>
#include <engine/core/audio_synth.h>
#include <engine/core/jobs.hpp>
#include <engine/core/lru_cache.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace bof3::legacy {

using namespace engine::types;
using namespace engine::core::literals;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

inline constexpr StrId kFormatBof3Emi = "bof3.emi"_id;
inline constexpr StrId kFormatBof3AreaMap = "bof3.area_map"_id;
inline constexpr StrId kFormatBof3Cells = "bof3.cells"_id;
inline constexpr StrId kFormatBof3Texture = "bof3.texture"_id;
inline constexpr StrId kFormatBof3Sprite = "bof3.sprite"_id;
inline constexpr StrId kFormatBof3Table = "bof3.table"_id;
inline constexpr StrId kFormatBof3Text = "bof3.text"_id;
inline constexpr StrId kFormatBof3Script = "bof3.script"_id;
inline constexpr StrId kFormatBof3Vab = "bof3.vab"_id;
inline constexpr StrId kFormatBof3Sep = "bof3.sep"_id;
inline constexpr StrId kFormatBof3Xa = "bof3.xa"_id;

struct DiscFileEntry {
    Str path;     // normalized lowercase path, e.g. "bin/area001.emi"
    u32 lba = 0;  // ISO-9660 starting sector
    u32 size = 0; // byte size
};

// Read-only retail disc source supporting .cue/.bin/.iso/.img images, image folders,
// extracted PS1 disc trees, and mixed overlay folders with a bounded O(1) LRU cache.
class DiscCueReader {
public:
    DiscCueReader();
    ~DiscCueReader();

    DiscCueReader(const DiscCueReader&) = delete;
    DiscCueReader& operator=(const DiscCueReader&) = delete;
    DiscCueReader(DiscCueReader&&) noexcept;
    DiscCueReader& operator=(DiscCueReader&&) noexcept;

    [[nodiscard]] Expected<void, Str> open(StrView source_path);
    [[nodiscard]] const std::filesystem::path& bin_path() const noexcept { return bin_path_; }
    [[nodiscard]] bool is_open() const noexcept { return !bin_path_.empty(); }
    [[nodiscard]] bool is_directory() const noexcept { return is_directory_; }
    [[nodiscard]] bool has_image() const noexcept { return sector_size_ != 0u; }
    [[nodiscard]] bool has_host_files() const noexcept { return has_host_files_; }
    [[nodiscard]] u32 sector_size() const noexcept { return static_cast<u32>(sector_size_); }
    [[nodiscard]] u32 sector_data_offset() const noexcept { return static_cast<u32>(sector_data_offset_); }
    [[nodiscard]] bool has_raw_xa_sectors() const noexcept {
        return (sector_size_ == 2352u && sector_data_offset_ == 24u) ||
               (sector_size_ == 2336u && sector_data_offset_ == 8u);
    }

    [[nodiscard]] std::vector<DiscFileEntry> list_files(StrView suffix_filter = {}) const;
    [[nodiscard]] Opt<DiscFileEntry> find_file(StrView normalized_path) const;
    [[nodiscard]] Expected<std::vector<byte>, Str> read_file(StrView normalized_path) const;
    [[nodiscard]] Expected<std::vector<byte>, Str> read_file_prefix(StrView normalized_path, usize max_bytes) const;
    [[nodiscard]] Opt<std::filesystem::path> host_path(StrView normalized_path) const;

    void read_file_async(StrView normalized_path, engine::core::JobSystem& jobs,
                         std::function<void(Expected<std::vector<byte>, Str>)> on_done) const;

    // Predictive background doorway/area prefetch into the bounded O(1) LRU cache.
    // Forced no-op when `enabled` is false (deterministic/vanilla modes).
    void prefetch_files(Span<const StrView> normalized_paths, engine::core::JobSystem& jobs, bool enabled) const;

    void set_cache_budget(usize max_entries, usize max_bytes) const;
    [[nodiscard]] engine::core::LruCacheStats cache_stats() const;
    void clear_cache() const;

private:
    struct CacheImpl;
    std::filesystem::path bin_path_;
    std::vector<DiscFileEntry> entries_;
    u64 sector_size_ = 0u;
    u64 sector_data_offset_ = 0u;
    bool is_directory_ = false;
    bool has_host_files_ = false;
    std::unique_ptr<CacheImpl> cache_;
};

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
    const engine::audio::AudioClip* clip = nullptr;
    f32 gain = 1.0f;
    u64 rendered_frames = 0;
};

// Registers all 11 optional retail FormatAdapters into engine::core::FormatAdapterRegistry.
void register_retail_format_adapters(engine::core::FormatAdapterRegistry& registry);

// Streams a retail area .EMI asynchronously from a read-only DiscCueReader on JobSystem worker threads,
// decodes its EMI entries + AreaMap, and caches neutral metadata to `cache_dir` when non-empty.
[[nodiscard]] Expected<CookedAreaSummary, Str> stream_and_cook_area_async(const DiscCueReader& disc, StrView emi_path,
                                                                          engine::core::JobSystem& jobs,
                                                                          StrView cache_dir = {});

// Builds an AudioSynthNode C-ABI custom synth hook for SPU ADPCM/voice playback.
[[nodiscard]] AudioSynthNode make_spu_synth_node(SpuSynthState* state) noexcept;

// Decode the score and effect bank to immutable 48 kHz stereo clips. Slot zero is the looping score.
extern "C" bool engine_load_audio(const char* source, std::vector<engine::audio::AudioClip>* clips, Str* error);

} // namespace bof3::legacy

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package, engine::core::Str* error);

// Load the entire catalog transactionally so failed reads leave the previous scene intact.
extern "C" bool engine_load_areas(const char* source, std::vector<bof3::FieldMap>* areas, engine::core::Str* error);
extern "C" bool engine_load_sprites(const char* source, std::vector<engine::sim::RenderImage>* sprites,
                                    engine::core::Str* error);
extern "C" bool engine_load_items(const char* source, std::vector<bof3::Item>* items, engine::core::Str* error);

// The caller owns the catalog and must close it before unloading the adapter.
extern "C" void* engine_open_media(const char* source, std::vector<engine::core::Str>* names, engine::core::Str* error,
                                   engine::u32* movie_id = nullptr);
extern "C" void engine_opening_policy(engine::u32* frame_limit, engine::u32* skip_mask);
extern "C" void engine_close_media(void* catalog);
extern "C" bool engine_select_media(void* catalog, engine::u32 id, engine::audio::AudioClip* clip,
                                    std::vector<engine::sim::RenderImage>* frames, engine::f32* fps, bool* loop,
                                    engine::core::Str* error);
extern "C" bool engine_load_art(const char* source, std::vector<engine::sim::RenderImage>* out,
                                engine::core::Str* error);
extern "C" bool engine_load_enemies(const char* source, std::vector<engine::sim::RenderImage>* out,
                                    engine::core::Str* error);
extern "C" bool engine_load_abilities(const char* source, std::vector<bof3::Ability>* out, engine::core::Str* error);
extern "C" bool engine_load_stores(const char* source, std::vector<bof3::Shop>* out, engine::core::Str* error);
extern "C" bool engine_load_party(const char* source, engine::sim::PrototypeDb* out, engine::core::Str* error);
