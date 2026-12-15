#include "area_sprites.hpp"

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package,
                                    engine::core::Str* error) {
    if (!source || !package) return false;
    try {
        auto data = std::make_shared<bof3::GameContent>();
        if (!engine_load_areas(source, &data->areas, error) || !engine_load_items(source, &data->items, error) ||
            !engine_load_art(source, &data->art, error) || !engine_load_abilities(source, &data->abilities, error) ||
            !engine_load_stores(source, &data->stores, error) || !engine_load_party(source, &data->catalog, error))
            return false;
        bof3::legacy::DiscCueReader disc;
        if (const auto ok = disc.open(source); !ok) throw std::runtime_error(ok.error());
        bof3::legacy::load_battle_party(disc, *data);
        bof3::legacy::load_enemy_art(disc, *data);
        bof3::legacy::load_scores(disc, *data);
        bof3::legacy::load_system_messages(disc, *data);
        bof3::legacy::load_campaign(disc, data->campaign);
        bof3::legacy::load_world_map(disc, data->world_map);
        *package = {bof3::GameContent::schema, std::move(data)};
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}
