#include <engine/client/dev_inspector.hpp>
#include <engine/core/memory/memory_context.hpp>
#include <engine/sim/reflection.hpp>

#include "dev_inspector_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace client {} // namespace client

namespace client::detail {

Str FormatBytes(usize bytes) {
    constexpr usize kFormatBufferBytes = 64u;
    char buf[kFormatBufferBytes]{};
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

} // namespace client::detail

namespace client {

namespace {

[[nodiscard]] bool Iequals(StrView a, StrView b) noexcept {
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

[[nodiscard]] Str FormatEntityComponents(const sim::SimWorld& world, entt::entity entity) {
    Str out;
    const auto& storage = world.DynamicStorage();
    const auto ids = storage.ComponentIds();
    for (const core::StrID id : ids) {
        if (!storage.Has(id, entity)) continue;
        const auto* schema = storage.FindSchema(id);
        const void* ptr = storage.get(id, entity);
        if (!schema || !ptr) continue;
        if (!out.empty()) out += " | ";
        out += schema->name.empty() ? Str{"<anon>"} : schema->name;
        out += '=';
        out += sim::ReflectionCatalog::SerializeJson(*schema, ptr);
    }
    if (out.empty()) out = "(no dynamic components)";
    return out;
}

} // namespace

StrView DevInspectorTabName(DevInspectorTab tab) noexcept {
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

Opt<DevInspectorTab> ParseDevInspectorTab(StrView name) noexcept {
    if (Iequals(name, "off")) return DevInspectorTab::Off;
    if (Iequals(name, "summary")) return DevInspectorTab::Summary;
    if (Iequals(name, "frame")) return DevInspectorTab::Frame;
    if (Iequals(name, "memory") || Iequals(name, "mem")) return DevInspectorTab::Memory;
    if (Iequals(name, "entities") || Iequals(name, "ecs")) return DevInspectorTab::Entities;
    if (Iequals(name, "reload") || Iequals(name, "hotreload")) return DevInspectorTab::Reload;
    return std::nullopt;
}

void DevInspector::CycleTab() noexcept {
    const u8 next = static_cast<u8>((static_cast<u8>(m_tab) + 1u) % 6u);
    m_tab = static_cast<DevInspectorTab>(next);
}

void DevInspector::RecordFrame(f64 frame_ms, u32 sim_ticks, usize quads, usize tris, usize labels,
                               usize images) noexcept {
    const f64 clamped = (std::isfinite(frame_ms) && frame_ms >= 0.0) ? frame_ms : 0.0;
    m_frames[m_frame_head] = FrameSample{clamped, sim_ticks, quads, tris, labels, images};
    m_frame_head = (m_frame_head + 1u) % kFrameHistoryCapacity;
    if (m_frame_count < kFrameHistoryCapacity) ++m_frame_count;
}

void DevInspector::RecordReloadEvent(StrView channel, bool ok, StrView detail) {
    ++m_event_sequence;
    m_events[m_event_head] = DevReloadEvent{Str(channel), m_event_sequence, ok, Str(detail)};
    m_event_head = (m_event_head + 1u) % kReloadEventCapacity;
    if (m_event_count < kReloadEventCapacity) ++m_event_count;
}

DevFrameStats DevInspector::FrameStats() const noexcept {
    DevFrameStats stats{};
    stats.sample_count = m_frame_count;
    if (m_frame_count == 0u) return stats;

    const usize latest_idx = (m_frame_head + kFrameHistoryCapacity - 1u) % kFrameHistoryCapacity;
    const FrameSample& latest = m_frames[latest_idx];
    stats.last_ms = latest.frame_ms;
    constexpr f64 kMsPerSec = 1000.0;
    stats.fps = latest.frame_ms > 0.0 ? (kMsPerSec / latest.frame_ms) : 0.0;
    stats.sim_ticks = latest.sim_ticks;
    stats.quads = latest.quads;
    stats.tris = latest.tris;
    stats.labels = latest.labels;
    stats.images = latest.images;

    std::array<f64, kFrameHistoryCapacity> sorted{};
    f64 sum = 0.0;
    for (usize i = 0u; i < m_frame_count; ++i) {
        const f64 ms = m_frames[i].frame_ms;
        sorted[i] = ms;
        sum += ms;
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<isize>(m_frame_count));
    stats.avg_ms = sum / static_cast<f64>(m_frame_count);
    stats.min_ms = sorted[0];
    stats.max_ms = sorted[m_frame_count - 1u];
    const usize p95_idx = std::min(m_frame_count - 1u, (m_frame_count * 95u) / 100u);
    stats.p95_ms = sorted[p95_idx];
    return stats;
}

std::vector<DevReloadEvent> DevInspector::ReloadEvents() const {
    std::vector<DevReloadEvent> out;
    out.reserve(m_event_count);
    for (usize i = 0u; i < m_event_count; ++i) {
        const usize idx = (m_event_head + kReloadEventCapacity - 1u - i) % kReloadEventCapacity;
        out.push_back(m_events[idx]);
    }
    return out;
}

Str DevInspector::FormatMemorySummary(const DevInspectorSnapshot& snapshot) {
    using detail::FormatBytes;
    Str out;
    if (snapshot.world) {
        const core::MemoryTelemetry mem = snapshot.world->Memory().Telemetry();
        out += "frame=" + FormatBytes(mem.frame_used) + "/" + FormatBytes(mem.frame_committed) +
               " (hw=" + FormatBytes(mem.frame_high_water) + ")";
        out += " scene_gen=" + std::to_string(mem.scene_generation) + " " + FormatBytes(mem.scene_used) + "/" +
               FormatBytes(mem.scene_committed);
        out += " tlsf=" + FormatBytes(mem.tlsf_used) + "/" + FormatBytes(mem.tlsf_capacity) +
               " blocks=" + std::to_string(mem.tlsf_live_blocks);
    }
    if (snapshot.assets) {
        if (!out.empty()) out += " ";
        out += "assets=" + std::to_string(snapshot.assets->ResidentCount()) +
               " disp=" + std::to_string(snapshot.assets->DispatchCount()) +
               " inv=" + std::to_string(snapshot.assets->InvalidationCount());
    }
    return out.empty() ? Str{"no memory telemetry"} : out;
}

Str DevInspector::FormatEntitiesSummary(const DevInspectorSnapshot& snapshot, usize limit) {
    if (!snapshot.world) return "no world attached";
    const auto& world = *snapshot.world;
    const auto* storage = world.Registry().storage<entt::entity>();
    const usize live = storage ? storage->free_list() : 0u;
    const auto schemas = world.Reflection().AllSchemas();
    const auto dyn_ids = world.DynamicStorage().ComponentIds();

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

Str DevInspector::FormatEntityDetail(const DevInspectorSnapshot& snapshot, u32 entity_index) {
    if (!snapshot.world) return "no world attached";
    const auto& world = *snapshot.world;
    const auto ent = static_cast<entt::entity>(entity_index);
    if (!world.Registry().valid(ent)) {
        return "entity #" + std::to_string(entity_index) + " invalid";
    }
    return "entity #" + std::to_string(entity_index) + ": " + FormatEntityComponents(world, ent);
}

Str DevInspector::FormatReloadSummary(const DevInspectorSnapshot& snapshot) {
    Str out = "game=" + std::to_string(snapshot.game_reloads) + " (gen=" + std::to_string(snapshot.game_generation) +
              ") mods=" + std::to_string(snapshot.mod_reloads) + " assets=" + std::to_string(snapshot.asset_reloads) +
              " shaders=" + std::to_string(snapshot.shader_reloads);
    if (!snapshot.last_shader_error.empty()) {
        out += " shader_err=" + Str(snapshot.last_shader_error);
    }
    return out;
}

} // namespace client
