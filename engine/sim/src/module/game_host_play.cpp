#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <bit>
#include <cmath>
#include <cstring>
#include <new>

namespace engine::sim {

namespace {

bool valid_color(EngineColor color) noexcept {
    const auto channel = [](float value) { return value >= 0.0f && value <= 1.0f; };
    return channel(color.r) && channel(color.g) && channel(color.b) && channel(color.a);
}

Vec4 rgba(EngineColor color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

bool valid_quad(const EngineQuad& quad) noexcept {
    return std::isfinite(quad.x) && std::isfinite(quad.y) && quad.w >= 0.0f && quad.h >= 0.0f &&
           std::isfinite(quad.x + quad.w) && std::isfinite(quad.y + quad.h) && valid_color(quad.color);
}

bool valid_point(EnginePoint2D p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y);
}

bool valid_triangle(const EngineTriangle2D& tri) noexcept {
    return valid_point(tri.a) && valid_point(tri.b) && valid_point(tri.c) && valid_color(tri.color);
}

bool valid_label(const EngineLabel2D& label) noexcept {
    return std::isfinite(label.x) && std::isfinite(label.y) && std::isfinite(label.height) && label.height >= 0.0f &&
           label.text != nullptr && valid_color(label.color);
}

bool valid_counter(const EngineCounter& counter) noexcept {
    return counter.name != nullptr;
}

bool valid_draw_list_header(const EngineDrawList& frame) noexcept {
    return valid_color(frame.clear_color) && (!frame.quad_count || frame.quads != nullptr);
}

bool validate_quads(const EngineQuad* quads, usize count) noexcept {
    for (usize i = 0; i < count; ++i) {
        if (!valid_quad(quads[i])) return false;
    }
    return true;
}

void write_draw_quads(RenderFrameOutput& output, const EngineDrawList& frame) noexcept {
    output.clear_color = rgba(frame.clear_color);
    output.sprites = {};
    output.triangles.clear();
    output.labels.clear();
    output.images.clear();
    for (usize i = 0; i < frame.quad_count; ++i) {
        const auto& q = frame.quads[i];
        output.quads[i] = {q.x, q.y, q.w, q.h, rgba(q.color), 0.0f, q.layer, BlendMode::Alpha};
    }
}

bool valid_hud_header(const EngineFrameHud& hud) noexcept {
    if ((hud.triangle_count && !hud.triangles) || (hud.label_count && !hud.labels) ||
        (hud.counter_count && !hud.counters)) {
        return false;
    }
    return std::isfinite(hud.pos_x) && std::isfinite(hud.pos_y) && std::isfinite(hud.pos_z);
}

bool hud_fits_frame(const EngineFrameHud& hud, const RenderFrameOutput& output) noexcept {
    return hud.triangle_count <= output.triangles.max_size() && hud.label_count <= output.labels.max_size() &&
           hud.counter_count <= output.counters.max_size();
}

bool validate_hud_arrays(const EngineFrameHud& hud) noexcept {
    for (usize i = 0; i < hud.triangle_count; ++i) {
        if (!valid_triangle(hud.triangles[i])) return false;
    }
    for (usize i = 0; i < hud.label_count; ++i) {
        if (!valid_label(hud.labels[i])) return false;
    }
    for (usize i = 0; i < hud.counter_count; ++i) {
        if (!valid_counter(hud.counters[i])) return false;
    }
    return true;
}

void copy_hud_triangles(RenderFrameOutput& output, const EngineFrameHud& hud) {
    output.triangles.resize(hud.triangle_count);
    for (usize i = 0; i < hud.triangle_count; ++i) {
        const auto& src = hud.triangles[i];
        RenderTriangle tri{};
        tri.a = Vec2{src.a.x, src.a.y};
        tri.b = Vec2{src.b.x, src.b.y};
        tri.c = Vec2{src.c.x, src.c.y};
        tri.rgba = rgba(src.color);
        tri.layer = src.layer;
        output.triangles[i] = tri;
    }
}

void copy_hud_labels(RenderFrameOutput& output, const EngineFrameHud& hud) {
    // Reuse existing String/vector capacity to avoid steady-state heap traffic.
    output.labels.resize(hud.label_count);
    for (usize i = 0; i < hud.label_count; ++i) {
        const auto& src = hud.labels[i];
        auto& dst = output.labels[i];
        dst.x = src.x;
        dst.y = src.y;
        dst.height = src.height;
        dst.text.assign(src.text);
        dst.rgba = rgba(src.color);
        dst.layer = src.layer;
    }
}

void copy_hud_counters(RenderFrameOutput& output, const EngineFrameHud& hud) {
    output.counters.resize(hud.counter_count);
    for (usize i = 0; i < hud.counter_count; ++i) {
        const auto& src = hud.counters[i];
        output.counters[i].first.assign(src.name);
        output.counters[i].second = src.value;
    }
}

void copy_hud_metadata(RenderFrameOutput& output, const EngineFrameHud& hud) {
    output.active_mode.assign(hud.active_mode ? hud.active_mode : "");
    output.status_banner.assign(hud.status_banner ? hud.status_banner : "");
    output.location.assign(hud.location ? hud.location : "");
    output.position = Vec3{hud.pos_x, hud.pos_y, hud.pos_z};
}

} // namespace

void* GameHost::cb_instance_storage(void* host, usize size, usize alignment) noexcept {
    if (!host || size == 0 || !std::has_single_bit(alignment)) return nullptr;
    auto& self = *static_cast<GameHost*>(host);
    if (!self.game_module_api_) return nullptr;
    if (!self.instance_) {
        self.instance_.reset(core::engine_alloc(size, alignment));
        if (!self.instance_) return nullptr;
        std::memset(self.instance_.get(), 0, size);
        self.instance_size_ = size;
        self.instance_alignment_ = alignment;
    }
    if (size != self.instance_size_ || alignment != self.instance_alignment_) return nullptr;
    return self.instance_.get();
}

bool GameHost::cb_read_input(void* host, EngineGameInput* out) noexcept {
    if (!host || !out) return false;
    const auto* bridge = static_cast<GameHost*>(host)->world_.registry().ctx().find<HostBridge>();
    if (!bridge) return false;
    const auto& input = bridge->input;
    *out = {input.held_mask, input.pressed_mask, input.move_x, input.move_y, bridge->width, bridge->height};
    return true;
}

bool GameHost::cb_draw_2d(void* host, const EngineDrawList* frame) noexcept {
    if (!host || !frame || !valid_draw_list_header(*frame)) return false;
    auto& self = *static_cast<GameHost*>(host);
    // A speculative load must not replace the last frame if activation fails.
    if (!self.module_active_) return false;
    auto* bridge = self.world_.registry().ctx().find<HostBridge>();
    if (!bridge || !bridge->width || !bridge->height) return false;
    auto& output = bridge->frame;
    if (frame->quad_count > bridge->quad_capacity || frame->quad_count > output.quads.max_size()) return false;
    // Validate before writing. Retain the host's high-water capacity and never
    // borrow a module pointer across a frame or library unload.
    if (!validate_quads(frame->quads, frame->quad_count)) return false;
    try {
        output.quads.resize(frame->quad_count);
    } catch (const std::bad_alloc&) {
        return false;
    }
    write_draw_quads(output, *frame);
    return true;
}

bool GameHost::cb_submit_hud(void* host, const EngineFrameHud* hud) noexcept {
    if (!host || !hud || !valid_hud_header(*hud)) return false;

    auto& self = *static_cast<GameHost*>(host);
    if (!self.module_active_) return false;
    auto* bridge = self.world_.registry().ctx().find<HostBridge>();
    if (!bridge || !bridge->width || !bridge->height) return false;

    auto& output = bridge->frame;
    if (!hud_fits_frame(*hud, output) || !validate_hud_arrays(*hud)) return false;

    try {
        copy_hud_triangles(output, *hud);
        copy_hud_labels(output, *hud);
        copy_hud_counters(output, *hud);
        copy_hud_metadata(output, *hud);
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

} // namespace engine::sim
