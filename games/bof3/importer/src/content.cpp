#include <bof3/importer/disc_mount.hpp>
#include <engine/base/platform/directory_mount.hpp>
#include <engine/base/platform/zip_mount.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"

#include <filesystem>
#include <memory>
#include <stdexcept>

namespace bof3::importer {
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

} // namespace

extern "C" bool engine_load_content_with_mods(const char* source, Span<const Str> paths, sim::ContentPackage* package,
                                              core::Str* error) {
    if (!source || !package) return false;
    if (error) error->clear();
    try {
        auto reader = std::make_shared<DiscSource>();
        if (const auto ok = reader->Open(source); !ok) throw std::runtime_error(ok.error());
        const auto index = reader->ListFiles();
        auto mounted = MakeDiscMount(std::move(reader));
        if (!mounted) throw std::runtime_error("cannot index the source");
        io::Vfs files;
        files.Add(std::move(*mounted));
        const auto overlays = OverlayFiles(paths);
        const CatalogSource disc(files, index, paths.empty() ? nullptr : &overlays);
        auto data = std::make_shared<bof3::GameContent>();
        bof3::importer::BindLazyAreaLoader(files, index, overlays, !paths.empty(), *data);
        data->items = bof3::importer::LoadItems(disc);
        data->art = bof3::importer::LoadArtCatalog(disc);
        data->abilities = bof3::importer::LoadAbilities(disc);
        data->stores = bof3::importer::LoadStores(disc);
        bof3::importer::LowerPartyCatalog(disc, data->catalog);
        bof3::importer::LoadBattleParty(disc, *data);
        bof3::importer::LoadEnemyArt(disc, *data);
        bof3::importer::LoadScores(disc, *data);
        bof3::importer::LoadSystemMessages(disc, *data);
        bof3::importer::LoadWorldMap(disc, data->world_map);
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
} // namespace bof3::importer
