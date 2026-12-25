#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <engine/core/platform/directory_mount.hpp>
#include <engine/core/platform/zip_mount.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace bof3::assets::import {

struct ResolvedMediaIds {
    std::vector<u32> score_media_ids;
    std::vector<u32> battle_media_ids;
    std::vector<u32> xa_media_ids;
};

ResolvedMediaIds ResolveMediaCatalogIds(const DiscSource& disc, Span<const Str> scores,
                                        Span<const Str> battle_packages);

namespace {

io::Vfs OverlayFiles(Span<const Str> paths) {
    io::Vfs files;
    for (const auto& path : paths) {
        auto layer =
            std::filesystem::is_directory(path) ? platform::MakeDirectoryMount(path) : platform::MakeZipMount(path);
        if (!layer) throw std::runtime_error("cannot mount " + path);
        const auto root = (*layer)->Stat("emi");
        if (!root || !root->directory) throw std::runtime_error("expected emi/ in " + path);
        files.Add(std::move(*layer));
    }
    return files;
}

std::vector<Enemy> LoadEnemyCatalog(const CatalogSource& disc) {
    auto files = disc.ListFiles(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    const auto battle_archive = ReadArchive(disc, "bin/battle/battle.emi");
    const auto battle = Entry(battle_archive, bof3::assets::formats::kUsaAddresses.modules[0]);
    ankerl::unordered_dense::set<u32> seen;
    std::vector<Enemy> catalog;
    for (const auto& file : files) {
        const auto archive = ReadArchive(disc, file.path);
        const auto block =
            bof3::assets::formats::ParseEncounters(Entry(archive, bof3::assets::formats::kUsaAddresses.encounters));
        for (const auto& enemy : block.enemies) {
            if (enemy.hp == 0) continue;
            if (seen.insert(enemy.id).second) catalog.push_back(DecodeEnemy(enemy, battle));
        }
    }
    std::ranges::sort(catalog, {}, &Enemy::id);
    return catalog;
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
        const CatalogSource disc(files, index, paths.empty() ? nullptr : &overlays);
        auto data = std::make_shared<bof3::GameContent>();
        bof3::assets::import::BindLazyAreaLoader(files, index, overlays, !paths.empty(), *data);
        data->items = bof3::assets::import::LoadItems(disc);
        data->art = bof3::assets::import::LoadArtCatalog(disc);
        data->abilities = bof3::assets::import::LoadAbilities(disc);
        data->stores = bof3::assets::import::LoadStores(disc);
        data->enemy_catalog = LoadEnemyCatalog(disc);
        bof3::assets::import::LowerPartyCatalog(disc, data->Catalog());
        bof3::assets::import::LoadBattleParty(disc, *data);
        bof3::assets::import::LoadEnemyArt(disc, *data);
        bof3::assets::import::LoadScores(disc, *data);
        auto media = ResolveMediaCatalogIds(raw_disc, data->scores, data->battle_packages);
        data->score_media_ids = std::move(media.score_media_ids);
        data->battle_media_ids = std::move(media.battle_media_ids);
        data->xa_media_ids = std::move(media.xa_media_ids);
        bof3::assets::import::LoadSystemMessages(disc, *data);
        bof3::assets::import::LoadWorldMap(disc, data->world_map);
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
