#include <engine/base/log.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

using namespace core;
using openbof::editor_detail::apply_component_json;
using openbof::editor_detail::guard;
using openbof::editor_detail::json_escape;
using openbof::editor_detail::SubsystemSlot;
using openbof::editor_detail::write_string_out;

namespace {

[[nodiscard]] bool is_safe_asset_path(StrView path) noexcept {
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

[[nodiscard]] Str format_subsystems_json(const std::vector<SubsystemSlot>& slots) {
    std::ostringstream oss;
    oss << '[';
    for (usize i = 0u; i < slots.size(); ++i) {
        if (i > 0u) oss << ',';
        const auto& slot = slots[i];
        oss << R"({"kind":")" << json_escape(slot.kind) << R"(","active":")" << json_escape(slot.active)
            << R"(","available":[)";
        for (usize j = 0u; j < slot.available.size(); ++j) {
            if (j > 0u) oss << ',';
            oss << '"' << json_escape(slot.available[j]) << '"';
        }
        oss << "]}";
    }
    oss << ']';
    return oss.str();
}

} // namespace

namespace openbof::editor_detail {

void init_default_subsystems(openbof_editor_host& host) {
    host.subsystems = {
        SubsystemSlot{"renderer", "software", {"software", "sdl_gpu", "null"}},
        SubsystemSlot{"audio", "null", {"miniaudio", "null"}},
        SubsystemSlot{"ui", "document", {"document", "null"}},
        SubsystemSlot{"input", "null", {"sdl3", "null"}},
        SubsystemSlot{"physics", "box3d", {"box3d", "null"}},
    };
}

} // namespace openbof::editor_detail

extern "C" {

openbof_editor_status_t openbof_editor_set_component_json(openbof_editor_host_t* host, u64 entity_id,
                                                          const char* component_name, const char* component_json) {
    if (!host || !component_name || !component_json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView name{component_name};
    const StrView payload{component_json};
    if (name.empty() || payload.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return guard([&] {
        const auto status = apply_component_json(host->world, host->transform_schema, entity_id, name, payload);
        if (status == OPENBOF_EDITOR_STATUS_OK) {
            host->console.append_line(Str{"patched component "} + Str{name} + " on entity " + std::to_string(entity_id),
                                      LogLevel::Info, "editor");
        }
        return status;
    });
}

openbof_editor_status_t openbof_editor_reload_asset(openbof_editor_host_t* host, const char* logical_path) {
    if (!host || !logical_path) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView path{logical_path};
    if (!is_safe_asset_path(path)) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return guard([&] {
        const usize reloaded = (path == "*") ? host->assets.invalidate_all() : host->assets.invalidate_path(path);
        ++host->asset_reloads;
        host->last_reloaded_asset = Str{path};
        const Str detail = Str{path} + " (resident=" + std::to_string(reloaded) + ")";
        host->inspector.record_reload_event("assets", true, detail);
        host->console.append_line(Str{"reload asset: "} + detail, LogLevel::Info, "reload");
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

    return guard([&] {
        ++host->feedback_cue_count;
        host->last_feedback_cue = {Str{name}, intensity, duration_ms, host->feedback_cue_count};
        std::ostringstream oss;
        oss << "feedback cue: " << name << " intensity=" << intensity << " duration=" << duration_ms << "ms";
        host->console.append_line(oss.str(), LogLevel::Info, "feedback");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

openbof_editor_status_t openbof_editor_list_subsystems(const openbof_editor_host_t* host, char* out_buf, usize cap,
                                                       usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const Str json = format_subsystems_json(host->subsystems);
        return write_string_out(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_select_subsystem(openbof_editor_host_t* host, const char* kind,
                                                        const char* backend_name) {
    if (!host || !kind || !backend_name) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const StrView kind_view{kind};
    const StrView backend_view{backend_name};
    if (kind_view.empty() || backend_view.empty()) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;

    return guard([&] {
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
        host->console.append_line(Str{"subsystem "} + Str{kind_view} + " -> " + Str{backend_view}, LogLevel::Info,
                                  "editor");
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

} // extern "C"
