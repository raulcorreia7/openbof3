#include <engine/core/json/json.hpp>
#include <engine/core/log/log.hpp>

#include "internal.hpp"

#include <array>
#include <cmath>
#include <map>
#include <simdjson.h>
#include <string>
#include <utility>

using namespace core;
using openbof::detail::editor::Guard;
using openbof::detail::editor::MergeJsonObjectPatch;
using openbof::detail::editor::WriteStringOut;

namespace {

constexpr f64 kRadToDeg = 57.29577951308232;
constexpr f64 kDegToRad = 0.017453292519943295;

struct DomainDefault {
    StrView name;
    StrView json;
};

constexpr std::array<DomainDefault, 12> kDefaultDomains{{
    {"party", R"({"leader":"","members":[]})"},
    {"battle",
     R"({"active":false,"encounter_id":0,"tier":"Normal","turn":0,"phase":"idle","spell_crit_pct":10,"boss_ai_id":0})"},
    {"inventory", R"({"currency":0,"items":[],"equipment":[]})"},
    {"scaling",
     R"({"enabled":true,"formula":"balanced","overdrive_boost":false,"enemy_pack_scaling":"off","boss_scaling_mode":"tiered_bosses","dragon_trial":0})"},
    {"atmosphere",
     R"({"area_atmospheres":false,"preset":"neutral","ambient":[1.0,1.0,1.0],"fog_density":0.0,"bloom":0.0,"time_of_day":12.0})"},
    {"flags", R"({"story":{},"events":{},"switches":{}})"},
    {"dialogue", R"({"open":false,"speaker":"","text":"","choices":[],"speed":1,"locale":"en"})"},
    {"shop", R"({"open":false,"title":"","rate_pct":100,"offers":[]})"},
    {"encounters", R"({"encounter_id":0,"rate_pct":100,"tier":"Normal","pool":[],"safe_zone":false})"},
    {"camera", R"({"target":[99.5,0.0,13.0],"yaw_deg":0.0,"distance":12.0,"fov_deg":45.0,"shake":0.0})"},
    {"audio", R"({"master":1.0,"music":1.0,"sfx":1.0,"mono":false,"bgm_id":0})"},
    {"locale", R"({"code":"en","font_mode":"pixel","fallback_font":"Inter","revision":0,"strings":{}})"},
}};

[[nodiscard]] Str SerializeMergedObject(const std::map<std::string, std::string, std::less<>>& fields) {
    Str out;
    out.push_back('{');
    bool first = true;
    for (const auto& [k, v] : fields) {
        if (!first) out.push_back(',');
        first = false;
        json::Writer kw;
        kw.value(StrView{k});
        out += kw.Take();
        out.push_back(':');
        out += v;
    }
    out.push_back('}');
    return out;
}

[[nodiscard]] openbof_editor_status_t MergeObjects(simdjson::dom::object base_obj, simdjson::dom::object patch_obj,
                                                   Str& out_merged) {
    std::map<std::string, std::string, std::less<>> fields;
    for (auto entry : base_obj) {
        fields.insert_or_assign(std::string{entry.key}, std::string{simdjson::minify(entry.value)});
    }
    for (auto entry : patch_obj) {
        const std::string key{entry.key};
        if (entry.value.is_null()) {
            fields.erase(key);
            continue;
        }
        if (entry.value.is_object()) {
            const auto existing = fields.find(key);
            if (existing != fields.end()) {
                Str nested_merged;
                if (MergeJsonObjectPatch(existing->second, simdjson::minify(entry.value), nested_merged) ==
                    OPENBOF_EDITOR_STATUS_OK) {
                    fields.insert_or_assign(key, std::move(nested_merged));
                    continue;
                }
            }
        }
        fields.insert_or_assign(key, std::string{simdjson::minify(entry.value)});
    }
    out_merged = SerializeMergedObject(fields);
    return OPENBOF_EDITOR_STATUS_OK;
}

void RecordPatchedKeys(openbof_editor_host& host, StrView domain, StrView patch_json) {
    const simdjson::padded_string patch_pad{patch_json};
    simdjson::dom::parser parser;
    simdjson::dom::element el;
    if (parser.parse(patch_pad).get(el) != simdjson::SUCCESS || !el.is_object()) return;
    auto& keys = host.patched_domain_keys[std::string{domain}];
    for (auto entry : el.get_object().value()) {
        if (entry.value.is_null()) {
            keys.erase(std::string{entry.key});
        } else {
            keys.insert(std::string{entry.key});
        }
    }
}

[[nodiscard]] bool IsKeyPatched(const openbof_editor_host& host, StrView domain, StrView key) noexcept {
    const auto dit = host.patched_domain_keys.find(domain);
    if (dit == host.patched_domain_keys.end()) return false;
    return dit->second.contains(key);
}

constexpr usize kVec2Len = 2u;
constexpr usize kVec3Len = 3u;
constexpr usize kRgbaLen = 4u;
constexpr usize kAlphaIndex = 3u;

void ApplyCameraPatch(sim::SceneCamera& cam, simdjson::dom::object obj) {
    simdjson::dom::array arr;
    if (obj["target"].get_array().get(arr) == simdjson::SUCCESS && arr.size() >= kVec2Len) {
        double v0 = 0.0;
        double v1 = 0.0;
        double v2 = 0.0;
        if (arr.at(0u).get_double().get(v0) == simdjson::SUCCESS &&
            arr.at(1u).get_double().get(v1) == simdjson::SUCCESS) {
            if (arr.size() >= kVec3Len && arr.at(2u).get_double().get(v2) == simdjson::SUCCESS) {
                cam.target = {static_cast<f32>(v0), static_cast<f32>(v1), static_cast<f32>(v2)};
            } else {
                cam.target.x = static_cast<f32>(v0);
                cam.target.z = static_cast<f32>(v1);
            }
            cam.active = true;
        }
    }
    double yaw_deg = 0.0;
    if (obj["yaw_deg"].get_double().get(yaw_deg) == simdjson::SUCCESS && std::isfinite(yaw_deg)) {
        cam.angles.z = static_cast<f32>(yaw_deg * kDegToRad);
        cam.active = true;
    }
    double dist = 0.0;
    if (obj["distance"].get_double().get(dist) == simdjson::SUCCESS && std::isfinite(dist) && dist > 0.0) {
        cam.distance = static_cast<f32>(dist);
        cam.active = true;
    }
}

void ApplyAtmospherePatch(sim::SceneEnvironment& env, simdjson::dom::object obj) {
    double tod = 0.0;
    if (obj["time_of_day"].get_double().get(tod) == simdjson::SUCCESS && std::isfinite(tod)) {
        env.time_of_day = static_cast<f32>(tod);
    }
    simdjson::dom::array arr;
    if (obj["ambient"].get_array().get(arr) == simdjson::SUCCESS && arr.size() >= kVec3Len) {
        double r = 1.0;
        double g = 1.0;
        double b = 1.0;
        double a = 1.0;
        if (arr.at(0u).get_double().get(r) == simdjson::SUCCESS &&
            arr.at(1u).get_double().get(g) == simdjson::SUCCESS &&
            arr.at(2u).get_double().get(b) == simdjson::SUCCESS) {
            if (arr.size() >= kRgbaLen) {
                double alpha = 1.0;
                if (arr.at(kAlphaIndex).get_double().get(alpha) == simdjson::SUCCESS) a = alpha;
            }
            env.ambient_color = {static_cast<f32>(r), static_cast<f32>(g), static_cast<f32>(b), static_cast<f32>(a)};
        }
    }
}

void ApplyDomainPatchToBridge(openbof_editor_host& host, StrView domain, StrView patch_json) {
    if (domain != "camera" && domain != "atmosphere") return;
    const simdjson::padded_string patch_pad{patch_json};
    simdjson::dom::parser parser;
    simdjson::dom::element el;
    if (parser.parse(patch_pad).get(el) != simdjson::SUCCESS || !el.is_object()) return;
    if (domain == "camera") {
        ApplyCameraPatch(host.bridge.frame.camera, el.get_object().value());
    } else {
        ApplyAtmospherePatch(host.bridge.frame.environment, el.get_object().value());
    }
}

void MergeBridgePatch(openbof_editor_host& host, StrView domain, StrView patch_json) {
    const auto it = host.state_domains.find(domain);
    if (it == host.state_domains.end()) return;
    Str merged;
    if (MergeJsonObjectPatch(it->second, patch_json, merged) == OPENBOF_EDITOR_STATUS_OK) {
        it->second = std::move(merged);
    }
}

} // namespace

namespace openbof::detail::editor {

void InitDefaultStateDomains(openbof_editor_host& host) {
    host.state_domains.clear();
    host.patched_domain_keys.clear();
    for (const auto& d : kDefaultDomains) {
        host.state_domains.insert_or_assign(std::string{d.name}, std::string{d.json});
    }
}

void SyncLiveStateDomainsFromBridge(openbof_editor_host& host) {
    const auto& frame = host.bridge.frame;
    if (frame.camera.active) {
        json::Writer w;
        bool wrote = false;
        w.BeginObject();
        if (!IsKeyPatched(host, "camera", "target")) {
            w.Key("target")
                .BeginArray()
                .value(static_cast<f64>(frame.camera.target.x))
                .value(static_cast<f64>(frame.camera.target.y))
                .value(static_cast<f64>(frame.camera.target.z))
                .EndArray();
            wrote = true;
        }
        if (!IsKeyPatched(host, "camera", "yaw_deg")) {
            w.Key("yaw_deg").value(static_cast<f64>(frame.camera.angles.z) * kRadToDeg);
            wrote = true;
        }
        if (!IsKeyPatched(host, "camera", "distance")) {
            w.Key("distance").value(static_cast<f64>(frame.camera.distance));
            wrote = true;
        }
        w.EndObject();
        if (wrote) MergeBridgePatch(host, "camera", w.Take());
    }

    {
        json::Writer w;
        bool wrote = false;
        w.BeginObject();
        if (!IsKeyPatched(host, "atmosphere", "time_of_day")) {
            w.Key("time_of_day").value(static_cast<f64>(frame.environment.time_of_day));
            wrote = true;
        }
        if (!IsKeyPatched(host, "atmosphere", "ambient")) {
            w.Key("ambient")
                .BeginArray()
                .value(static_cast<f64>(frame.environment.ambient_color.x))
                .value(static_cast<f64>(frame.environment.ambient_color.y))
                .value(static_cast<f64>(frame.environment.ambient_color.z))
                .EndArray();
            wrote = true;
        }
        w.EndObject();
        if (wrote) MergeBridgePatch(host, "atmosphere", w.Take());
    }

    {
        json::Writer hud;
        hud.BeginObject()
            .Key("location")
            .value(StrView{frame.location})
            .Key("active_mode")
            .value(StrView{frame.active_mode})
            .Key("banner")
            .value(StrView{frame.status_banner})
            .Key("counters")
            .BeginObject();
        for (const auto& [k, v] : frame.counters) {
            hud.Key(StrView{k}).value(static_cast<u64>(v));
        }
        hud.EndObject().EndObject();
        host.state_domains.insert_or_assign("hud", hud.Take());
    }
}

openbof_editor_status_t MergeJsonObjectPatch(StrView base_json, StrView patch_json, Str& out_merged) {
    const simdjson::padded_string base_pad{base_json};
    const simdjson::padded_string patch_pad{patch_json};
    simdjson::dom::parser base_parser;
    simdjson::dom::parser patch_parser;
    simdjson::dom::element base_el;
    simdjson::dom::element patch_el;
    if (base_parser.parse(base_pad).get(base_el) != simdjson::SUCCESS || !base_el.is_object()) {
        return OPENBOF_EDITOR_STATUS_INTERNAL_ERROR;
    }
    if (patch_parser.parse(patch_pad).get(patch_el) != simdjson::SUCCESS || !patch_el.is_object()) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return MergeObjects(base_el.get_object().value(), patch_el.get_object().value(), out_merged);
}

} // namespace openbof::detail::editor

extern "C" {

openbof_editor_status_t openbof_editor_get_state_json(const openbof_editor_host_t* host, const char* domain,
                                                      char* out_buf, usize cap, usize* out_written) {
    if (!host || !domain || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    const StrView name{domain};
    if (name.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] {
        Str module_json;
        if (host->game_host.IsLoaded() && host->game_host.QueryDomainJson(name, module_json) && !module_json.empty()) {
            return WriteStringOut(module_json, out_buf, cap, out_written);
        }
        const auto it = host->state_domains.find(name);
        if (it == host->state_domains.end()) return OPENBOF_EDITOR_STATUS_NOT_FOUND;
        return WriteStringOut(it->second, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_set_state_json(openbof_editor_host_t* host, const char* domain,
                                                      const char* patch_json) {
    if (!host || !domain || !patch_json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView name{domain};
    const StrView patch{patch_json};
    if (name.empty() || patch.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return Guard([&] {
        const auto it = host->state_domains.find(name);
        if (it == host->state_domains.end()) return OPENBOF_EDITOR_STATUS_NOT_FOUND;
        Str merged;
        const auto st = MergeJsonObjectPatch(it->second, patch, merged);
        if (st != OPENBOF_EDITOR_STATUS_OK) return st;
        it->second = std::move(merged);
        RecordPatchedKeys(*host, name, patch);
        ApplyDomainPatchToBridge(*host, name, patch);
        host->console.AppendLine(Str{"patched domain "} + Str{name}, LogLevel::Info, "state");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

} // extern "C"
