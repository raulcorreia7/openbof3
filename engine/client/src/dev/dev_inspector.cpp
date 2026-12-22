#include <engine/base/memory_context.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/sim/reflection.hpp>

#include "dev_inspector_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace client {

namespace detail {

Str format_bytes(usize bytes) {
    char buf[64]{};
    constexpr f64 kKiB = 1024.0;
    constexpr f64 kMiB = kKiB * 1024.0;
    const f64 val = static_cast<f64>(bytes);
    if (val >= kMiB) {
        std::snprintf(buf, sizeof(buf), "%.2f MiB", val / kMiB);
    } else if (val >= kKiB) {
        std::snprintf(buf, sizeof(buf), "%.1f KiB", val / kKiB);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return Str{buf};
}

} // namespace detail

namespace {

[[nodiscard]] bool iequals(StrView a, StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (usize i = 0u; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

[[nodiscard]] Str format_entity_components(const sim::SimWorld& world, entt::entity entity) {
    Str out;
    const auto& storage = world.dynamic_storage();
    const auto ids = storage.component_ids();
    for (const core::StrID id : ids) {
        if (!storage.has(id, entity)) continue;
        const auto* schema = storage.schema(id);
        const void* ptr = storage.get(id, entity);
        if (!schema || !ptr) continue;
        if (!out.empty()) out += " | ";
        out += schema->name.empty() ? Str{"<anon>"} : schema->name;
        out += '=';
        out += sim::ReflectionCatalog::serialize_json(*schema, ptr);
    }
    if (out.empty()) out = "(no dynamic components)";
    return out;
}

} // namespace

StrView dev_inspector_tab_name(DevInspectorTab tab) noexcept {
    switch (tab) {
    case DevInspectorTab::Off:
        return "off";
    case DevInspectorTab::Summary:
        return "summary";
    case DevInspectorTab::Frame:
        return "frame";
    case DevInspectorTab::Memory:
        return "memory";
    case DevInspectorTab::Entities:
        return "entities";
    case DevInspectorTab::Reload:
        return "reload";
    }
    return "off";
}

Opt<DevInspectorTab> parse_dev_inspector_tab(StrView name) noexcept {
    if (iequals(name, "off")) return DevInspectorTab::Off;
    if (iequals(name, "summary")) return DevInspectorTab::Summary;
    if (iequals(name, "frame")) return DevInspectorTab::Frame;
    if (iequals(name, "memory") || iequals(name, "mem")) return DevInspectorTab::Memory;
    if (iequals(name, "entities") || iequals(name, "ecs")) return DevInspectorTab::Entities;
    if (iequals(name, "reload") || iequals(name, "hotreload")) return DevInspectorTab::Reload;
    return std::nullopt;
}

void DevInspector::cycle_tab() noexcept {
    const u8 next = static_cast<u8>((static_cast<u8>(tab_) + 1u) % 6u);
    tab_ = static_cast<DevInspectorTab>(next);
}

void DevInspector::record_frame(f64 frame_ms, u32 sim_ticks, usize quads, usize tris, usize labels,
                                usize images) noexcept {
    const f64 clamped = (std::isfinite(frame_ms) && frame_ms >= 0.0) ? frame_ms : 0.0;
    frames_[frame_head_] = FrameSample{clamped, sim_ticks, quads, tris, labels, images};
    frame_head_ = (frame_head_ + 1u) % kFrameHistoryCapacity;
    if (frame_count_ < kFrameHistoryCapacity) ++frame_count_;
}

void DevInspector::record_reload_event(StrView channel, bool ok, StrView detail) {
    ++event_sequence_;
    events_[event_head_] = DevReloadEvent{Str(channel), event_sequence_, ok, Str(detail)};
    event_head_ = (event_head_ + 1u) % kReloadEventCapacity;
    if (event_count_ < kReloadEventCapacity) ++event_count_;
}

DevFrameStats DevInspector::frame_stats() const noexcept {
    DevFrameStats stats{};
    stats.sample_count = frame_count_;
    if (frame_count_ == 0u) return stats;

    const usize latest_idx = (frame_head_ + kFrameHistoryCapacity - 1u) % kFrameHistoryCapacity;
    const FrameSample& latest = frames_[latest_idx];
    stats.last_ms = latest.frame_ms;
    stats.fps = latest.frame_ms > 0.0 ? (1000.0 / latest.frame_ms) : 0.0;
    stats.sim_ticks = latest.sim_ticks;
    stats.quads = latest.quads;
    stats.tris = latest.tris;
    stats.labels = latest.labels;
    stats.images = latest.images;

    std::array<f64, kFrameHistoryCapacity> sorted{};
    f64 sum = 0.0;
    for (usize i = 0u; i < frame_count_; ++i) {
        const f64 ms = frames_[i].frame_ms;
        sorted[i] = ms;
        sum += ms;
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<isize>(frame_count_));
    stats.avg_ms = sum / static_cast<f64>(frame_count_);
    stats.min_ms = sorted[0];
    stats.max_ms = sorted[frame_count_ - 1u];
    const usize p95_idx = std::min(frame_count_ - 1u, (frame_count_ * 95u) / 100u);
    stats.p95_ms = sorted[p95_idx];
    return stats;
}

std::vector<DevReloadEvent> DevInspector::reload_events() const {
    std::vector<DevReloadEvent> out;
    out.reserve(event_count_);
    for (usize i = 0u; i < event_count_; ++i) {
        const usize idx = (event_head_ + kReloadEventCapacity - 1u - i) % kReloadEventCapacity;
        out.push_back(events_[idx]);
    }
    return out;
}

Str DevInspector::format_memory_summary(const DevInspectorSnapshot& snapshot) {
    using detail::format_bytes;
    Str out;
    if (snapshot.world) {
        const core::MemoryTelemetry mem = snapshot.world->memory().telemetry();
        out += "frame=" + format_bytes(mem.frame_used) + "/" + format_bytes(mem.frame_committed) +
               " (hw=" + format_bytes(mem.frame_high_water) + ")";
        out += " scene_gen=" + std::to_string(mem.scene_generation) + " " + format_bytes(mem.scene_used) + "/" +
               format_bytes(mem.scene_committed);
        out += " tlsf=" + format_bytes(mem.tlsf_used) + "/" + format_bytes(mem.tlsf_capacity) +
               " blocks=" + std::to_string(mem.tlsf_live_blocks);
    }
    if (snapshot.assets) {
        if (!out.empty()) out += " ";
        out += "assets=" + std::to_string(snapshot.assets->resident_count()) +
               " disp=" + std::to_string(snapshot.assets->dispatch_count()) +
               " inv=" + std::to_string(snapshot.assets->invalidation_count());
    }
    return out.empty() ? Str{"no memory telemetry"} : out;
}

Str DevInspector::format_entities_summary(const DevInspectorSnapshot& snapshot, usize limit) {
    if (!snapshot.world) return "no world attached";
    const auto& world = *snapshot.world;
    const auto* storage = world.registry().storage<entt::entity>();
    const usize live = storage ? storage->free_list() : 0u;
    const auto schemas = world.reflection().all_schemas();
    const auto dyn_ids = world.dynamic_storage().component_ids();

    Str out = "entities=" + std::to_string(live) + " schemas=" + std::to_string(schemas.size()) +
              " dyn_pools=" + std::to_string(dyn_ids.size());
    const usize shown = std::min(schemas.size(), limit);
    for (usize i = 0u; i < shown; ++i) {
        if (schemas[i] && !schemas[i]->name.empty()) {
            out += (i == 0u ? " [" : ", ");
            out += schemas[i]->name;
        }
    }
    if (shown > 0u) out += "]";
    return out;
}

Str DevInspector::format_entity_detail(const DevInspectorSnapshot& snapshot, u32 entity_index) {
    if (!snapshot.world) return "no world attached";
    const auto& world = *snapshot.world;
    const auto ent = static_cast<entt::entity>(entity_index);
    if (!world.registry().valid(ent)) {
        return "entity #" + std::to_string(entity_index) + " invalid";
    }
    return "entity #" + std::to_string(entity_index) + ": " + format_entity_components(world, ent);
}

Str DevInspector::format_reload_summary(const DevInspectorSnapshot& snapshot) {
    Str out = "game=" + std::to_string(snapshot.game_reloads) + " (gen=" + std::to_string(snapshot.game_generation) +
              ") mods=" + std::to_string(snapshot.mod_reloads) + " assets=" + std::to_string(snapshot.asset_reloads) +
              " shaders=" + std::to_string(snapshot.shader_reloads);
    if (!snapshot.last_shader_error.empty()) {
        out += " shader_err=" + Str(snapshot.last_shader_error);
    }
    return out;
}

} // namespace client
