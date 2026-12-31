#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <bit>
#include <cmath>
#include <cstring>
#include <new>

namespace sim {

namespace internal {
[[nodiscard]] HostBridge* ActiveStagingBridge(const GameHost* host) noexcept;
} // namespace internal

namespace {

bool ValidColor(contract::ColorRGBA color) noexcept {
    const auto channel = [](float value) { return value >= 0.0f && value <= 1.0f; };
    return channel(color.r) && channel(color.g) && channel(color.b) && channel(color.a);
}

Vec4 Rgba(contract::ColorRGBA color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

bool ValidQuad(const contract::Quad2D& quad) noexcept {
    return std::isfinite(quad.x) && std::isfinite(quad.y) && quad.w >= 0.0f && quad.h >= 0.0f &&
           std::isfinite(quad.x + quad.w) && std::isfinite(quad.y + quad.h) && ValidColor(quad.color);
}

bool ValidPoint(contract::Point2D p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y);
}

bool ValidTriangle(const contract::Triangle2D& tri) noexcept {
    return ValidPoint(tri.a) && ValidPoint(tri.b) && ValidPoint(tri.c) && ValidColor(tri.color);
}

bool ValidLabel(const contract::Label2D& label) noexcept {
    return std::isfinite(label.x) && std::isfinite(label.y) && std::isfinite(label.height) && label.height >= 0.0f &&
           label.text != nullptr && ValidColor(label.color);
}

bool ValidCounter(const contract::HudCounter& counter) noexcept {
    return counter.name != nullptr;
}

bool ValidDrawListHeader(const contract::DrawList2D& frame) noexcept {
    return ValidColor(frame.clear_color) && (!frame.quad_count || frame.quads != nullptr);
}

bool ValidateQuads(const contract::Quad2D* quads, usize count) noexcept {
    for (usize i = 0; i < count; ++i) {
        if (!ValidQuad(quads[i])) return false;
    }
    return true;
}

void WriteDrawQuads(RenderFrameOutput& output, const contract::DrawList2D& frame) {
    output.clear_color = Rgba(frame.clear_color);
    output.sprites = {};
    output.triangles.clear();
    output.labels = output.ui_commands.text_draws;
    output.images.clear();
    for (usize i = 0; i < frame.quad_count; ++i) {
        const auto& q = frame.quads[i];
        output.quads[i] = {q.x, q.y, q.w, q.h, Rgba(q.color), 0.0f, q.layer, BlendMode::Alpha};
    }
}

bool ValidHudHeader(const contract::FrameHUD& hud) noexcept {
    if ((hud.triangle_count && !hud.triangles) || (hud.label_count && !hud.labels) ||
        (hud.counter_count && !hud.counters)) {
        return false;
    }
    return std::isfinite(hud.pos_x) && std::isfinite(hud.pos_y) && std::isfinite(hud.pos_z);
}

bool HudFitsFrame(const contract::FrameHUD& hud, const RenderFrameOutput& output) noexcept {
    return hud.triangle_count <= output.triangles.max_size() && hud.label_count <= output.labels.max_size() &&
           hud.counter_count <= output.counters.max_size();
}

bool ValidateHudArrays(const contract::FrameHUD& hud) noexcept {
    for (usize i = 0; i < hud.triangle_count; ++i) {
        if (!ValidTriangle(hud.triangles[i])) return false;
    }
    for (usize i = 0; i < hud.label_count; ++i) {
        if (!ValidLabel(hud.labels[i])) return false;
    }
    for (usize i = 0; i < hud.counter_count; ++i) {
        if (!ValidCounter(hud.counters[i])) return false;
    }
    return true;
}

void CopyHudTriangles(RenderFrameOutput& output, const contract::FrameHUD& hud) {
    output.triangles.resize(hud.triangle_count);
    for (usize i = 0; i < hud.triangle_count; ++i) {
        const auto& src = hud.triangles[i];
        RenderTriangle tri{};
        tri.a = Vec2{src.a.x, src.a.y};
        tri.b = Vec2{src.b.x, src.b.y};
        tri.c = Vec2{src.c.x, src.c.y};
        tri.rgba = Rgba(src.color);
        tri.layer = src.layer;
        output.triangles[i] = tri;
    }
}

void CopyHudLabels(RenderFrameOutput& output, const contract::FrameHUD& hud) {
    // Reuse existing String/vector capacity to avoid steady-state heap traffic, preserving live UI text draws.
    const usize extra = output.ui_commands.text_draws.size();
    output.labels.resize(hud.label_count + extra);
    for (usize i = 0; i < hud.label_count; ++i) {
        const auto& src = hud.labels[i];
        auto& dst = output.labels[i];
        dst.x = src.x;
        dst.y = src.y;
        dst.height = src.height;
        dst.text.assign(src.text);
        dst.rgba = Rgba(src.color);
        dst.layer = src.layer;
        dst.has_explicit_shadow = false;
        dst.shadow_enabled = false;
        dst.shadow_rgba = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        dst.bold = false;
        dst.monospace = false;
    }
    for (usize i = 0; i < extra; ++i) {
        output.labels[hud.label_count + i] = output.ui_commands.text_draws[i];
    }
}

void CopyHudCounters(RenderFrameOutput& output, const contract::FrameHUD& hud) {
    output.counters.resize(hud.counter_count);
    for (usize i = 0; i < hud.counter_count; ++i) {
        const auto& src = hud.counters[i];
        output.counters[i].first.assign(src.name);
        output.counters[i].second = src.value;
    }
}

void CopyHudMetadata(RenderFrameOutput& output, const contract::FrameHUD& hud) {
    output.active_mode.assign(hud.active_mode ? hud.active_mode : "");
    output.status_banner.assign(hud.status_banner ? hud.status_banner : "");
    output.location.assign(hud.location ? hud.location : "");
    output.position = Vec3{hud.pos_x, hud.pos_y, hud.pos_z};
}

} // namespace

void* GameHost::CbInstanceStorage(void* host, usize size, usize alignment) noexcept {
    if (!host || size == 0 || !std::has_single_bit(alignment)) return nullptr;
    auto& self = *static_cast<GameHost*>(host);
    if (!self.m_game_module_api) return nullptr;
    if (!self.m_instance) {
        self.m_instance.reset(core::HeapAlloc(size, alignment));
        if (!self.m_instance) return nullptr;
        std::memset(self.m_instance.get(), 0, size);
        self.m_instance_size = size;
        self.m_instance_alignment = alignment;
    }
    if (size != self.m_instance_size || alignment != self.m_instance_alignment) return nullptr;
    return self.m_instance.get();
}

bool GameHost::CbReadInput(void* host, contract::GameInput* out) noexcept {
    if (!host || !out) return false;
    const auto* bridge = &static_cast<GameHost*>(host)->m_runtime.Bridge();
    if (!bridge) return false;
    const auto& input = bridge->input;
    *out = {
        input.held_mask,
        input.pressed_mask,
        input.move_x,
        input.move_y,
        bridge->width,
        bridge->height,
        input.look_x,
        input.look_y,
        input.trigger_l,
        input.trigger_r,
        input.released_mask,
        input.repeated_mask,
        input.actions.empty() ? nullptr : input.actions.data(),
        input.actions.size(),
        input.input_glyph_family,
    };
    return true;
}

bool GameHost::CbDraw2d(void* host, const contract::DrawList2D* frame) noexcept {
    if (!host || !frame || !ValidDrawListHeader(*frame)) return false;
    auto& self = *static_cast<GameHost*>(host);
    // A speculative load must not replace the last frame if activation fails.
    if (!self.m_module_active) return false;
    auto* bridge = &self.m_runtime.Bridge();
    if (!bridge || !bridge->width || !bridge->height) return false;
    auto& output = bridge->frame;
    if (frame->quad_count > bridge->quad_capacity || frame->quad_count > output.quads.max_size()) return false;
    // Validate before writing. Retain the host's high-water capacity and never
    // borrow a module pointer across a frame or library unload.
    if (!ValidateQuads(frame->quads, frame->quad_count)) return false;
    try {
        output.quads.resize(frame->quad_count);
        WriteDrawQuads(output, *frame);
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

bool GameHost::CbSubmitHud(void* host, const contract::FrameHUD* hud) noexcept {
    if (!host || !hud || !ValidHudHeader(*hud)) return false;

    auto& self = *static_cast<GameHost*>(host);
    HostBridge* bridge = internal::ActiveStagingBridge(&self);
    if (!bridge) {
        if (!self.m_module_active) return false;
        bridge = &self.m_runtime.Bridge();
    }
    if (!bridge || !bridge->width || !bridge->height) return false;

    auto& output = bridge->frame;
    if (!HudFitsFrame(*hud, output) || !ValidateHudArrays(*hud)) return false;

    try {
        CopyHudTriangles(output, *hud);
        CopyHudLabels(output, *hud);
        CopyHudCounters(output, *hud);
        CopyHudMetadata(output, *hud);
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

bool GameHost::SaveModuleState(u32& out_schema_version, std::vector<byte>& out_bytes) const {
    out_schema_version = 0u;
    out_bytes.clear();
    if (m_game_module_api == nullptr || m_game_module_api->serialize_state == nullptr) {
        return false;
    }
    struct WriteBuffer {
        u32 schema_version = 0u;
        std::vector<byte>* bytes = nullptr;
        bool wrote = false;
    } buf{.schema_version = m_game_module_api->state_schema_version, .bytes = &out_bytes, .wrote = false};
    const contract::StateWriter writer{
        &buf,
        +[](void* ctx, u32 schema_version, const void* data, usize size) -> bool {
            if (ctx == nullptr || (size > 0u && data == nullptr)) return false;
            auto& dst = *static_cast<WriteBuffer*>(ctx);
            dst.schema_version = schema_version;
            if (size > 0u) {
                try {
                    const auto* ptr = static_cast<const byte*>(data);
                    dst.bytes->assign(ptr, ptr + size);
                } catch (...) {
                    return false;
                }
            } else {
                dst.bytes->clear();
            }
            dst.wrote = true;
            return true;
        },
    };
    if (!m_game_module_api->serialize_state(&m_services, &writer) || !buf.wrote) {
        out_bytes.clear();
        return false;
    }
    out_schema_version = buf.schema_version;
    return true;
}

bool GameHost::RestoreModuleState(u32 schema_version, ByteSpan bytes) {
    if (m_game_module_api == nullptr || m_game_module_api->deserialize_state == nullptr) {
        return false;
    }
    const contract::StateView view{
        schema_version,
        0u,
        bytes.empty() ? nullptr : bytes.data(),
        bytes.size(),
    };
    return m_game_module_api->deserialize_state(&m_services, &view);
}

bool GameHost::ReloadMods(Span<const StrView> mod_paths) const {
    if (!contract::ModuleSupportsReloadMods(m_game_module_api)) return false;
    std::vector<contract::StrView> views;
    views.reserve(mod_paths.size());
    for (const StrView p : mod_paths) {
        views.push_back({p.data(), p.size()});
    }
    return m_game_module_api->reload_mods(&m_services, views.empty() ? nullptr : views.data(), views.size());
}

namespace {

template <typename QueryFn>
bool InvokeStringQuery(const contract::HostServiceTable& services, QueryFn fn, StrView input, Str& out) {
    constexpr usize kInitialQueryBytes = 4096u;
    out.clear();
    const contract::StrView in_view{input.data(), input.size()};
    usize needed = 0u;
    out.resize(kInitialQueryBytes);
    if (fn(&services, in_view, out.data(), out.size(), &needed)) {
        if (needed <= out.size()) {
            out.resize(needed);
            return true;
        }
        out.resize(needed);
        if (fn(&services, in_view, out.data(), out.size(), &needed) && needed <= out.size()) {
            out.resize(needed);
            return true;
        }
    }
    out.clear();
    return false;
}

} // namespace

bool GameHost::QueryDomainJson(StrView domain_name, Str& out_json) const {
    out_json.clear();
    if (!contract::ModuleSupportsQueryDomainJson(m_game_module_api)) return false;
    return InvokeStringQuery(m_services, m_game_module_api->query_domain_json, domain_name, out_json);
}

bool GameHost::ExecDevCommand(StrView command_line, Str& out_reply) const {
    constexpr usize kMaxDevCommandReplyBytes = 65536u;
    out_reply.clear();
    if (!contract::ModuleSupportsExecDevCommand(m_game_module_api)) return false;
    const contract::StrView in_view{command_line.data(), command_line.size()};
    usize needed = 0u;
    out_reply.resize(kMaxDevCommandReplyBytes);
    // Side-effecting commands must execute at most once; never re-invoke on an oversized reply.
    if (m_game_module_api->exec_dev_command(&m_services, in_view, out_reply.data(), out_reply.size(), &needed) &&
        needed <= out_reply.size()) {
        out_reply.resize(needed);
        return true;
    }
    out_reply.clear();
    return false;
}

} // namespace sim
