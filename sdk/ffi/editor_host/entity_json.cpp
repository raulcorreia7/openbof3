#include <engine/core/json/json.hpp>
#include <engine/sim/components.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <simdjson.h>
#include <span>
#include <utility>
#include <vector>

using namespace core;
using core::literals::operator""_id;
using openbof::detail::editor::FormatSingleEntityJson;
using openbof::detail::editor::Guard;
using openbof::detail::editor::LiveEntityCount;
using openbof::detail::editor::WriteStringOut;
using sim::FieldDesc;
using sim::FieldKind;
using sim::Parent;
using sim::ReflectionCatalog;
using sim::SchemaDesc;
using sim::SimWorld;
using sim::Transform;
using sim::Vec3;

namespace {

constexpr StrView kTransformName = "Transform";
constexpr StrID kTransformId = "Transform"_id;

[[nodiscard]] std::vector<entt::entity> SortedLiveEntities(const SimWorld& world) {
    std::vector<entt::entity> out;
    const auto view = world.Registry().view<entt::entity>();
    out.reserve(LiveEntityCount(world));
    for (const entt::entity e : view) {
        out.push_back(e);
    }
    std::ranges::sort(out, [](entt::entity a, entt::entity b) {
        return static_cast<u64>(entt::to_integral(a)) < static_cast<u64>(entt::to_integral(b));
    });
    return out;
}

void AppendParentFields(json::Writer& writer, const SimWorld& world, entt::entity e) {
    const auto* parent = world.Registry().try_get<Parent>(e);
    if (!parent || parent->parent == entt::null) {
        writer.Key("parent").NullValue().Key("depth").value(0u);
        return;
    }
    writer.Key("parent").value(static_cast<u64>(entt::to_integral(parent->parent))).Key("depth").value(parent->depth);
}

[[nodiscard]] Str FormatEntityListJson(const SimWorld& world) {
    const auto entities = SortedLiveEntities(world);
    const auto dyn_ids = world.DynamicStorage().ComponentIds();
    json::Writer writer;
    writer.BeginArray();
    for (const entt::entity e : entities) {
        writer.BeginObject().Key("id").value(static_cast<u64>(entt::to_integral(e)));
        AppendParentFields(writer, world, e);
        writer.Key("components").BeginArray();
        if (world.Registry().all_of<Transform>(e)) {
            writer.value(kTransformName);
        }
        for (const StrID id : dyn_ids) {
            if (!world.DynamicStorage().Has(id, e)) continue;
            const SchemaDesc* schema = world.DynamicStorage().FindSchema(id);
            if (!schema) continue;
            writer.value(schema->name);
        }
        writer.EndArray().EndObject();
    }
    writer.EndArray();
    return writer.Take();
}

struct StagedDynamicEdit {
    StrID type_id{};
    std::vector<std::byte> bytes;
};

[[nodiscard]] bool StageComponentEdit(const SimWorld& world, entt::entity e, const SchemaDesc& transform_schema,
                                      StrView name, StrView json_text, bool& has_tx, Transform& staged_tx,
                                      std::vector<StagedDynamicEdit>& staged_dyn) {
    if (name == kTransformName) {
        if (const auto* existing = world.Registry().try_get<Transform>(e)) {
            staged_tx = *existing;
        } else {
            staged_tx = Transform{};
        }
        has_tx = true;
        return ReflectionCatalog::DeserializeJson(transform_schema, json_text, &staged_tx);
    }

    const auto dyn_ids = world.DynamicStorage().ComponentIds();
    for (const StrID id : dyn_ids) {
        const SchemaDesc* schema = world.DynamicStorage().FindSchema(id);
        if (!schema || schema->name != name) continue;
        std::vector<std::byte> buf(schema->size);
        if (const void* existing = world.DynamicStorage().get(id, e)) {
            std::memcpy(buf.data(), existing, schema->size);
        }
        if (!ReflectionCatalog::DeserializeJson(*schema, json_text, buf.data())) {
            return false;
        }
        staged_dyn.push_back(StagedDynamicEdit{id, std::move(buf)});
        return true;
    }
    return false;
}

[[nodiscard]] bool ApplyEntityJson(SimWorld& world, entt::entity e, const SchemaDesc& transform_schema, StrView json) {
    if (!world.Registry().valid(e) || json.empty()) return false;
    const simdjson::padded_string padded{json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS) return false;

    simdjson::dom::object components;
    if (root["components"].get_object().get(components) != simdjson::SUCCESS) return false;

    bool has_tx = false;
    Transform staged_tx{};
    std::vector<StagedDynamicEdit> staged_dyn;

    for (auto entry : components) {
        const Str serialized = simdjson::minify(entry.value);
        if (!StageComponentEdit(world, e, transform_schema, entry.key, serialized, has_tx, staged_tx, staged_dyn)) {
            return false;
        }
    }

    if (has_tx) {
        world.Registry().emplace_or_replace<Transform>(e, staged_tx);
    }
    for (const auto& edit : staged_dyn) {
        (void)world.DynamicStorage().emplace(edit.type_id, e, std::span<const std::byte>{edit.bytes});
    }
    return true;
}

} // namespace

namespace openbof::detail::editor {

SchemaDesc MakeTransformSchema() {
    SchemaDesc schema{};
    schema.type_id = kTransformId;
    schema.name = Str{kTransformName};
    schema.size = sizeof(Transform);
    schema.align = alignof(Transform);
    schema.fields = {
        FieldDesc{"position", "position"_id, offsetof(Transform, position), sizeof(Vec3), FieldKind::Vec3},
        FieldDesc{"rotation", "rotation"_id, offsetof(Transform, rotation), sizeof(sim::Quat), FieldKind::Quat},
        FieldDesc{"scale", "scale"_id, offsetof(Transform, scale), sizeof(Vec3), FieldKind::Vec3},
    };
    schema.layout_hash = sim::ComputeSchemaHash(schema);
    return schema;
}

usize LiveEntityCount(const SimWorld& world) noexcept {
    const auto* storage = world.Registry().storage<entt::entity>();
    return storage ? storage->free_list() : 0u;
}

Str FormatSingleEntityJson(const SimWorld& world, entt::entity e, const SchemaDesc& transform_schema) {
    const auto dyn_ids = world.DynamicStorage().ComponentIds();
    json::Writer writer;
    writer.BeginObject().Key("id").value(static_cast<u64>(entt::to_integral(e)));
    AppendParentFields(writer, world, e);
    writer.Key("components").BeginObject();
    if (const auto* tx = world.Registry().try_get<Transform>(e)) {
        writer.Key(kTransformName).RawJson(ReflectionCatalog::SerializeJson(transform_schema, tx));
    }
    for (const StrID id : dyn_ids) {
        if (!world.DynamicStorage().Has(id, e)) continue;
        const SchemaDesc* schema = world.DynamicStorage().FindSchema(id);
        const void* ptr = world.DynamicStorage().get(id, e);
        if (!schema || !ptr) continue;
        writer.Key(schema->name).RawJson(ReflectionCatalog::SerializeJson(*schema, ptr));
    }
    writer.EndObject().EndObject();
    return writer.Take();
}

openbof_editor_status_t ApplyComponentJson(SimWorld& world, const SchemaDesc& transform_schema, u64 entity_id,
                                           StrView component_name, StrView component_json) {
    const auto e = static_cast<entt::entity>(entity_id);
    if (!world.Registry().valid(e)) return OPENBOF_EDITOR_STATUS_NOT_FOUND;
    if (component_name.empty() || component_json.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    const simdjson::padded_string padded{component_json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS || !root.is_object()) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }

    bool has_tx = false;
    Transform staged_tx{};
    std::vector<StagedDynamicEdit> staged_dyn;
    const Str minified = simdjson::minify(root);
    if (!StageComponentEdit(world, e, transform_schema, component_name, minified, has_tx, staged_tx, staged_dyn)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    if (has_tx) {
        world.Registry().emplace_or_replace<Transform>(e, staged_tx);
    }
    for (const auto& edit : staged_dyn) {
        (void)world.DynamicStorage().emplace(edit.type_id, e, std::span<const std::byte>{edit.bytes});
    }
    return OPENBOF_EDITOR_STATUS_OK;
}

} // namespace openbof::detail::editor

extern "C" {

openbof_editor_status_t openbof_editor_list_entities_json(const openbof_editor_host_t* host, char* out_buf, usize cap,
                                                          usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const Str json = FormatEntityListJson(host->world);
        return WriteStringOut(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_get_entity_json(const openbof_editor_host_t* host, u64 entity_id, char* out_buf,
                                                       usize cap, usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        if (!host->world.Registry().valid(e)) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        const Str json = FormatSingleEntityJson(host->world, e, host->transform_schema);
        return WriteStringOut(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_set_entity_json(openbof_editor_host_t* host, u64 entity_id, const char* json) {
    if (!host || !json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        return ApplyEntityJson(host->world, e, host->transform_schema, StrView{json})
                   ? OPENBOF_EDITOR_STATUS_OK
                   : OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    });
}

} // extern "C"
