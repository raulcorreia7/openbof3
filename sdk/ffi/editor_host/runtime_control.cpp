#include <engine/core/json/json.hpp>
#include <engine/core/log/log.hpp>
#include <engine/sim/components.hpp>

#include "internal.hpp"

#include <cmath>
#include <simdjson.h>
#include <string>

using namespace core;
using openbof::detail::editor::Guard;
using openbof::detail::editor::kMaxTimeScale;
using openbof::detail::editor::kMinTimeScale;
using openbof::detail::editor::MergeJsonObjectPatch;
using openbof::detail::editor::SpawnEntityFromPrefab;
using openbof::detail::editor::WriteStringOut;
using sim::Parent;
using sim::Transform;

namespace {

[[nodiscard]] Str FormatScriptOk(StrView mod_id, StrView output) {
    json::Writer w;
    w.BeginObject().Key("ok").value(true).Key("mod").value(mod_id).Key("output").value(output).EndObject();
    return w.Take();
}

[[nodiscard]] Str FormatScriptErr(StrView stage, const sim::LuauError& err) {
    json::Writer w;
    w.BeginObject().Key("ok").value(false).Key("stage").value(stage).Key("error").value(err.message).EndObject();
    return w.Take();
}

void ApplyOptionalScenePatch(openbof_editor_host& host, simdjson::dom::element root, const char* key,
                             const char* domain) {
    simdjson::dom::element val;
    if (root[key].get(val) != simdjson::SUCCESS || !val.is_object()) return;
    const Str patch = simdjson::minify(val);
    const auto it = host.state_domains.find(domain);
    if (it == host.state_domains.end()) return;
    Str merged;
    if (MergeJsonObjectPatch(it->second, patch, merged) == OPENBOF_EDITOR_STATUS_OK) {
        it->second = std::move(merged);
    }
}

void SyncSceneDomainDefaults(openbof_editor_host& host, simdjson::dom::element root) {
    std::string_view area_id;
    i64 scene_id = -1;
    std::string_view mode_name;
    json::Writer cam_patch;
    bool has_cam = false;
    simdjson::dom::array spawn_arr;
    if (root["spawn"].get_array().get(spawn_arr) == simdjson::SUCCESS && spawn_arr.size() >= 2u) {
        cam_patch.BeginObject().Key("target").RawJson(simdjson::minify(spawn_arr)).EndObject();
        has_cam = true;
    }
    if (has_cam) {
        Str merged;
        if (auto it = host.state_domains.find("camera");
            it != host.state_domains.end() &&
            MergeJsonObjectPatch(it->second, cam_patch.Take(), merged) == OPENBOF_EDITOR_STATUS_OK) {
            it->second = std::move(merged);
        }
    }
    if (root["area_id"].get_string().get(area_id) == simdjson::SUCCESS) {
        host.bridge.frame.location = Str{area_id};
    }
    if (root["mode"].get_string().get(mode_name) == simdjson::SUCCESS) {
        host.bridge.frame.active_mode = Str{mode_name};
    }
    if (root["scene_id"].get_int64().get(scene_id) == simdjson::SUCCESS && scene_id >= 0) {
        host.console.AppendLine("scene_id -> " + std::to_string(scene_id), LogLevel::Info, "scene");
    }
}

} // namespace

namespace openbof::detail::editor {

openbof_editor_status_t SpawnEntityFromPrefab(openbof_editor_host& host, StrView prefab_json, u64& out_entity_id) {
    const StrView effective = prefab_json.empty() ? StrView{"{}"} : prefab_json;
    const simdjson::padded_string padded{effective};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS || !root.is_object()) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }

    const entt::entity e = host.world.Registry().create();
    const u64 eid = static_cast<u64>(entt::to_integral(e));
    host.world.Registry().emplace<Transform>(e, Transform{});

    std::string_view name;
    if (root["name"].get_string().get(name) == simdjson::SUCCESS && !name.empty()) {
        host.entity_names.insert_or_assign(eid, std::string{name});
    }

    u64 parent_id = 0u;
    if (root["parent"].get_uint64().get(parent_id) == simdjson::SUCCESS) {
        const auto parent_e = static_cast<entt::entity>(parent_id);
        if (!host.world.Registry().valid(parent_e) || parent_e == e) {
            host.entity_names.erase(eid);
            host.world.Registry().destroy(e);
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        u32 depth = 1u;
        if (const auto* pp = host.world.Registry().try_get<Parent>(parent_e)) depth = pp->depth + 1u;
        host.world.Registry().emplace<Parent>(e, Parent{parent_e, depth});
    }

    simdjson::dom::object components;
    if (root["components"].get_object().get(components) == simdjson::SUCCESS) {
        for (auto entry : components) {
            const Str comp_json = simdjson::minify(entry.value);
            const auto st = ApplyComponentJson(host.world, host.transform_schema, eid, entry.key, comp_json);
            if (st != OPENBOF_EDITOR_STATUS_OK) {
                host.entity_names.erase(eid);
                host.world.Registry().destroy(e);
                return st;
            }
        }
    }

    out_entity_id = eid;
    return OPENBOF_EDITOR_STATUS_OK;
}

} // namespace openbof::detail::editor

extern "C" {

openbof_editor_status_t openbof_editor_exec_script(openbof_editor_host_t* host, const char* luau_source, char* out_buf,
                                                   usize cap, usize* out_written) {
    if (!host || !luau_source || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    const StrView src{luau_source};
    if (src.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return Guard([&] {
        Str result;
        if (auto syn = sim::LuauHost::ValidateLuauSyntax(src); !syn) {
            result = FormatScriptErr("syntax", syn.error());
            host->console.AppendLine(Str{"luau syntax error: "} + syn.error().message, LogLevel::Warn, "luau");
        } else if (auto run = host->luau_host.EvalModChunk("editor", "editor_exec", src); !run) {
            result = FormatScriptErr("runtime", run.error());
            host->console.AppendLine(Str{"luau runtime error: "} + run.error().message, LogLevel::Warn, "luau");
        } else {
            result = FormatScriptOk("editor", "executed");
            host->console.AppendLine("luau script executed", LogLevel::Info, "luau");
        }
        host->last_script_result = result;
        return WriteStringOut(result, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_spawn_entity(openbof_editor_host_t* host, const char* prefab_json,
                                                    u64* out_entity_id) {
    if (!host || !out_entity_id) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    *out_entity_id = 0u;
    const StrView payload = prefab_json ? StrView{prefab_json} : StrView{"{}"};
    return Guard([&] {
        u64 eid = 0u;
        const auto st = SpawnEntityFromPrefab(*host, payload, eid);
        if (st == OPENBOF_EDITOR_STATUS_OK) {
            *out_entity_id = eid;
            host->console.AppendLine("spawned entity " + std::to_string(eid), LogLevel::Info, "editor");
        }
        return st;
    });
}

openbof_editor_status_t openbof_editor_destroy_entity(openbof_editor_host_t* host, u64 entity_id) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        if (!host->world.Registry().valid(e)) return OPENBOF_EDITOR_STATUS_NOT_FOUND;
        host->entity_names.erase(entity_id);
        host->world.Registry().destroy(e);
        host->console.AppendLine("destroyed entity " + std::to_string(entity_id), LogLevel::Info, "editor");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

openbof_editor_status_t openbof_editor_load_scene(openbof_editor_host_t* host, const char* scene_spec_json) {
    if (!host || !scene_spec_json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView spec{scene_spec_json};
    if (spec.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return Guard([&] {
        const simdjson::padded_string padded{spec};
        simdjson::dom::parser parser;
        simdjson::dom::element root;
        if (parser.parse(padded).get(root) != simdjson::SUCCESS || !root.is_object()) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        simdjson::dom::array entities;
        if (root["entities"].get_array().get(entities) == simdjson::SUCCESS) {
            for (simdjson::dom::element ent : entities) {
                if (!ent.is_object()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
                u64 eid = 0u;
                const auto st = SpawnEntityFromPrefab(*host, simdjson::minify(ent), eid);
                if (st != OPENBOF_EDITOR_STATUS_OK) return st;
            }
        }
        host->active_scene_json = simdjson::minify(root);
        SyncSceneDomainDefaults(*host, root);
        ApplyOptionalScenePatch(*host, root, "atmosphere", "atmosphere");
        ApplyOptionalScenePatch(*host, root, "battle", "battle");
        ApplyOptionalScenePatch(*host, root, "encounters", "encounters");
        host->game_host.RenderExtract(0.0);
        openbof::detail::editor::SyncLiveStateDomainsFromBridge(*host);
        host->console.AppendLine(Str{"loaded scene: "} + host->active_scene_json, LogLevel::Info, "scene");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

openbof_editor_status_t openbof_editor_set_time_scale(openbof_editor_host_t* host, f64 time_scale) {
    if (!host || !std::isfinite(time_scale) || time_scale < kMinTimeScale || time_scale > kMaxTimeScale) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    host->time_scale = time_scale;
    return OPENBOF_EDITOR_STATUS_OK;
}

} // extern "C"
