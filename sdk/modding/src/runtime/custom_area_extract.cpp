#include <openbof/modding/prototype_luau.hpp>

#include "custom_area_internal.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace openbof::modding {

namespace {

using detail::AreaIndexMap;
using detail::GetBool;
using detail::GetNum;
using detail::GetStr;
using detail::GetU32;
using detail::ResolveAreaRef;

[[nodiscard]] CustomTileSource ReadTileSource(const sim::PrototypeRecord& rec, StrView prefix) {
    CustomTileSource src{};
    const Str x_key = Str(prefix) + "_x";
    const Str y_key = Str(prefix) + "_y";
    const Str slot_key = Str(prefix) + "_slot";
    if (const auto sx = GetU32(rec, x_key), sy = GetU32(rec, y_key); sx && sy) {
        src.x = *sx;
        src.y = *sy;
        src.use_coords = true;
    }
    if (const auto slot = GetU32(rec, slot_key); slot && *slot <= std::numeric_limits<u16>::max()) {
        src.slot = static_cast<u16>(*slot);
        src.explicit_slot = true;
    }
    return src;
}

void ExtractAreaSpecs(const sim::PrototypeDb& db, std::vector<CustomAreaSpec>& areas, AreaIndexMap& by_id) {
    for (const Str& id : db.Ids("custom_area")) {
        const auto* rec = db.find("custom_area", id);
        if (!rec) continue;
        CustomAreaSpec spec{};
        spec.id = id;
        spec.name = Str(GetStr(*rec, "name").value_or(id));
        spec.atlas_source = Str(GetStr(*rec, "atlas_source").value_or(""));
        spec.width = GetU32(*rec, "width").value_or(0u);
        spec.height = GetU32(*rec, "height").value_or(0u);
        spec.spawn = {static_cast<f32>(GetNum(*rec, "spawn_x").value_or(static_cast<f64>(spec.width) * 0.5)),
                      static_cast<f32>(GetNum(*rec, "spawn_y").value_or(static_cast<f64>(spec.height) * 0.5))};
        spec.wall_border = GetBool(*rec, "wall_border").value_or(true);
        spec.safe_zone = GetBool(*rec, "safe_zone").value_or(true);
        spec.all_items_shop = GetBool(*rec, "all_items_shop").value_or(false);
        spec.guaranteed_escape = GetBool(*rec, "guaranteed_escape").value_or(true);
        spec.unlock_sandbox_kit = GetBool(*rec, "unlock_sandbox_kit").value_or(false);
        spec.encounter_rate = static_cast<f32>(GetNum(*rec, "encounter_rate").value_or(0.0));
        spec.bgm_area = Str(GetStr(*rec, "bgm_area").value_or(""));
        spec.bgm_track = GetU32(*rec, "bgm_track").value_or(0u);
        spec.default_floor = ReadTileSource(*rec, "floor_tile");
        spec.default_floor_alt = ReadTileSource(*rec, "floor_alt_tile");
        spec.default_wall = ReadTileSource(*rec, "wall_tile");

        by_id.insert_or_assign(spec.id, areas.size());
        areas.push_back(std::move(spec));
    }
}

[[nodiscard]] bool ParseRegionCellCode(const sim::PrototypeRecord& rec, const Str& id, CustomAreaRegion& region,
                                       std::vector<ValidationIssue>& issues) {
    const auto code = GetU32(rec, "cell_code");
    if (!code) return true;
    constexpr u32 kMaxCellCode = 255u;
    if (*code > kMaxCellCode) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area_region", id, "cell_code", "cell_code must be in [0, 255]"});
        return false;
    }
    region.cell_code = static_cast<u8>(*code);
    return true;
}

void ParseRegionHeights(const sim::PrototypeRecord& rec, CustomAreaRegion& region) {
    if (const auto h = GetNum(rec, "height")) region.height = static_cast<f32>(*h);
    const auto h0 = GetNum(rec, "h0");
    const auto h1 = GetNum(rec, "h1");
    const auto h2 = GetNum(rec, "h2");
    const auto h3 = GetNum(rec, "h3");
    if (h0 || h1 || h2 || h3) {
        const f32 base = region.height.value_or(0.0f);
        region.corners = std::array<f32, kCustomAreaCornerCount>{
            static_cast<f32>(h0.value_or(base)), static_cast<f32>(h1.value_or(base)),
            static_cast<f32>(h2.value_or(base)), static_cast<f32>(h3.value_or(base))};
    }
}

[[nodiscard]] bool ParseRegionRamp(const sim::PrototypeRecord& rec, const Str& id, CustomAreaRegion& region,
                                   std::vector<ValidationIssue>& issues) {
    const auto ramp_str = GetStr(rec, "ramp_dir");
    if (!ramp_str) return true;
    const auto parsed_dir = ParseCustomRampDir(*ramp_str);
    if (!parsed_dir) {
        issues.push_back({ValidationSeverity::Error, "custom_area_region", id, "ramp_dir",
                          "unknown ramp_dir '" + Str(*ramp_str) + "'"});
        return false;
    }
    region.ramp_dir = *parsed_dir;
    region.ramp_start = static_cast<f32>(GetNum(rec, "height_start").value_or(0.0));
    region.ramp_end = static_cast<f32>(GetNum(rec, "height_end").value_or(0.0));
    return true;
}

void ExtractAreaRegions(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                        std::vector<ValidationIssue>& issues) {
    struct OrderedRegion {
        i64 order = 0;
        Str id;
        Str area;
        CustomAreaRegion region;
    };
    std::vector<OrderedRegion> ordered_regions;
    for (const Str& id : db.Ids("custom_area_region")) {
        const auto* rec = db.find("custom_area_region", id);
        if (!rec) continue;
        const auto area_id =
            ResolveAreaRef(*rec, by_id, "custom_area_region", id, "region references unknown custom_area", issues);
        if (!area_id) continue;

        CustomAreaRegion region{};
        region.id = id;
        region.x = GetU32(*rec, "x").value_or(0u);
        region.y = GetU32(*rec, "y").value_or(0u);
        region.w = GetU32(*rec, "w").value_or(1u);
        region.h = GetU32(*rec, "h").value_or(1u);
        if (!ParseRegionCellCode(*rec, id, region, issues)) continue;
        ParseRegionHeights(*rec, region);
        if (!ParseRegionRamp(*rec, id, region, issues)) continue;
        region.tile = ReadTileSource(*rec, "tile");
        region.color = GetU32(*rec, "color");
        region.wall_sides = GetBool(*rec, "wall_sides").value_or(true);

        const auto order = static_cast<i64>(GetNum(*rec, "order").value_or(0.0));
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

Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>> ExtractCustomAreas(const sim::PrototypeDb& db) {
    std::vector<CustomAreaSpec> areas;
    std::vector<ValidationIssue> issues;
    AreaIndexMap by_id;

    ExtractAreaSpecs(db, areas, by_id);
    ExtractAreaRegions(db, by_id, areas, issues);
    detail::ExtractAreaEntities(db, by_id, areas, issues);
    detail::ExtractAreaTriggers(db, by_id, areas, issues);

    for (const CustomAreaSpec& area : areas) {
        auto area_issues = ValidateCustomArea(area);
        issues.insert(issues.end(), area_issues.begin(), area_issues.end());
    }
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }
    return areas;
}

Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>>
ExtractCustomAreas(const PrototypeRegistry& registry) {
    sim::PrototypeDb db;
    ExportToLuauDb(registry, db);
    return ExtractCustomAreas(db);
}

} // namespace openbof::modding
