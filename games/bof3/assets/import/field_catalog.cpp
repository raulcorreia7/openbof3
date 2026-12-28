#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/map_geometry.hpp>
#include <engine/core/raii/scope_exit.hpp>

#include "catalog.hpp"
#include "field_tile_bake.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace bof3::assets::import {
std::vector<MapQuad> DecodeMapGeometry(const bof3::assets::formats::MapLayout& map, ByteSpan executable,
                                       std::vector<u32>& descriptors);
} // namespace bof3::assets::import

namespace {

using namespace bof3::assets::import;
using namespace bof3::assets::import::field_bake;
using namespace bof3::assets::formats;
using bof3::FieldMap;

constexpr u32 kFieldTextureType = 3u;
constexpr usize kRgbaChannels = 4u;
constexpr f32 kCornerHeightScale = 16.0f;
constexpr usize kCornerBackRight = 3u;
constexpr u8 kEmptyEncounterSlot = 255u;
constexpr u32 kFieldLoadWorkerThreads = 0u;
constexpr usize kLazyAreaCacheEntries = 16u;
constexpr usize kLazyAreaCacheBytes = usize{32} * 1024u * 1024u;

FieldTexture DecodeTerrain(const EmiArchive& archive, ByteSpan executable, FieldMap& area) {
    const auto map = ParseArea(Entry(archive, kUsaAddresses.map));
    const auto& layout = map.Layout();
    FieldTexture texture{ParseTexture(kFieldUpload, Entry(archive, kFieldUpload, kFieldTextureType)).image,
                         ParsePalette(kFieldPalette, Entry(archive, kFieldPalette)).colors};
    area.width = layout.width;
    area.height = layout.height;
    area.decoded_cell_count = static_cast<u32>(layout.cells.size());
    const u16 bg = layout.colors[0];
    const f32 bg_r = static_cast<f32>(bg & 31u) / 31.0f;
    const f32 bg_g = static_cast<f32>((bg >> 5u) & 31u) / 31.0f;
    const f32 bg_b = static_cast<f32>((bg >> 10u) & 31u) / 31.0f;
    area.clear_color = Vec4{bg_r, bg_g, bg_b, 1.0f};
    auto descriptors = layout.descriptors;
    area.geometry = DecodeMapGeometry(layout, executable, descriptors);
    DecodeCellPatches(layout, descriptors, area);
    const auto slots = BuildAnimatedSlots(layout, texture, descriptors, area);
    area.atlas_width = kAtlasColumns * kTileSize;
    area.atlas_height = static_cast<u32>((slots.size() + kAtlasColumns - 1u) / kAtlasColumns) * kTileSize;
    area.atlas.resize(usize{area.atlas_width} * area.atlas_height * kRgbaChannels);
    area.tile_blend.resize(slots.size(), 0u);
    std::vector<u32> colors(slots.size());
    for (usize i = 0u; i < colors.size(); ++i) {
        const u32 desc = slots[i].descriptor;
        const u8 semi = static_cast<u8>((desc >> 15u) & 1u);
        const u8 abr = static_cast<u8>((desc >> 12u) & 3u);
        area.tile_blend[i] = static_cast<u8>(semi | (abr << 1u));
        colors[i] = BakeTile(layout, texture, area, i, slots[i]);
    }

    area.tiles.reserve(layout.tiles.size());
    area.cell_codes.reserve(layout.tiles.size());
    area.corner_heights.reserve(layout.tiles.size());
    area.cell_flags.reserve(layout.tiles.size());
    area.grid.reserve(layout.tiles.size());
    area.colors.reserve(layout.tiles.size());
    for (const auto& tile : layout.tiles) {
        const auto flags = bof3::DecodeCellCodeFlags(tile.code);
        area.tiles.push_back(bof3::HasFlag(flags, bof3::CellFlags::Blocked) ? 1u : 0u);
        area.cell_codes.push_back(tile.code);
        area.cell_flags.push_back(flags);
        area.grid.push_back(tile.grid);
        area.corner_heights.push_back({static_cast<f32>(tile.corners[0]) / kCornerHeightScale,
                                       static_cast<f32>(tile.corners[1]) / kCornerHeightScale,
                                       static_cast<f32>(tile.corners[2]) / kCornerHeightScale,
                                       static_cast<f32>(tile.corners[kCornerBackRight]) / kCornerHeightScale});
        area.colors.push_back(colors.at(tile.grid));
    }
    if (!layout.heights.empty()) {
        area.lifted_corner_heights.reserve(layout.tiles.size());
        for (usize i = 0u; i < layout.tiles.size(); ++i) {
            const i32 lift = i < layout.heights.size() ? static_cast<i8>(std::to_integer<u8>(layout.heights[i])) : 0;
            const auto& tc = layout.tiles[i].corners;
            area.lifted_corner_heights.push_back(
                {static_cast<f32>(static_cast<i8>(tc[0] + lift)) / kCornerHeightScale,
                 static_cast<f32>(static_cast<i8>(tc[1] + lift)) / kCornerHeightScale,
                 static_cast<f32>(static_cast<i8>(tc[2] + lift)) / kCornerHeightScale,
                 static_cast<f32>(static_cast<i8>(tc[kCornerBackRight] + lift)) / kCornerHeightScale});
        }
    }
    return texture;
}

void DecodeUnits(const EmiArchive& archive, ByteSpan battle, FieldMap& area) {
    const auto block = ParseEncounters(Entry(archive, kUsaAddresses.encounters));
    std::array<Opt<u32>, std::tuple_size_v<decltype(block.enemies)>> indices{};
    for (usize i = 0u; i < block.enemies.size(); ++i) {
        const auto& enemy = block.enemies[i];
        if (enemy.hp == 0) continue;
        indices[i] = static_cast<u32>(area.units.size());
        area.units.push_back(DecodeEnemy(enemy, battle));
    }
    for (usize slot = 0u; slot < block.encounters.size(); ++slot) {
        const auto& encounter = block.encounters[slot];
        std::vector<u32> formation;
        for (u8 index : encounter.enemies) {
            if (index != kEmptyEncounterSlot && indices.at(index)) formation.push_back(*indices[index]);
        }
        // A populated zero-rate group is selected by a script, including repeated enemy slots.
        if (formation.empty()) continue;
        if (encounter.rate == 0) {
            area.scripted_slots.push_back(static_cast<u32>(slot));
            area.scripted_formations.push_back(std::move(formation));
        } else {
            area.formations.push_back(std::move(formation));
            area.formation_weights.push_back(encounter.rate);
        }
    }
}

FieldMap DecodeArea(const CatalogSource& disc, const DiscFileEntry& file, ByteSpan executable, ByteSpan battle,
                    usize index) {
    const auto archive = ReadArchive(disc, file.path);
    FieldMap area;
    area.area_id = std::filesystem::path(file.path).stem().string();
    const auto texture = DecodeTerrain(archive, executable, area);
    DecodeUnits(archive, battle, area);
    area.messages = DecodeFieldMessages(archive, &area.message_choices);
    DecodeMusicZones(executable, index, area);
    DecodeFieldActors(archive, executable, index, texture.image, texture.palette, area);
    return area;
}

std::vector<FieldMap> FieldCatalog(const CatalogSource& disc) {
    auto files = disc.ListFiles(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    if (files.empty()) throw std::runtime_error("no field archives found");
    std::ranges::sort(files, {}, &DiscFileEntry::path);

    const auto battle_archive = ReadArchive(disc, "bin/battle/battle.emi");
    const auto battle = Entry(battle_archive, kUsaAddresses.modules[0]);
    const auto executable = disc.ReadFile("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    std::vector<FieldMap> areas(files.size());
    std::vector<std::exception_ptr> errors(files.size());
    core::JobSystem jobs(kFieldLoadWorkerThreads);
    jobs.ParallelFor(static_cast<u32>(files.size()), 2u, [&](u32 begin, u32 end, u32) {
        for (u32 i = begin; i < end; ++i) {
            try {
                areas[i] = DecodeArea(disc, files[i], *executable, battle, i);
            } catch (...) {
                errors[i] = std::current_exception();
            }
        }
    });
    for (usize i = 0u; i < files.size(); ++i) {
        if (!errors[i]) continue;
        try {
            std::rethrow_exception(errors[i]);
        } catch (const std::exception& e) {
            throw std::runtime_error(files[i].path + ": " + e.what());
        }
    }
    ConnectFieldEntrances(areas);
    return areas;
}

[[nodiscard]] usize EstimateFieldMapBytes(const FieldMap& area) noexcept {
    usize total = sizeof(FieldMap) + area.atlas.size() + area.geometry.size() * sizeof(bof3::MapQuad) +
                  area.corner_heights.size() * sizeof(std::array<f32, bof3::kQuadCornerCount>) +
                  area.grid.size() * sizeof(u16) + area.cell_flags.size() * sizeof(bof3::CellFlags);
    for (const auto& tex : area.model_textures) total += tex.rgba.size();
    for (const auto& p : area.placements) total += p.image.rgba.size() + p.opened.rgba.size();
    return std::max<usize>(1u, total);
}

struct LazyAreaSource {
    struct InFlightDecode {
        std::shared_ptr<const FieldMap> result;
        Str error;
        bool done = false;
    };

    std::shared_ptr<const DiscSource> reader;
    io::Vfs files;
    std::vector<DiscFileEntry> index;
    io::Vfs overlays;
    bool has_overlays = false;
    std::vector<DiscFileEntry> area_files;
    std::vector<byte> executable;
    std::vector<byte> battle_module;
    mutable std::mutex mutex;
    mutable std::condition_variable cv;
    mutable core::BoundedLRUCache<u32, std::shared_ptr<const FieldMap>> decoded_cache{kLazyAreaCacheEntries,
                                                                                      kLazyAreaCacheBytes};
    mutable core::BoundedLRUCache<u32, std::shared_ptr<const std::vector<byte>>> encoded_cache{kLazyAreaCacheEntries,
                                                                                               kLazyAreaCacheBytes};
    mutable ankerl::unordered_dense::map<u32, std::shared_ptr<InFlightDecode>> in_flight;

    [[nodiscard]] FieldMap DecodeUncached(u32 area_index) const {
        const io::Vfs* overlay_ptr = has_overlays ? &overlays : nullptr;
        const CatalogSource disc =
            reader ? CatalogSource(*reader, overlay_ptr) : CatalogSource(files, index, overlay_ptr);
        FieldMap decoded = DecodeArea(disc, area_files[area_index], executable, battle_module, area_index);
        std::erase_if(decoded.placements, [&](const bof3::Placement& p) {
            return p.kind == bof3::PlacementKind::Warp && !p.return_to_previous && p.value >= area_files.size();
        });
        return decoded;
    }

    bool LoadDecoded(u32 area_index, std::shared_ptr<const FieldMap>& out_map, Str* error) const noexcept {
        if (area_index >= area_files.size()) {
            if (error != nullptr) *error = "area index out of range";
            return false;
        }
        try {
            std::shared_ptr<InFlightDecode> flight;
            std::shared_ptr<const std::vector<byte>> cached_encoded;
            {
                std::unique_lock lock(mutex);
                if (auto* hit = decoded_cache.find(area_index); hit != nullptr && *hit != nullptr) {
                    out_map = *hit;
                    return true;
                }
                if (const auto it = in_flight.find(area_index); it != in_flight.end()) {
                    auto pending = it->second;
                    cv.wait(lock, [&] { return pending->done; });
                    if (pending->result != nullptr) {
                        out_map = pending->result;
                        return true;
                    }
                    if (error != nullptr) *error = pending->error;
                    return false;
                }
                if (auto* enc_hit = encoded_cache.find(area_index); enc_hit != nullptr && *enc_hit != nullptr) {
                    cached_encoded = *enc_hit;
                }
                flight = std::make_shared<InFlightDecode>();
                in_flight.emplace(area_index, flight);
            }

            std::shared_ptr<const FieldMap> shared_result;
            Str decode_error;
            auto finish_guard = core::raii::MakeScopeExit([&] {
                {
                    std::lock_guard lock(mutex);
                    if (shared_result != nullptr) {
                        const usize cost = EstimateFieldMapBytes(*shared_result);
                        if (cost <= kLazyAreaCacheBytes) (void)decoded_cache.Put(area_index, shared_result, cost);
                    }
                    flight->result = shared_result;
                    flight->error = decode_error;
                    flight->done = true;
                    in_flight.erase(area_index);
                }
                cv.notify_all();
            });

            try {
                if (cached_encoded != nullptr) {
                    if (auto decoded = bof3::DecodeFieldMap(*cached_encoded); decoded) {
                        shared_result = std::make_shared<const FieldMap>(std::move(*decoded));
                        out_map = shared_result;
                        return true;
                    }
                }
                shared_result = std::make_shared<const FieldMap>(DecodeUncached(area_index));
                out_map = shared_result;
                return true;
            } catch (const std::exception& e) {
                decode_error = e.what();
            } catch (...) {
                decode_error = "unknown error decoding area";
            }
            if (error != nullptr) *error = decode_error;
            return false;
        } catch (const std::exception& e) {
            if (error != nullptr) *error = e.what();
            return false;
        } catch (...) {
            if (error != nullptr) *error = "unknown error decoding area";
            return false;
        }
    }

    bool Decode(u32 area_index, FieldMap& out, Str* error) const noexcept {
        std::shared_ptr<const FieldMap> shared;
        if (!LoadDecoded(area_index, shared, error)) return false;
        out = *shared;
        return true;
    }

    bool LoadEncoded(u32 area_index, std::shared_ptr<const std::vector<byte>>& out_bytes, Str* error) const noexcept {
        if (area_index >= area_files.size()) {
            if (error != nullptr) *error = "area index out of range";
            return false;
        }
        {
            std::lock_guard lock(mutex);
            if (auto* hit = encoded_cache.find(area_index); hit != nullptr && *hit != nullptr) {
                out_bytes = *hit;
                return true;
            }
        }
        std::shared_ptr<const FieldMap> decoded;
        if (!LoadDecoded(area_index, decoded, error)) return false;
        try {
            auto encoded = bof3::EncodeFieldMap(*decoded);
            const usize cost = encoded.size();
            auto shared = std::make_shared<const std::vector<byte>>(std::move(encoded));
            if (cost <= kLazyAreaCacheBytes) {
                std::lock_guard lock(mutex);
                (void)encoded_cache.Put(area_index, shared, cost);
            }
            out_bytes = std::move(shared);
            return true;
        } catch (const std::exception& e) {
            if (error != nullptr) *error = e.what();
            return false;
        } catch (...) {
            if (error != nullptr) *error = "unknown error encoding area";
            return false;
        }
    }
};

bool DecodeLazyAreaThunk(void* ctx, u32 index, FieldMap* out, Str* error) {
    if (ctx == nullptr || out == nullptr) return false;
    return static_cast<const LazyAreaSource*>(ctx)->Decode(index, *out, error);
}

} // namespace

namespace bof3::assets::import {
std::vector<bof3::FieldMap> LoadAreas(const CatalogSource& disc) {
    return FieldCatalog(disc);
}

void BindLazyAreaLoader(const io::Vfs& files, Span<const DiscFileEntry> index, const io::Vfs& overlays,
                        bool has_overlays, bof3::GameContent& content, std::shared_ptr<const DiscSource> reader) {
    auto state = std::make_shared<LazyAreaSource>();
    state->reader = std::move(reader);
    state->files = files;
    state->index.assign(index.begin(), index.end());
    state->overlays = overlays;
    state->has_overlays = has_overlays;
    const io::Vfs* overlay_ptr = state->has_overlays ? &state->overlays : nullptr;
    const CatalogSource disc = state->reader ? CatalogSource(*state->reader, overlay_ptr)
                                             : CatalogSource(state->files, state->index, overlay_ptr);
    auto area_files = disc.ListFiles(".emi");
    std::erase_if(area_files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    if (area_files.empty()) throw std::runtime_error("no field archives found");
    std::ranges::sort(area_files, {}, &DiscFileEntry::path);

    const auto battle_archive = ReadArchive(disc, "bin/battle/battle.emi");
    const auto battle = Entry(battle_archive, kUsaAddresses.modules[0]);
    state->battle_module.assign(battle.begin(), battle.end());
    const auto executable = disc.ReadFile("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    state->executable = *executable;

    content.area_manifest.clear();
    content.area_manifest.reserve(area_files.size());
    for (usize i = 0; i < area_files.size(); ++i) {
        content.area_manifest.push_back(
            {std::filesystem::path(area_files[i].path).stem().string(), area_files[i].path, static_cast<u32>(i)});
    }
    state->area_files = std::move(area_files);
    content.area_source_ctx = state.get();
    content.load_area_fn = &DecodeLazyAreaThunk;
    content.area_source = std::move(state);
}
bool LoadLazyAreaEncoded(const bof3::GameContent& content, u32 area_index,
                         std::shared_ptr<const std::vector<byte>>& out_bytes, Str* error) {
    if (content.area_source_ctx == nullptr || content.load_area_fn != &DecodeLazyAreaThunk) return false;
    return static_cast<const LazyAreaSource*>(content.area_source_ctx)->LoadEncoded(area_index, out_bytes, error);
}
} // namespace bof3::assets::import

extern "C" bool engine_load_areas(const char* source, std::vector<bof3::FieldMap>* areas, core::Str* error) {
    return bof3::assets::import::LoadCatalog(source, areas, error, FieldCatalog);
}

extern "C" bool engine_load_area(const char* source, core::u32 area_index, bof3::FieldMap* out, core::Str* error) {
    if (!source || !*source || !out) {
        if (error) *error = "missing area source or output";
        return false;
    }
    try {
        DiscSource disc;
        if (const auto opened = disc.Open(source); !opened) throw std::runtime_error(opened.error());
        const CatalogSource catalog(disc);
        auto files = catalog.ListFiles(".emi");
        std::erase_if(files, [](const DiscFileEntry& f) {
            return !std::filesystem::path(f.path).filename().string().starts_with("area");
        });
        std::ranges::sort(files, {}, &DiscFileEntry::path);
        if (area_index >= files.size()) throw std::runtime_error("area index out of range");
        const auto battle_archive = ReadArchive(catalog, "bin/battle/battle.emi");
        const auto battle = Entry(battle_archive, kUsaAddresses.modules[0]);
        const auto executable = catalog.ReadFile("slus_004.22");
        if (!executable) throw std::runtime_error(executable.error());
        *out = DecodeArea(catalog, files[area_index], *executable, battle, area_index);
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}
