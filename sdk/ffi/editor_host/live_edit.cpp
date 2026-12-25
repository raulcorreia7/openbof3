#include <engine/core/json/json.hpp>
#include <engine/core/log/log.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

using namespace core;
using openbof::detail::editor::ApplyComponentJson;
using openbof::detail::editor::Guard;
using openbof::detail::editor::SubsystemSlot;
using openbof::detail::editor::WriteStringOut;

namespace {

[[nodiscard]] bool IsSafeAssetPath(StrView path) noexcept {
    if (path.empty()) return false;
    if (path == "*") return true;
    if (path.find('\\') != StrView::npos) return false;
    if (path.front() == '/') return false;
    usize start = 0u;
    while (start <= path.size()) {
        const usize slash = path.find('/', start);
        const StrView seg = slash == StrView::npos ? path.substr(start) : path.substr(start, slash - start);
        if (seg == "..") return false;
        if (slash == StrView::npos) break;
        start = slash + 1u;
    }
    return true;
}

[[nodiscard]] Str FormatSubsystemsJson(const std::vector<SubsystemSlot>& slots) {
    json::Writer writer;
    writer.BeginArray();
    for (const auto& slot : slots) {
        writer.BeginObject().Key("kind").value(slot.kind).Key("active").value(slot.active).Key("available");
        writer.BeginArray();
        for (const auto& backend : slot.available) {
            writer.value(backend);
        }
        writer.EndArray().EndObject();
    }
    writer.EndArray();
    return writer.Take();
}

} // namespace

namespace openbof::detail::editor {

void InitDefaultSubsystems(openbof_editor_host& host) {
    host.subsystems = {
        SubsystemSlot{"renderer", "software", {"software", "sdl_gpu", "null"}},
        SubsystemSlot{"audio", "null", {"miniaudio", "null"}},
        SubsystemSlot{"ui", "document", {"document", "null"}},
        SubsystemSlot{"input", "null", {"sdl3", "null"}},
        SubsystemSlot{"physics", "box3d", {"box3d", "null"}},
    };
}

} // namespace openbof::detail::editor

extern "C" {

openbof_editor_status_t openbof_editor_set_component_json(openbof_editor_host_t* host, u64 entity_id,
                                                          const char* component_name, const char* component_json) {
    if (!host || !component_name || !component_json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView name{component_name};
    const StrView payload{component_json};
    if (name.empty() || payload.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return Guard([&] {
        const auto status = ApplyComponentJson(host->world, host->transform_schema, entity_id, name, payload);
        if (status == OPENBOF_EDITOR_STATUS_OK) {
            host->console.AppendLine(Str{"patched component "} + Str{name} + " on entity " + std::to_string(entity_id),
                                     LogLevel::Info, "editor");
        }
        return status;
    });
}

openbof_editor_status_t openbof_editor_reload_asset(openbof_editor_host_t* host, const char* logical_path) {
    if (!host || !logical_path) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView path{logical_path};
    if (!IsSafeAssetPath(path)) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return Guard([&] {
        const usize reloaded = (path == "*") ? host->assets.InvalidateAll() : host->assets.InvalidatePath(path);
        ++host->asset_reloads;
        host->last_reloaded_asset = Str{path};
        const Str detail = Str{path} + " (resident=" + std::to_string(reloaded) + ")";
        host->inspector.RecordReloadEvent("assets", true, detail);
        host->console.AppendLine(Str{"reload asset: "} + detail, LogLevel::Info, "reload");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

openbof_editor_status_t openbof_editor_trigger_feedback_cue(openbof_editor_host_t* host, const char* cue_name,
                                                            f32 intensity, u32 duration_ms) {
    if (!host || !cue_name) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView name{cue_name};
    if (name.empty() || !std::isfinite(intensity) || intensity < 0.0f || intensity > 1.0f) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }

    return Guard([&] {
        ++host->feedback_cue_count;
        host->last_feedback_cue = {Str{name}, intensity, duration_ms, host->feedback_cue_count};
        std::ostringstream oss;
        oss << "feedback cue: " << name << " intensity=" << intensity << " duration=" << duration_ms << "ms";
        host->console.AppendLine(oss.str(), LogLevel::Info, "feedback");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

openbof_editor_status_t openbof_editor_list_subsystems(const openbof_editor_host_t* host, char* out_buf, usize cap,
                                                       usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const Str json = FormatSubsystemsJson(host->subsystems);
        return WriteStringOut(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_select_subsystem(openbof_editor_host_t* host, const char* kind,
                                                        const char* backend_name) {
    if (!host || !kind || !backend_name) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView kind_view{kind};
    const StrView backend_view{backend_name};
    if (kind_view.empty() || backend_view.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return Guard([&] {
        auto it = std::ranges::find_if(host->subsystems,
                                       [kind_view](const SubsystemSlot& slot) { return slot.kind == kind_view; });
        if (it == host->subsystems.end()) {
            return OPENBOF_EDITOR_STATUS_NOT_FOUND;
        }
        const bool supported = std::ranges::find(it->available, backend_view) != it->available.end();
        if (!supported) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        it->active = Str{backend_view};
        host->console.AppendLine(Str{"subsystem "} + Str{kind_view} + " -> " + Str{backend_view}, LogLevel::Info,
                                 "editor");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

} // extern "C"
