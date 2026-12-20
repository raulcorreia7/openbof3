#include <bof3/legacy/disc_mount.hpp>
#include <foundation/host/directory_mount.hpp>
#include <foundation/host/zip_mount.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"

#include <filesystem>
#include <memory>
#include <stdexcept>

namespace bof3::legacy {
namespace {

foundation::io::vfs overlay_files(Span<const Str> paths) {
    foundation::io::vfs files;
    for (const auto& path : paths) {
        auto layer = std::filesystem::is_directory(path) ? foundation::host::make_directory_mount(path)
                                                         : foundation::host::make_zip_mount(path);
        if (!layer) throw std::runtime_error("cannot mount " + path);
        const auto root = (*layer)->stat("emi");
        if (!root || !root->directory) throw std::runtime_error("expected emi/ in " + path);
        files.add(std::move(*layer));
    }
    return files;
}

} // namespace

extern "C" bool engine_load_content_with_mods(const char* source, Span<const Str> paths,
                                              engine::sim::ContentPackage* package, engine::core::Str* error) {
    if (!source || !package) return false;
    if (error) error->clear();
    try {
        auto reader = std::make_shared<DiscCueReader>();
        if (const auto ok = reader->open(source); !ok) throw std::runtime_error(ok.error());
        const auto index = reader->list_files();
        auto mounted = make_disc_mount(std::move(reader));
        if (!mounted) throw std::runtime_error("cannot index the source");
        foundation::io::vfs files;
        files.add(std::move(*mounted));
        const auto overlays = overlay_files(paths);
        const CatalogSource disc(files, index, paths.empty() ? nullptr : &overlays);
        auto data = std::make_shared<bof3::GameContent>();
        data->areas = bof3::legacy::load_areas(disc);
        data->items = bof3::legacy::load_items(disc);
        data->art = bof3::legacy::load_art_catalog(disc);
        data->abilities = bof3::legacy::load_abilities(disc);
        data->stores = bof3::legacy::load_stores(disc);
        bof3::legacy::lower_party_catalog(disc, data->catalog);
        bof3::legacy::load_battle_party(disc, *data);
        bof3::legacy::load_enemy_art(disc, *data);
        bof3::legacy::load_scores(disc, *data);
        bof3::legacy::load_system_messages(disc, *data);
        bof3::legacy::load_world_map(disc, data->world_map);
        *package = {bof3::GameContent::schema, std::move(data)};
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package, Str* error) {
    return engine_load_content_with_mods(source, {}, package, error);
}
} // namespace bof3::legacy
