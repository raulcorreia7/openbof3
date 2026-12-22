#include <openbof/modding/custom_area.hpp>

#include <array>
#include <cmath>
#include <limits>

namespace openbof::modding {

namespace {

constexpr u32 kMinAreaDim = 4u;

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
    if (region.x >= spec.width || region.y >= spec.height || region.w > spec.width - region.x ||
        region.h > spec.height - region.y) {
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
    const bool valid_width = spec.width >= kMinAreaDim;
    const bool valid_height = spec.height >= kMinAreaDim;
    if (!valid_width) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area", spec.id, "width", "custom area width must be >= 4"});
    }
    if (!valid_height) {
        issues.push_back(
            {ValidationSeverity::Error, "custom_area", spec.id, "height", "custom area height must be >= 4"});
    }
    if (valid_width && valid_height && spec.width > std::numeric_limits<u32>::max() / spec.height) {
        issues.push_back({ValidationSeverity::Error, "custom_area", spec.id, "dimensions",
                          "custom area dimensions overflow u32 cell count"});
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

} // namespace openbof::modding
