#include <engine/sim/components.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <simdjson.h>
#include <span>
#include <sstream>
#include <utility>
#include <vector>

using namespace core;
using core::literals::operator""_id;
using openbof::editor_detail::format_single_entity_json;
using openbof::editor_detail::guard;
using openbof::editor_detail::json_escape;
using openbof::editor_detail::live_entity_count;
using openbof::editor_detail::write_string_out;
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

[[nodiscard]] std::vector<entt::entity> sorted_live_entities(const SimWorld& world) {
    std::vector<entt::entity> out;
    const auto view = world.registry().view<entt::entity>();
    out.reserve(live_entity_count(world));
    for (const entt::entity e : view) {
        out.push_back(e);
    }
    std::ranges::sort(out, [](entt::entity a, entt::entity b) {
        return static_cast<u64>(entt::to_integral(a)) < static_cast<u64>(entt::to_integral(b));
    });
    return out;
}

void append_parent_fields(std::ostringstream& oss, const SimWorld& world, entt::entity e) {
    const auto* parent = world.registry().try_get<Parent>(e);
    if (!parent || parent->parent == entt::null) {
        oss << R"("parent":null,"depth":0)";
        return;
    }
    oss << "\"parent\":" << static_cast<u64>(entt::to_integral(parent->parent)) << ",\"depth\":" << parent->depth;
}

[[nodiscard]] Str format_entity_list_json(const SimWorld& world) {
    const auto entities = sorted_live_entities(world);
    const auto dyn_ids = world.dynamic_storage().component_ids();
    std::ostringstream oss;
    oss << '[';
    for (usize i = 0u; i < entities.size(); ++i) {
        const entt::entity e = entities[i];
        if (i > 0u) oss << ',';
        oss << "{\"id\":" << static_cast<u64>(entt::to_integral(e)) << ',';
        append_parent_fields(oss, world, e);
        oss << ",\"components\":[";
        usize comp_idx = 0u;
        if (world.registry().all_of<Transform>(e)) {
            oss << '"' << kTransformName << '"';
            ++comp_idx;
        }
        for (const StrID id : dyn_ids) {
            if (!world.dynamic_storage().has(id, e)) continue;
            const SchemaDesc* schema = world.dynamic_storage().schema(id);
            if (!schema) continue;
            if (comp_idx > 0u) oss << ',';
            oss << '"' << json_escape(schema->name) << '"';
            ++comp_idx;
        }
        oss << "]}";
    }
    oss << ']';
    return oss.str();
}

struct StagedDynamicEdit {
    StrID type_id{};
    std::vector<std::byte> bytes;
};

[[nodiscard]] bool stage_component_edit(const SimWorld& world, entt::entity e, const SchemaDesc& transform_schema,
                                        StrView name, StrView json_text, bool& has_tx, Transform& staged_tx,
                                        std::vector<StagedDynamicEdit>& staged_dyn) {
    if (name == kTransformName) {
        if (const auto* existing = world.registry().try_get<Transform>(e)) {
            staged_tx = *existing;
        } else {
            staged_tx = Transform{};
        }
        has_tx = true;
        return ReflectionCatalog::deserialize_json(transform_schema, json_text, &staged_tx);
    }

    const auto dyn_ids = world.dynamic_storage().component_ids();
    for (const StrID id : dyn_ids) {
        const SchemaDesc* schema = world.dynamic_storage().schema(id);
        if (!schema || schema->name != name) continue;
        std::vector<std::byte> buf(schema->size);
        if (const void* existing = world.dynamic_storage().get(id, e)) {
            std::memcpy(buf.data(), existing, schema->size);
        }
        if (!ReflectionCatalog::deserialize_json(*schema, json_text, buf.data())) {
            return false;
        }
        staged_dyn.push_back(StagedDynamicEdit{id, std::move(buf)});
        return true;
    }
    return false;
}

[[nodiscard]] bool apply_entity_json(SimWorld& world, entt::entity e, const SchemaDesc& transform_schema,
                                     StrView json) {
    if (!world.registry().valid(e) || json.empty()) return false;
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
        if (!stage_component_edit(world, e, transform_schema, entry.key, serialized, has_tx, staged_tx, staged_dyn)) {
            return false;
        }
    }

    if (has_tx) {
        world.registry().emplace_or_replace<Transform>(e, staged_tx);
    }
    for (const auto& edit : staged_dyn) {
        (void)world.dynamic_storage().emplace(edit.type_id, e, std::span<const std::byte>{edit.bytes});
    }
    return true;
}

} // namespace

namespace openbof::editor_detail {

Str json_escape(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

SchemaDesc make_transform_schema() {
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
    schema.layout_hash = sim::compute_schema_hash(schema);
    return schema;
}

usize live_entity_count(const SimWorld& world) noexcept {
    const auto* storage = world.registry().storage<entt::entity>();
    return storage ? storage->free_list() : 0u;
}

Str format_single_entity_json(const SimWorld& world, entt::entity e, const SchemaDesc& transform_schema) {
    const auto dyn_ids = world.dynamic_storage().component_ids();
    std::ostringstream oss;
    oss << "{\"id\":" << static_cast<u64>(entt::to_integral(e)) << ',';
    append_parent_fields(oss, world, e);
    oss << ",\"components\":{";
    usize comp_idx = 0u;
    if (const auto* tx = world.registry().try_get<Transform>(e)) {
        oss << '"' << kTransformName << "\":" << ReflectionCatalog::serialize_json(transform_schema, tx);
        ++comp_idx;
    }
    for (const StrID id : dyn_ids) {
        if (!world.dynamic_storage().has(id, e)) continue;
        const SchemaDesc* schema = world.dynamic_storage().schema(id);
        const void* ptr = world.dynamic_storage().get(id, e);
        if (!schema || !ptr) continue;
        if (comp_idx > 0u) oss << ',';
        oss << '"' << json_escape(schema->name) << "\":" << ReflectionCatalog::serialize_json(*schema, ptr);
        ++comp_idx;
    }
    oss << "}}";
    return oss.str();
}

openbof_editor_status_t apply_component_json(SimWorld& world, const SchemaDesc& transform_schema, u64 entity_id,
                                             StrView component_name, StrView component_json) {
    const auto e = static_cast<entt::entity>(entity_id);
    if (!world.registry().valid(e)) return OPENBOF_EDITOR_STATUS_NOT_FOUND;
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
    if (!stage_component_edit(world, e, transform_schema, component_name, minified, has_tx, staged_tx, staged_dyn)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    if (has_tx) {
        world.registry().emplace_or_replace<Transform>(e, staged_tx);
    }
    for (const auto& edit : staged_dyn) {
        (void)world.dynamic_storage().emplace(edit.type_id, e, std::span<const std::byte>{edit.bytes});
    }
    return OPENBOF_EDITOR_STATUS_OK;
}

} // namespace openbof::editor_detail

extern "C" {

openbof_editor_status_t openbof_editor_list_entities_json(const openbof_editor_host_t* host, char* out_buf, usize cap,
                                                          usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const Str json = format_entity_list_json(host->world);
        return write_string_out(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_get_entity_json(const openbof_editor_host_t* host, u64 entity_id, char* out_buf,
                                                       usize cap, usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        if (!host->world.registry().valid(e)) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        const Str json = format_single_entity_json(host->world, e, host->transform_schema);
        return write_string_out(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_set_entity_json(openbof_editor_host_t* host, u64 entity_id, const char* json) {
    if (!host || !json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        return apply_entity_json(host->world, e, host->transform_schema, StrView{json})
                   ? OPENBOF_EDITOR_STATUS_OK
                   : OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    });
}

} // extern "C"
