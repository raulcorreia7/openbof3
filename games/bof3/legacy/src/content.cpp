#include "area_sprites.hpp"
#include "catalog.hpp"

#include <memory>
#include <stdexcept>

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package,
                                    engine::core::Str* error) {
    if (!source || !package) return false;
    if (error) error->clear();
    try {
        bof3::legacy::DiscCueReader disc;
        if (const auto ok = disc.open(source); !ok) throw std::runtime_error(ok.error());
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
