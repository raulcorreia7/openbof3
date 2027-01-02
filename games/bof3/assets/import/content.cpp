#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <engine/core/bytes.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace bof3::assets::import {

struct ResolvedMediaIds {
    std::vector<u32> score_media_ids;
    std::vector<u32> battle_media_ids;
    std::vector<u32> xa_media_ids;
};

ResolvedMediaIds ResolveMediaCatalogIds(const DiscSource& disc, Span<const Str> scores,
                                        Span<const Str> battle_packages);

namespace {

constexpr usize kRemoteEnemyPreallocSlots = 1200u;
constexpr usize kRemoteEnemyCatalogReserve = 512u;
constexpr u16 kMyriaEnemyId = 181u;
io::Vfs OverlayFiles(Span<const Str> paths) {
    io::Vfs files;
    for (const auto& path : paths) {
        auto layer = std::filesystem::is_directory(path)
                         ? platform::MakeDirectoryMount(path)
                         : platform::MakeZipMount(path, platform::ZipLimits::Unlimited());
        if (!layer) throw std::runtime_error("cannot mount " + path);
        const auto root = (*layer)->Stat("emi");
        if (!root || !root->directory) throw std::runtime_error("expected emi/ in " + path);
        files.Add(std::move(*layer));
    }
    return files;
}

// Wraps the lazy area decoder in remote --disc-url mode so each visited area lazily hydrates
// enemy sprites, battle animations, and enemy_catalog entries from the already-fetched area EMI
// with zero full-CD startup scans.
struct RemoteLazyEnemyLoader {
    bof3::GameContent* owner = nullptr;
    bof3::AreaDecodeFn inner_fn = nullptr;
    void* inner_ctx = nullptr;
    std::shared_ptr<const void> inner_source{};
    std::shared_ptr<const DiscSource> reader{};
    io::Vfs overlays{};
    bool has_overlays = false;
    std::shared_ptr<const std::vector<byte>> executable{};

    mutable std::mutex mutex{};
    mutable ankerl::unordered_dense::set<u32> hydrated_areas{};
    mutable ankerl::unordered_dense::set<u32> catalog_enemy_ids{};
    mutable bool world_map_loaded = false;

    static constexpr bool IsWorldMapRegionArea(u32 area_index) noexcept {
        constexpr std::array<u32, 11u> kWorldMapAreas{16u, 33u, 45u, 65u, 87u, 88u, 104u, 115u, 121u, 151u, 152u};
        return std::ranges::contains(kWorldMapAreas, area_index);
    }

    void EnsureWorldMapLoaded() const {
        if (owner == nullptr || !reader) return;
        {
            std::scoped_lock lock{mutex};
            if (world_map_loaded) return;
        }
        try {
            const CatalogSource disc(*reader, has_overlays ? &overlays : nullptr);
            bof3::WorldMapContent loaded{};
            bof3::assets::import::LoadWorldMap(disc, loaded);
            std::scoped_lock lock{mutex};
            if (!world_map_loaded) {
                owner->world_map = std::move(loaded);
                world_map_loaded = true;
            }
        } catch (...) {
            return; // A transient region failure leaves the world map available for retry.
        }
    }

    void StoreEnemy(const CatalogSource& disc, const AreaSprites& sprites, const EnemySpriteBinding& binding) const {
        const usize slot = binding.enemy;
        BattleAnimation anim{};
        const auto layered_idle = [&]() -> BattleClip {
            try {
                return LoadMyriaIdle(disc, sprites);
            } catch (const std::exception&) {
                return {}; // Missing boss layers fall back to the same area pose as other enemies.
            }
        };
        if (slot == kMyriaEnemyId) anim.idle = layered_idle();
        auto img = anim.idle.frames.empty() ? sprites.Render(binding.actor, binding.ready) : anim.idle.frames.front();
        if (anim.idle.frames.empty()) anim.idle = sprites.Animation(binding.actor, binding.ready);
        if (binding.can_attack && sprites.Available(binding.actor, EnemySpriteBinding::kAttack))
            anim.attack = sprites.Animation(binding.actor, EnemySpriteBinding::kAttack);

        std::scoped_lock lock{mutex};
        if (slot >= owner->enemies.size()) owner->enemies.resize(slot + 1u);
        if (owner->enemies[slot].rgba.empty() && owner->enemies[slot].view.empty())
            owner->enemies[slot] = std::move(img);
        if (slot >= owner->enemy_animations.size()) owner->enemy_animations.resize(slot + 1u);
        if (owner->enemy_animations[slot].idle.frames.empty()) owner->enemy_animations[slot] = std::move(anim);
    }

    void HydrateAreaEnemies(u32 area_index, const bof3::FieldMap& area) const {
        if (owner == nullptr || !reader) return;
        {
            std::scoped_lock lock{mutex};
            if (!hydrated_areas.insert(area_index).second) return;
            for (const bof3::Enemy& unit : area.units) {
                if (catalog_enemy_ids.insert(unit.id).second) {
                    owner->enemy_catalog.push_back(unit);
                }
            }
        }

        if (area_index >= owner->area_manifest.size() || !executable) return;
        const Str& emi_path = owner->area_manifest[area_index].emi_path;
        if (emi_path.empty()) return;

        // Lazily decode enemy sprites/animations from this area's already-cached EMI archive.
        try {
            const CatalogSource disc(*reader, has_overlays ? &overlays : nullptr);
            const auto archive = ReadArchive(disc, emi_path);
            const auto enc_entry = FindEntry(archive, bof3::assets::formats::kUsaAddresses.encounters);
            if (enc_entry.empty()) return;
            const auto block = bof3::assets::formats::ParseEncounters(enc_entry);
            const auto bindings = ResolveEnemySprites(block, archive, *executable, area_index);
            Opt<AreaSprites> sprites{};

            for (const auto& binding : bindings) {
                if (!binding) continue;
                if (!sprites) sprites.emplace(archive);
                StoreEnemy(disc, *sprites, *binding);
            }
        } catch (...) {
            return; // Keep previously decoded sprites when this area lacks an optional actor.
        }
    }

    bool Decode(u32 index, bof3::FieldMap& out, Str* error) const {
        if (IsWorldMapRegionArea(index)) EnsureWorldMapLoaded();
        if (inner_fn == nullptr || !inner_fn(inner_ctx, index, &out, error)) return false;
        HydrateAreaEnemies(index, out);
        return true;
    }
};

bool DecodeRemoteAreaWithEnemiesThunk(void* ctx, u32 index, bof3::FieldMap* out, Str* error) {
    if (ctx == nullptr || out == nullptr) return false;
    return static_cast<const RemoteLazyEnemyLoader*>(ctx)->Decode(index, *out, error);
}

void BindRemoteLazyEnemyLoader(bof3::GameContent& content, std::shared_ptr<const DiscSource> reader, io::Vfs overlays,
                               bool has_overlays) {
    if (content.load_area_fn == nullptr || !reader) return;
    auto wrapper = std::make_shared<RemoteLazyEnemyLoader>();
    wrapper->owner = &content;
    wrapper->inner_fn = content.load_area_fn;
    wrapper->inner_ctx = content.area_source_ctx;
    wrapper->inner_source = content.area_source;
    wrapper->reader = std::move(reader);
    wrapper->overlays = std::move(overlays);
    wrapper->has_overlays = has_overlays;
    if (auto exe = wrapper->reader->ReadFileShared("slus_004.22"); exe.has_value()) {
        wrapper->executable = std::move(*exe);
    }

    content.enemies.resize(kRemoteEnemyPreallocSlots);
    content.enemy_animations.resize(kRemoteEnemyPreallocSlots);
    content.enemy_catalog.reserve(kRemoteEnemyCatalogReserve);

    content.area_source_ctx = wrapper.get();
    content.load_area_fn = &DecodeRemoteAreaWithEnemiesThunk;
    content.area_source = std::move(wrapper);

    // Eagerly hydrate just the opening area (1 small EMI) so enemy_catalog is non-empty immediately at startup.
    const u32 opening_area = content.FindAreaIndex("area024").value_or(0u);
    if (opening_area < content.AreaCount()) {
        bof3::FieldMap opening{};
        (void)content.LoadArea(opening_area, opening);
    }
}

} // namespace

extern "C" bool engine_load_content_with_mods(const char* source, Span<const Str> paths, sim::ContentPackage* package,
                                              core::Str* error) {
    if (!source || !package) return false;
    if (error) error->clear();
    try {
        auto reader = std::make_shared<DiscSource>();
        if (const auto ok = reader->Open(source); !ok) throw std::runtime_error(ok.error());
        const auto index = reader->ListFiles();
        const DiscSource& raw_disc = *reader;
        auto mounted = MakeDiscMount(reader);
        if (!mounted) throw std::runtime_error("cannot index the source");
        io::Vfs files;
        files.Add(std::move(*mounted));
        const auto overlays = OverlayFiles(paths);
        const CatalogSource disc(raw_disc, paths.empty() ? nullptr : &overlays);
        auto data = std::make_shared<bof3::GameContent>();
        bof3::assets::import::BindLazyAreaLoader(files, index, overlays, !paths.empty(), *data, reader);
        data->items = bof3::assets::import::LoadItems(disc);
        data->art = bof3::assets::import::LoadArtCatalog(disc);
        data->abilities = bof3::assets::import::LoadAbilities(disc);
        data->stores = bof3::assets::import::LoadStores(disc);
        bof3::assets::import::LowerPartyCatalog(disc, data->Catalog());
        bof3::assets::import::LoadBattleParty(disc, *data);
        bof3::assets::import::LoadScores(disc, *data);
        if (!raw_disc.IsRemote()) {
            bof3::assets::import::LoadEnemyArt(disc, *data, &data->enemy_catalog);
        } else {
            BindRemoteLazyEnemyLoader(*data, reader, overlays, !paths.empty());
        }
        auto media = ResolveMediaCatalogIds(raw_disc, data->scores, data->battle_packages);
        data->score_media_ids = std::move(media.score_media_ids);
        data->battle_media_ids = std::move(media.battle_media_ids);
        data->xa_media_ids = std::move(media.xa_media_ids);
        bof3::assets::import::LoadSystemMessages(disc, *data);
        if (!raw_disc.IsRemote()) {
            bof3::assets::import::LoadWorldMap(disc, data->world_map);
        }
        *package = {bof3::GameContent::kSchema, std::move(data)};
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

extern "C" bool engine_load_content(const char* source, sim::ContentPackage* package, Str* error) {
    return engine_load_content_with_mods(source, {}, package, error);
}
} // namespace bof3::assets::import
