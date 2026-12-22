#include "custom_area_internal.hpp"

#include <utility>

namespace openbof::modding::detail {

namespace {

[[nodiscard]] CustomAreaEntity BuildAreaEntity(const Str& id, CustomEntityKind kind, const sim::PrototypeRecord& rec) {
    CustomAreaEntity entity{};
    entity.id = id;
    entity.kind = kind;
    entity.position = {static_cast<f32>(GetNum(rec, "x").value_or(-1.0)),
                       static_cast<f32>(GetNum(rec, "y").value_or(-1.0))};
    entity.half_extent = {static_cast<f32>(GetNum(rec, "half_x").value_or(0.0)),
                          static_cast<f32>(GetNum(rec, "half_y").value_or(0.0))};
    entity.label = Str(GetStr(rec, "label").value_or(""));
    entity.dialogue = Str(GetStr(rec, "dialogue").value_or(""));
    entity.sprite_area = Str(GetStr(rec, "sprite_area").value_or(""));
    entity.sprite_kind = Str(GetStr(rec, "sprite_kind").value_or(""));
    entity.sprite_index = GetU32(rec, "sprite_index").value_or(0u);
    entity.character_sprite = GetU32(rec, "character_sprite");
    entity.facing_left = GetBool(rec, "facing_left").value_or(true);
    entity.pace = GetBool(rec, "pace").value_or(false);
    entity.target_area = Str(GetStr(rec, "target_area").value_or(""));
    if (const auto tx = GetNum(rec, "target_x"), ty = GetNum(rec, "target_y"); tx && ty) {
        entity.target_pos = Vec2{static_cast<f32>(*tx), static_cast<f32>(*ty)};
    }
    entity.target_activity = Str(GetStr(rec, "target_activity").value_or(""));
    entity.target_chapter = GetU32(rec, "target_chapter");
    entity.target_sequence = GetU32(rec, "target_sequence").value_or(0u);
    entity.target_kind = Str(GetStr(rec, "target_kind").value_or(""));
    entity.spawner_mode = Str(GetStr(rec, "spawner_mode").value_or(""));
    entity.value = GetU32(rec, "value").value_or(0u);
    entity.item_category = GetU32(rec, "item_category").value_or(0u);
    entity.item_id = GetU32(rec, "item_id").value_or(0u);
    entity.control_event = Str(GetStr(rec, "control_event").value_or(""));
    entity.control_payload = GetNum(rec, "control_payload").value_or(0.0);
    return entity;
}

} // namespace

void ExtractAreaEntities(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                         std::vector<ValidationIssue>& issues) {
    for (const Str& id : db.Ids("custom_area_entity")) {
        const auto* rec = db.find("custom_area_entity", id);
        if (!rec) continue;
        const auto area_id =
            ResolveAreaRef(*rec, by_id, "custom_area_entity", id, "entity references unknown custom_area", issues);
        if (!area_id) continue;
        const auto kind_str = GetStr(*rec, "kind").value_or("actor");
        const auto parsed_kind = ParseCustomEntityKind(kind_str);
        if (!parsed_kind) {
            issues.push_back({ValidationSeverity::Error, "custom_area_entity", id, "kind",
                              "unknown entity kind '" + Str(kind_str) + "'"});
            continue;
        }
        areas[by_id.at(*area_id)].entities.push_back(BuildAreaEntity(id, *parsed_kind, *rec));
    }
}

void ExtractAreaTriggers(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                         std::vector<ValidationIssue>& issues) {
    for (const Str& id : db.Ids("custom_area_trigger")) {
        const auto* rec = db.find("custom_area_trigger", id);
        if (!rec) continue;
        const auto area_id =
            ResolveAreaRef(*rec, by_id, "custom_area_trigger", id, "trigger references unknown custom_area", issues);
        if (!area_id) continue;
        CustomAreaTrigger trig{};
        trig.id = id;
        trig.position = {static_cast<f32>(GetNum(*rec, "x").value_or(-1.0)),
                         static_cast<f32>(GetNum(*rec, "y").value_or(-1.0))};
        trig.size = {static_cast<f32>(GetNum(*rec, "w").value_or(1.0)),
                     static_cast<f32>(GetNum(*rec, "h").value_or(1.0))};
        trig.once = GetBool(*rec, "once").value_or(false);
        trig.banner = Str(GetStr(*rec, "banner").value_or(""));
        trig.event_name = Str(GetStr(*rec, "event").value_or(""));
        trig.payload = GetNum(*rec, "payload").value_or(0.0);
        trig.warp_area = Str(GetStr(*rec, "warp_area").value_or(""));
        if (const auto wx = GetNum(*rec, "warp_x"), wy = GetNum(*rec, "warp_y"); wx && wy) {
            trig.warp_pos = Vec2{static_cast<f32>(*wx), static_cast<f32>(*wy)};
        }
        areas[by_id.at(*area_id)].triggers.push_back(std::move(trig));
    }
}

} // namespace openbof::modding::detail
