#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/custom_area.hpp>
#include <openbof3/modding/prototype_luau.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace openbof3::sdk::modding {

namespace {

constexpr u32 kMinAreaDim = 4u;
constexpr u32 kMaxAreaDim = 256u;

[[nodiscard]] Opt<f64> get_num(const engine::sim::PrototypeRecord& rec, StrView key) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end() || !std::isfinite(it->second)) return std::nullopt;
    return it->second;
}

[[nodiscard]] Opt<u32> get_u32(const engine::sim::PrototypeRecord& rec, StrView key) {
    const auto v = get_num(rec, key);
    if (!v || *v < 0.0 || *v > static_cast<f64>(std::numeric_limits<u32>::max())) return std::nullopt;
    return static_cast<u32>(*v);
}

[[nodiscard]] Opt<StrView> get_str(const engine::sim::PrototypeRecord& rec, StrView key) {
    const auto it = rec.strings.find(Str(key));
    if (it == rec.strings.end()) return std::nullopt;
    return StrView{it->second};
}

[[nodiscard]] Opt<bool> get_bool(const engine::sim::PrototypeRecord& rec, StrView key) {
    const auto it = rec.flags.find(Str(key));
    if (it == rec.flags.end()) return std::nullopt;
    return it->second;
}

[[nodiscard]] CustomTileSource read_tile_source(const engine::sim::PrototypeRecord& rec, StrView prefix) {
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

struct EntityKindNameEntry {
    CustomEntityKind kind;
    StrView name;
};

struct EntityKindAliasEntry {
    StrView name;
    CustomEntityKind kind;
};

constexpr std::array<EntityKindNameEntry, 16> kEntityKindNames = {{
    {CustomEntityKind::Actor, "actor"},
    {CustomEntityKind::Chest, "chest"},
    {CustomEntityKind::Portal, "portal"},
    {CustomEntityKind::Shop, "shop"},
    {CustomEntityKind::Inn, "inn"},
    {CustomEntityKind::Camp, "camp"},
    {CustomEntityKind::Master, "master"},
    {CustomEntityKind::Skills, "skills"},
    {CustomEntityKind::Party, "party"},
    {CustomEntityKind::BattleSpawner, "battle_spawner"},
    {CustomEntityKind::BossSpawner, "boss_spawner"},
    {CustomEntityKind::ActivityPortal, "activity_portal"},
    {CustomEntityKind::ChapterPortal, "chapter_portal"},
    {CustomEntityKind::Gene, "gene"},
    {CustomEntityKind::Target, "target"},
    {CustomEntityKind::Decoration, "decoration"},
}};

constexpr std::array<EntityKindAliasEntry, 27> kEntityKindAliases = {{
    {"actor", CustomEntityKind::Actor},
    {"npc", CustomEntityKind::Actor},
    {"chest", CustomEntityKind::Chest},
    {"portal", CustomEntityKind::Portal},
    {"warp", CustomEntityKind::Portal},
    {"doorway", CustomEntityKind::Portal},
    {"shop", CustomEntityKind::Shop},
    {"inn", CustomEntityKind::Inn},
    {"camp", CustomEntityKind::Camp},
    {"master", CustomEntityKind::Master},
    {"skills", CustomEntityKind::Skills},
    {"skill_ink", CustomEntityKind::Skills},
    {"party", CustomEntityKind::Party},
    {"party_station", CustomEntityKind::Party},
    {"battle_spawner", CustomEntityKind::BattleSpawner},
    {"battle", CustomEntityKind::BattleSpawner},
    {"boss_spawner", CustomEntityKind::BossSpawner},
    {"boss", CustomEntityKind::BossSpawner},
    {"activity_portal", CustomEntityKind::ActivityPortal},
    {"activity", CustomEntityKind::ActivityPortal},
    {"chapter_portal", CustomEntityKind::ChapterPortal},
    {"chapter", CustomEntityKind::ChapterPortal},
    {"gene", CustomEntityKind::Gene},
    {"target", CustomEntityKind::Target},
    {"obstacle", CustomEntityKind::Target},
    {"decoration", CustomEntityKind::Decoration},
    {"prop", CustomEntityKind::Decoration},
}};

[[nodiscard]] bool is_in_area_bounds(Vec2 pos, u32 width, u32 height) noexcept {
    return std::isfinite(pos.x) && std::isfinite(pos.y) && pos.x >= 0.0f && pos.y >= 0.0f &&
           pos.x < static_cast<f32>(width) && pos.y < static_cast<f32>(height);
}

[[nodiscard]] bool is_valid_trigger_bounds(const CustomAreaTrigger& trig, u32 width, u32 height) noexcept {
    return std::isfinite(trig.size.x) && std::isfinite(trig.size.y) && trig.size.x > 0.0f && trig.size.y > 0.0f &&
           is_in_area_bounds(trig.position, width, height);
}

void validate_area_region(const CustomAreaSpec& spec, const CustomAreaRegion& region,
                          std::vector<ValidationIssue>& issues) {
    if (region.w == 0u || region.h == 0u) {
        issues.push_back({ValidationSeverity::Error, "custom_area_region", region.id, "size",
                          "region width and height must be positive"});
        return;
    }
    if (region.x >= spec.width || region.y >= spec.height || region.x + region.w > spec.width ||
        region.y + region.h > spec.height) {
        issues.push_back({ValidationSeverity::Error, "custom_area_region", region.id, "bounds",
                          "region exceeds custom area dimensions"});
    }
    if (region.height && !std::isfinite(*region.height)) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area_region", region.id, "height", "region height must be finite"});
    }
}

void validate_area_entity(const CustomAreaSpec& spec, const CustomAreaEntity& entity,
                          std::vector<ValidationIssue>& issues) {
    if (!is_in_area_bounds(entity.position, spec.width, spec.height)) {
        issues.push_back({ValidationSeverity::Error, "custom_area_entity", entity.id, "position",
                          "entity position is out of custom area bounds"});
    }
    if (entity.kind == CustomEntityKind::Portal && entity.target_area.empty()) {
        issues.push_back({ValidationSeverity::Error, "custom_area_entity", entity.id, "target_area",
                          "portal entity requires non-empty target_area"});
    }
    if (entity.kind == CustomEntityKind::ActivityPortal && entity.target_activity.empty()) {
        issues.push_back({ValidationSeverity::Error, "custom_area_entity", entity.id, "target_activity",
                          "activity_portal entity requires non-empty target_activity"});
    }
    if (entity.kind == CustomEntityKind::ChapterPortal && !entity.target_chapter) {
        issues.push_back({ValidationSeverity::Error, "custom_area_entity", entity.id, "target_chapter",
                          "chapter_portal entity requires target_chapter"});
    }
}

void validate_area_trigger(const CustomAreaSpec& spec, const CustomAreaTrigger& trig,
                           std::vector<ValidationIssue>& issues) {
    if (!is_valid_trigger_bounds(trig, spec.width, spec.height)) {
        issues.push_back({ValidationSeverity::Error, "custom_area_trigger", trig.id, "bounds",
                          "trigger position/size is invalid or out of bounds"});
    }
}

using AreaIndexMap = ankerl::unordered_dense::map<Str, usize>;

void extract_area_specs(const engine::sim::PrototypeDb& db, std::vector<CustomAreaSpec>& areas, AreaIndexMap& by_id) {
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

[[nodiscard]] bool parse_region_cell_code(const engine::sim::PrototypeRecord& rec, const Str& id,
                                          CustomAreaRegion& region, std::vector<ValidationIssue>& issues) {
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

void parse_region_heights(const engine::sim::PrototypeRecord& rec, CustomAreaRegion& region) {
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

[[nodiscard]] bool parse_region_ramp(const engine::sim::PrototypeRecord& rec, const Str& id, CustomAreaRegion& region,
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

[[nodiscard]] Opt<Str> resolve_area_ref(const engine::sim::PrototypeRecord& rec, const AreaIndexMap& by_id,
                                        StrView category, const Str& id, StrView message,
                                        std::vector<ValidationIssue>& issues) {
    const auto area_id = get_str(rec, "area");
    if (!area_id || !by_id.contains(Str(*area_id))) {
        issues.push_back({ValidationSeverity::Error, Str(category), id, "area", Str(message)});
        return std::nullopt;
    }
    return Str(*area_id);
}

void extract_area_regions(const engine::sim::PrototypeDb& db, const AreaIndexMap& by_id,
                          std::vector<CustomAreaSpec>& areas, std::vector<ValidationIssue>& issues) {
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

[[nodiscard]] CustomAreaEntity build_area_entity(const Str& id, CustomEntityKind kind,
                                                 const engine::sim::PrototypeRecord& rec) {
    CustomAreaEntity entity{};
    entity.id = id;
    entity.kind = kind;
    entity.position = {static_cast<f32>(get_num(rec, "x").value_or(-1.0)),
                       static_cast<f32>(get_num(rec, "y").value_or(-1.0))};
    entity.half_extent = {static_cast<f32>(get_num(rec, "half_x").value_or(0.0)),
                          static_cast<f32>(get_num(rec, "half_y").value_or(0.0))};
    entity.label = Str(get_str(rec, "label").value_or(""));
    entity.dialogue = Str(get_str(rec, "dialogue").value_or(""));
    entity.sprite_area = Str(get_str(rec, "sprite_area").value_or(""));
    entity.sprite_kind = Str(get_str(rec, "sprite_kind").value_or(""));
    entity.sprite_index = get_u32(rec, "sprite_index").value_or(0u);
    entity.character_sprite = get_u32(rec, "character_sprite");
    entity.facing_left = get_bool(rec, "facing_left").value_or(true);
    entity.pace = get_bool(rec, "pace").value_or(false);
    entity.target_area = Str(get_str(rec, "target_area").value_or(""));
    if (const auto tx = get_num(rec, "target_x"), ty = get_num(rec, "target_y"); tx && ty) {
        entity.target_pos = Vec2{static_cast<f32>(*tx), static_cast<f32>(*ty)};
    }
    entity.target_activity = Str(get_str(rec, "target_activity").value_or(""));
    entity.target_chapter = get_u32(rec, "target_chapter");
    entity.target_sequence = get_u32(rec, "target_sequence").value_or(0u);
    entity.target_kind = Str(get_str(rec, "target_kind").value_or(""));
    entity.spawner_mode = Str(get_str(rec, "spawner_mode").value_or(""));
    entity.value = get_u32(rec, "value").value_or(0u);
    entity.item_category = get_u32(rec, "item_category").value_or(0u);
    entity.item_id = get_u32(rec, "item_id").value_or(0u);
    entity.control_event = Str(get_str(rec, "control_event").value_or(""));
    entity.control_payload = get_num(rec, "control_payload").value_or(0.0);
    return entity;
}

void extract_area_entities(const engine::sim::PrototypeDb& db, const AreaIndexMap& by_id,
                           std::vector<CustomAreaSpec>& areas, std::vector<ValidationIssue>& issues) {
    for (const Str& id : db.ids("custom_area_entity")) {
        const auto* rec = db.find("custom_area_entity", id);
        if (!rec) continue;
        const auto area_id =
            resolve_area_ref(*rec, by_id, "custom_area_entity", id, "entity references unknown custom_area", issues);
        if (!area_id) continue;
        const auto kind_str = get_str(*rec, "kind").value_or("actor");
        const auto parsed_kind = parse_custom_entity_kind(kind_str);
        if (!parsed_kind) {
            issues.push_back({ValidationSeverity::Error, "custom_area_entity", id, "kind",
                              "unknown entity kind '" + Str(kind_str) + "'"});
            continue;
        }
        areas[by_id.at(*area_id)].entities.push_back(build_area_entity(id, *parsed_kind, *rec));
    }
}

void extract_area_triggers(const engine::sim::PrototypeDb& db, const AreaIndexMap& by_id,
                           std::vector<CustomAreaSpec>& areas, std::vector<ValidationIssue>& issues) {
    for (const Str& id : db.ids("custom_area_trigger")) {
        const auto* rec = db.find("custom_area_trigger", id);
        if (!rec) continue;
        const auto area_id =
            resolve_area_ref(*rec, by_id, "custom_area_trigger", id, "trigger references unknown custom_area", issues);
        if (!area_id) continue;
        CustomAreaTrigger trig{};
        trig.id = id;
        trig.position = {static_cast<f32>(get_num(*rec, "x").value_or(-1.0)),
                         static_cast<f32>(get_num(*rec, "y").value_or(-1.0))};
        trig.size = {static_cast<f32>(get_num(*rec, "w").value_or(1.0)),
                     static_cast<f32>(get_num(*rec, "h").value_or(1.0))};
        trig.once = get_bool(*rec, "once").value_or(false);
        trig.banner = Str(get_str(*rec, "banner").value_or(""));
        trig.event_name = Str(get_str(*rec, "event").value_or(""));
        trig.payload = get_num(*rec, "payload").value_or(0.0);
        trig.warp_area = Str(get_str(*rec, "warp_area").value_or(""));
        if (const auto wx = get_num(*rec, "warp_x"), wy = get_num(*rec, "warp_y"); wx && wy) {
            trig.warp_pos = Vec2{static_cast<f32>(*wx), static_cast<f32>(*wy)};
        }
        areas[by_id.at(*area_id)].triggers.push_back(std::move(trig));
    }
}

} // namespace

StrView custom_entity_kind_name(CustomEntityKind kind) noexcept {
    for (const EntityKindNameEntry& entry : kEntityKindNames) {
        if (entry.kind == kind) return entry.name;
    }
    return "actor";
}

Opt<CustomEntityKind> parse_custom_entity_kind(StrView name) noexcept {
    for (const EntityKindAliasEntry& entry : kEntityKindAliases) {
        if (entry.name == name) return entry.kind;
    }
    return std::nullopt;
}

Opt<CustomRampDir> parse_custom_ramp_dir(StrView name) noexcept {
    if (name.empty() || name == "none") return CustomRampDir::None;
    if (name == "north" || name == "up") return CustomRampDir::North;
    if (name == "south" || name == "down") return CustomRampDir::South;
    if (name == "east" || name == "right") return CustomRampDir::East;
    if (name == "west" || name == "left") return CustomRampDir::West;
    return std::nullopt;
}

std::array<f32, 4> compute_ramp_corners(CustomRampDir dir, u32 dx, u32 dy, u32 w, u32 h, f32 start_h,
                                        f32 end_h) noexcept {
    if (dir == CustomRampDir::None || w == 0u || h == 0u) {
        return {start_h, start_h, start_h, start_h};
    }
    const auto lerp_h = [start_h, end_h](f32 t) noexcept { return start_h + (end_h - start_h) * t; };
    switch (dir) {
    case CustomRampDir::North: {
        // Starts at south edge (dy == h - 1 -> 0) and rises toward north edge (dy == 0 -> 1).
        const f32 t_south = static_cast<f32>(h - 1u - dy) / static_cast<f32>(h);
        const f32 t_north = static_cast<f32>(h - dy) / static_cast<f32>(h);
        const f32 hn = lerp_h(t_north);
        const f32 hs = lerp_h(t_south);
        return {hn, hn, hs, hs};
    }
    case CustomRampDir::South: {
        const f32 t_north = static_cast<f32>(dy) / static_cast<f32>(h);
        const f32 t_south = static_cast<f32>(dy + 1u) / static_cast<f32>(h);
        const f32 hn = lerp_h(t_north);
        const f32 hs = lerp_h(t_south);
        return {hn, hn, hs, hs};
    }
    case CustomRampDir::East: {
        const f32 t_west = static_cast<f32>(dx) / static_cast<f32>(w);
        const f32 t_east = static_cast<f32>(dx + 1u) / static_cast<f32>(w);
        const f32 hw = lerp_h(t_west);
        const f32 he = lerp_h(t_east);
        return {hw, he, hw, he};
    }
    case CustomRampDir::West: {
        const f32 t_east = static_cast<f32>(w - 1u - dx) / static_cast<f32>(w);
        const f32 t_west = static_cast<f32>(w - dx) / static_cast<f32>(w);
        const f32 hw = lerp_h(t_west);
        const f32 he = lerp_h(t_east);
        return {hw, he, hw, he};
    }
    case CustomRampDir::None:
        break;
    }
    return {start_h, start_h, start_h, start_h};
}

std::vector<ValidationIssue> validate_custom_area(const CustomAreaSpec& spec) {
    std::vector<ValidationIssue> issues;
    if (spec.id.empty()) {
        issues.push_back({ValidationSeverity::Error, "custom_area", spec.id, "id", "custom area id must not be empty"});
    }
    if (spec.width < kMinAreaDim || spec.width > kMaxAreaDim) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area", spec.id, "width", "custom area width must be in [4, 256]"});
    }
    if (spec.height < kMinAreaDim || spec.height > kMaxAreaDim) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area", spec.id, "height", "custom area height must be in [4, 256]"});
    }
    if (!is_in_area_bounds(spec.spawn, spec.width, spec.height)) {
        issues.push_back({ValidationSeverity::Error, "custom_area", spec.id, "spawn",
                          "custom area spawn position is out of bounds"});
    }
    for (const CustomAreaRegion& region : spec.regions) {
        validate_area_region(spec, region, issues);
    }
    for (const CustomAreaEntity& entity : spec.entities) {
        validate_area_entity(spec, entity, issues);
    }
    for (const CustomAreaTrigger& trig : spec.triggers) {
        validate_area_trigger(spec, trig, issues);
    }
    return issues;
}

Expected<std::vector<CustomAreaSpec>, std::vector<ValidationIssue>>
extract_custom_areas(const engine::sim::PrototypeDb& db) {
    std::vector<CustomAreaSpec> areas;
    std::vector<ValidationIssue> issues;
    AreaIndexMap by_id;

    extract_area_specs(db, areas, by_id);
    extract_area_regions(db, by_id, areas, issues);
    extract_area_entities(db, by_id, areas, issues);
    extract_area_triggers(db, by_id, areas, issues);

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
    engine::sim::PrototypeDb db;
    export_to_luau_db(registry, db);
    return extract_custom_areas(db);
}

} // namespace openbof3::sdk::modding
