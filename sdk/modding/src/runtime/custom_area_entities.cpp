#include "custom_area_internal.hpp"

#include <utility>

namespace openbof::modding::detail {

namespace {

[[nodiscard]] CustomAreaEntity build_area_entity(const Str& id, CustomEntityKind kind,
                                                 const sim::PrototypeRecord& rec) {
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

} // namespace

void extract_area_entities(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                           std::vector<ValidationIssue>& issues) {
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

void extract_area_triggers(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                           std::vector<ValidationIssue>& issues) {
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

} // namespace openbof::modding::detail
