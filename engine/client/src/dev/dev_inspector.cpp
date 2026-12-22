#include <engine/client/dev_inspector.hpp>
#include <engine/core/memory_context.hpp>
#include <engine/sim/reflection.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace engine::client {

namespace {

using sim::BlendMode;
using sim::RenderFrameOutput;
using sim::RenderLabel;
using sim::RenderQuad2D;

constexpr Vec4 kPanelBg{0.03f, 0.045f, 0.07f, 0.88f};
constexpr Vec4 kPanelBorder{0.28f, 0.62f, 0.90f, 0.78f};
constexpr Vec4 kHeaderBg{0.07f, 0.13f, 0.21f, 0.95f};
constexpr Vec4 kAccent{0.35f, 0.78f, 1.0f, 1.0f};
constexpr Vec4 kTextHeader{0.94f, 0.97f, 1.0f, 1.0f};
constexpr Vec4 kTextBody{0.84f, 0.90f, 0.96f, 1.0f};
constexpr Vec4 kTextError{1.0f, 0.50f, 0.45f, 1.0f};

[[nodiscard]] Str format_bytes(usize bytes) {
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

void push_quad(RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Vec4 rgba, u32 layer) {
    RenderQuad2D q{};
    q.x = std::clamp(x, 0.0f, 1.0f);
    q.y = std::clamp(y, 0.0f, 1.0f);
    q.w = std::clamp(w, 0.0f, 1.0f - q.x);
    q.h = std::clamp(h, 0.0f, 1.0f - q.y);
    q.rgba = rgba;
    q.layer = layer;
    q.blend = BlendMode::Alpha;
    frame.quads.push_back(q);
}

void push_label(RenderFrameOutput& frame, f32 x, f32 y, f32 height, Str text, Vec4 rgba, u32 layer) {
    if (text.empty()) return;
    RenderLabel lbl{};
    lbl.x = std::clamp(x, 0.0f, 1.0f);
    lbl.height = std::clamp(height, 0.005f, 0.1f);
    lbl.y = std::clamp(y, 0.0f, 1.0f - lbl.height);
    lbl.text = std::move(text);
    lbl.rgba = rgba;
    lbl.layer = layer;
    frame.labels.push_back(std::move(lbl));
}

[[nodiscard]] Str format_entity_components(const sim::SimWorld& world, entt::entity entity) {
    Str out;
    const auto& storage = world.dynamic_storage();
    const auto ids = storage.component_ids();
    for (const core::StrId id : ids) {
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

[[nodiscard]] Str format_frame_timing_line(const DevFrameStats& s) {
    char buf[160]{};
    std::snprintf(buf, sizeof(buf), "fps=%.1f last=%.2fms avg=%.2f min=%.2f p95=%.2f max=%.2f", s.fps, s.last_ms,
                  s.avg_ms, s.min_ms, s.p95_ms, s.max_ms);
    return Str{buf};
}

[[nodiscard]] Str format_prim_line(const DevFrameStats& s, bool paused) {
    char buf[160]{};
    std::snprintf(buf, sizeof(buf), "ticks=%u quads=%llu tris=%llu labels=%llu images=%llu %s", s.sim_ticks,
                  static_cast<unsigned long long>(s.quads), static_cast<unsigned long long>(s.tris),
                  static_cast<unsigned long long>(s.labels), static_cast<unsigned long long>(s.images),
                  paused ? "[PAUSED]" : "[LIVE]");
    return Str{buf};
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

void DevInspector::append_summary_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    const DevFrameStats fs = frame_stats();
    lines.push_back(format_frame_timing_line(fs));
    lines.push_back(format_prim_line(fs, snapshot.paused));
    lines.push_back(format_memory_summary(snapshot));
    lines.push_back(format_entities_summary(snapshot, 6u));
    lines.push_back(format_reload_summary(snapshot));
}

void DevInspector::append_frame_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    const DevFrameStats fs = frame_stats();
    lines.push_back("samples=" + std::to_string(fs.sample_count) + " / " + std::to_string(kFrameHistoryCapacity));
    lines.push_back(format_frame_timing_line(fs));
    lines.push_back(format_prim_line(fs, snapshot.paused));
}

void DevInspector::append_memory_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) {
    if (snapshot.world) {
        const core::MemoryTelemetry mem = snapshot.world->memory().telemetry();
        lines.push_back("frame_arena used=" + format_bytes(mem.frame_used) +
                        " commit=" + format_bytes(mem.frame_committed) + " hw=" + format_bytes(mem.frame_high_water));
        lines.push_back("scene_arena gen=" + std::to_string(mem.scene_generation) +
                        " used=" + format_bytes(mem.scene_used) + " commit=" + format_bytes(mem.scene_committed));
        lines.push_back("tlsf_pool used=" + format_bytes(mem.tlsf_used) + " cap=" + format_bytes(mem.tlsf_capacity) +
                        " blocks=" + std::to_string(mem.tlsf_live_blocks));
    }
    if (snapshot.assets) {
        lines.push_back("assets resident=" + std::to_string(snapshot.assets->resident_count()) +
                        " dispatches=" + std::to_string(snapshot.assets->dispatch_count()) +
                        " invalidations=" + std::to_string(snapshot.assets->invalidation_count()));
    }
}

void DevInspector::append_entity_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    if (!snapshot.world) {
        lines.emplace_back("no SimWorld attached");
        return;
    }
    const auto& world = *snapshot.world;
    lines.push_back(format_entities_summary(snapshot, 8u));
    const auto dyn_ids = world.dynamic_storage().component_ids();
    const usize max_pools = std::min<usize>(dyn_ids.size(), 4u);
    for (usize i = 0u; i < max_pools; ++i) {
        const auto* schema = world.dynamic_storage().schema(dyn_ids[i]);
        const Str name = (schema && !schema->name.empty()) ? schema->name : Str{"<anon>"};
        lines.push_back("pool " + name + " count=" + std::to_string(world.dynamic_storage().count(dyn_ids[i])));
    }
    lines.push_back(format_entity_detail(snapshot, selected_entity_));
}

void DevInspector::append_reload_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    lines.push_back(format_reload_summary(snapshot));
    if (!snapshot.game_path.empty()) {
        lines.push_back("module: " + Str(snapshot.game_path));
    }
    const auto evs = reload_events();
    for (const auto& ev : evs) {
        Str line = "#" + std::to_string(ev.sequence) + " [" + ev.channel + "] " + (ev.ok ? "OK" : "FAIL");
        if (!ev.detail.empty()) line += " " + ev.detail;
        lines.push_back(std::move(line));
    }
}

void DevInspector::build_lines(const DevInspectorSnapshot& snapshot, std::vector<Str>& lines) const {
    switch (tab_) {
    case DevInspectorTab::Off:
        return;
    case DevInspectorTab::Summary:
        append_summary_lines(snapshot, lines);
        break;
    case DevInspectorTab::Frame:
        append_frame_lines(snapshot, lines);
        break;
    case DevInspectorTab::Memory:
        append_memory_lines(snapshot, lines);
        break;
    case DevInspectorTab::Entities:
        append_entity_lines(snapshot, lines);
        break;
    case DevInspectorTab::Reload:
        append_reload_lines(snapshot, lines);
        break;
    }
}

void DevInspector::draw(RenderFrameOutput& frame, const DevInspectorSnapshot& snapshot, u32 width, u32 height) {
    if (tab_ == DevInspectorTab::Off || width == 0u || height == 0u) return;
    if (lent_) reclaim(frame);

    std::vector<Str> lines;
    build_lines(snapshot, lines);

    const usize q0 = frame.quads.size();
    const usize l0 = frame.labels.size();

    constexpr f32 kPanelX = 0.015f;
    constexpr f32 kPanelY = 0.02f;
    constexpr f32 kPanelW = 0.56f;
    constexpr f32 kHeaderH = 0.036f;
    constexpr f32 kLineH = 0.024f;
    constexpr f32 kLineStep = 0.029f;
    const f32 body_h = std::max(kLineStep, static_cast<f32>(lines.size()) * kLineStep + 0.016f);
    const f32 panel_h = std::min(0.46f, kHeaderH + body_h);

    push_quad(frame, kPanelX - 0.002f, kPanelY - 0.002f, kPanelW + 0.004f, panel_h + 0.004f, kPanelBorder,
              kDevInspectorBackdropLayer);
    push_quad(frame, kPanelX, kPanelY, kPanelW, panel_h, kPanelBg, kDevInspectorShapeLayer);
    push_quad(frame, kPanelX, kPanelY, kPanelW, kHeaderH, kHeaderBg, kDevInspectorShapeLayer);
    push_quad(frame, kPanelX, kPanelY, kPanelW, 0.003f, kAccent, kDevInspectorShapeLayer);

    const Str title = "DEV INSPECTOR [" + Str(dev_inspector_tab_name(tab_)) + "] (F11)";
    push_label(frame, kPanelX + 0.01f, kPanelY + 0.007f, 0.022f, title, kTextHeader, kDevInspectorLabelLayer);

    f32 y = kPanelY + kHeaderH + 0.008f;
    for (Str& line : lines) {
        if (y + kLineH > kPanelY + panel_h) break;
        const bool is_err = line.contains("FAIL") || line.contains("shader_err=");
        push_label(frame, kPanelX + 0.01f, y, kLineH, std::move(line), is_err ? kTextError : kTextBody,
                   kDevInspectorLabelLayer);
        y += kLineStep;
    }

    lent_quad_count_ = frame.quads.size() - q0;
    lent_label_count_ = frame.labels.size() - l0;
    lent_ = lent_quad_count_ > 0u || lent_label_count_ > 0u;
}

void DevInspector::reclaim(RenderFrameOutput& frame) noexcept {
    if (!lent_) return;
    const usize q_count = lent_quad_count_;
    const usize l_count = lent_label_count_;
    lent_ = false;
    lent_quad_count_ = 0u;
    lent_label_count_ = 0u;

    if (frame.quads.size() >= q_count) {
        const usize q_start = frame.quads.size() - q_count;
        bool ok = true;
        for (usize i = q_start; i < frame.quads.size(); ++i) {
            if (frame.quads[i].layer < kDevInspectorLayerBase || frame.quads[i].layer >= kDevInspectorLayerBase + 10u) {
                ok = false;
                break;
            }
        }
        if (ok) frame.quads.resize(q_start);
    }
    if (frame.labels.size() >= l_count) {
        const usize l_start = frame.labels.size() - l_count;
        bool ok = true;
        for (usize i = l_start; i < frame.labels.size(); ++i) {
            if (frame.labels[i].layer < kDevInspectorLayerBase ||
                frame.labels[i].layer >= kDevInspectorLayerBase + 10u) {
                ok = false;
                break;
            }
        }
        if (ok) frame.labels.resize(l_start);
    }
}

} // namespace engine::client
