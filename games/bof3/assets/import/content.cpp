#include <bof3/assets/import/disc_mount.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"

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
        auto layer = std::filesystem::is_directory(path)
                         ? platform::MakeDirectoryMount(path)
                         : platform::MakeZipMount(path, platform::ZipLimits::MovieCapable());
        if (!layer) throw std::runtime_error("cannot mount " + path);
        const auto root = (*layer)->Stat("emi");
        if (!root || !root->directory) throw std::runtime_error("expected emi/ in " + path);
        files.Add(std::move(*layer));
    }
    return files;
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
            auto media = ResolveMediaCatalogIds(raw_disc, data->scores, data->battle_packages);
            data->score_media_ids = std::move(media.score_media_ids);
            data->battle_media_ids = std::move(media.battle_media_ids);
            data->xa_media_ids = std::move(media.xa_media_ids);
        }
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
