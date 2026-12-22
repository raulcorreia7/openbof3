#include <openbof/modding/prototype_luau.hpp>

#include "custom_area_internal.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace openbof::modding {

namespace {

using detail::AreaIndexMap;
using detail::get_bool;
using detail::get_num;
using detail::get_str;
using detail::get_u32;
using detail::resolve_area_ref;

[[nodiscard]] CustomTileSource read_tile_source(const sim::PrototypeRecord& rec, StrView prefix) {
    CustomTileSource src{};
    const Str x_key = Str(prefix) + "_x";
    const Str y_key = Str(prefix) + "_y";
    const Str slot_key = Str(prefix) + "_slot";
    if (const auto sx = get_u32(rec, x_key), sy = get_u32(rec, y_key); sx && sy) {
        src.x = *sx;
        src.y = *sy;
        src.use_coords = true;
    }
    if (const auto slot = get_u32(rec, slot_key); slot && *slot <= std::numeric_limits<u16>::max()) {
        src.slot = static_cast<u16>(*slot);
        src.explicit_slot = true;
    }
    return src;
}

void extract_area_specs(const sim::PrototypeDb& db, std::vector<CustomAreaSpec>& areas, AreaIndexMap& by_id) {
    for (const Str& id : db.ids("custom_area")) {
        const auto* rec = db.find("custom_area", id);
        if (!rec) continue;
        CustomAreaSpec spec{};
        spec.id = id;
        spec.name = Str(get_str(*rec, "name").value_or(id));
        spec.atlas_source = Str(get_str(*rec, "atlas_source").value_or(""));
        spec.width = get_u32(*rec, "width").value_or(0u);
        spec.height = get_u32(*rec, "height").value_or(0u);
        spec.spawn = {static_cast<f32>(get_num(*rec, "spawn_x").value_or(static_cast<f64>(spec.width) * 0.5)),
                      static_cast<f32>(get_num(*rec, "spawn_y").value_or(static_cast<f64>(spec.height) * 0.5))};
        spec.wall_border = get_bool(*rec, "wall_border").value_or(true);
        spec.safe_zone = get_bool(*rec, "safe_zone").value_or(true);
        spec.all_items_shop = get_bool(*rec, "all_items_shop").value_or(false);
        spec.guaranteed_escape = get_bool(*rec, "guaranteed_escape").value_or(true);
        spec.unlock_sandbox_kit = get_bool(*rec, "unlock_sandbox_kit").value_or(false);
        spec.encounter_rate = static_cast<f32>(get_num(*rec, "encounter_rate").value_or(0.0));
        spec.bgm_area = Str(get_str(*rec, "bgm_area").value_or(""));
        spec.bgm_track = get_u32(*rec, "bgm_track").value_or(0u);
        spec.default_floor = read_tile_source(*rec, "floor_tile");
        spec.default_floor_alt = read_tile_source(*rec, "floor_alt_tile");
        spec.default_wall = read_tile_source(*rec, "wall_tile");

        by_id.insert_or_assign(spec.id, areas.size());
        areas.push_back(std::move(spec));
    }
}

[[nodiscard]] bool parse_region_cell_code(const sim::PrototypeRecord& rec, const Str& id, CustomAreaRegion& region,
                                          std::vector<ValidationIssue>& issues) {
    const auto code = get_u32(rec, "cell_code");
    if (!code) return true;
    if (*code > 255u) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area_region", id, "cell_code", "cell_code must be in [0, 255]"});
        return false;
    }
    region.cell_code = static_cast<u8>(*code);
    return true;
}

void parse_region_heights(const sim::PrototypeRecord& rec, CustomAreaRegion& region) {
    if (const auto h = get_num(rec, "height")) region.height = static_cast<f32>(*h);
    const auto h0 = get_num(rec, "h0");
    const auto h1 = get_num(rec, "h1");
    const auto h2 = get_num(rec, "h2");
    const auto h3 = get_num(rec, "h3");
    if (h0 || h1 || h2 || h3) {
        const f32 base = region.height.value_or(0.0f);
        region.corners = std::array<f32, 4>{static_cast<f32>(h0.value_or(base)), static_cast<f32>(h1.value_or(base)),
                                            static_cast<f32>(h2.value_or(base)), static_cast<f32>(h3.value_or(base))};
    }
}

[[nodiscard]] bool parse_region_ramp(const sim::PrototypeRecord& rec, const Str& id, CustomAreaRegion& region,
                                     std::vector<ValidationIssue>& issues) {
    const auto ramp_str = get_str(rec, "ramp_dir");
    if (!ramp_str) return true;
    const auto parsed_dir = parse_custom_ramp_dir(*ramp_str);
    if (!parsed_dir) {
        issues.push_back({ValidationSeverity::Error, "custom_area_region", id, "ramp_dir",
                          "unknown ramp_dir '" + Str(*ramp_str) + "'"});
        return false;
    }
    region.ramp_dir = *parsed_dir;
    region.ramp_start = static_cast<f32>(get_num(rec, "height_start").value_or(0.0));
    region.ramp_end = static_cast<f32>(get_num(rec, "height_end").value_or(0.0));
    return true;
}

void extract_area_regions(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                          std::vector<ValidationIssue>& issues) {
    struct OrderedRegion {
        i64 order = 0;
        Str id;
        Str area;
        CustomAreaRegion region;
    };
    std::vector<OrderedRegion> ordered_regions;
    for (const Str& id : db.ids("custom_area_region")) {
        const auto* rec = db.find("custom_area_region", id);
        if (!rec) continue;
        const auto area_id =
            resolve_area_ref(*rec, by_id, "custom_area_region", id, "region references unknown custom_area", issues);
        if (!area_id) continue;

        CustomAreaRegion region{};
        region.id = id;
        region.x = get_u32(*rec, "x").value_or(0u);
        region.y = get_u32(*rec, "y").value_or(0u);
        region.w = get_u32(*rec, "w").value_or(1u);
        region.h = get_u32(*rec, "h").value_or(1u);
        if (!parse_region_cell_code(*rec, id, region, issues)) continue;
        parse_region_heights(*rec, region);
        if (!parse_region_ramp(*rec, id, region, issues)) continue;
        region.tile = read_tile_source(*rec, "tile");
        region.color = get_u32(*rec, "color");
        region.wall_sides = get_bool(*rec, "wall_sides").value_or(true);

        const auto order = static_cast<i64>(get_num(*rec, "order").value_or(0.0));
        ordered_regions.push_back({order, id, *area_id, std::move(region)});
    }
    std::ranges::stable_sort(ordered_regions, [](const OrderedRegion& a, const OrderedRegion& b) {
        return (a.order != b.order) ? (a.order < b.order) : (a.id < b.id);
    });
    for (auto& item : ordered_regions) {
        areas[by_id.at(item.area)].regions.push_back(std::move(item.region));
    }
}

} // namespace

Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>> extract_custom_areas(const sim::PrototypeDb& db) {
    std::vector<CustomAreaSpec> areas;
    std::vector<ValidationIssue> issues;
    AreaIndexMap by_id;

    extract_area_specs(db, areas, by_id);
    extract_area_regions(db, by_id, areas, issues);
    detail::extract_area_entities(db, by_id, areas, issues);
    detail::extract_area_triggers(db, by_id, areas, issues);

    for (const CustomAreaSpec& area : areas) {
        auto area_issues = validate_custom_area(area);
        issues.insert(issues.end(), area_issues.begin(), area_issues.end());
    }
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }
    return areas;
}

Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>>
extract_custom_areas(const PrototypeRegistry& registry) {
    sim::PrototypeDb db;
    export_to_luau_db(registry, db);
    return extract_custom_areas(db);
}

} // namespace openbof::modding
