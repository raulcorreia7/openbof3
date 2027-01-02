#pragma once

#include <engine/core/json/json.hpp>
#include <engine/core/math/quaternion.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace web {

using core::byte;
using core::f32;
using core::u32;
using core::u64;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;

struct WebAspect {
    core::StrView name;
    u32 width;
    u32 height;

    [[nodiscard]] rhi::ScissorRect Fit(core::UVec2 size) const noexcept {
        u32 w = size.x;
        u32 h = size.y;
        if (width && height) {
            const u64 scaled = u64{size.y} * width;
            if (scaled < u64{size.x} * height)
                w = std::max(1u, static_cast<u32>(scaled / height));
            else
                h = std::max(1u, static_cast<u32>((u64{size.x} * height) / width));
        }
        return {static_cast<core::i32>((size.x - w) / 2u), static_cast<core::i32>((size.y - h) / 2u), w, h};
    }
};

struct WebDisplay {
    static constexpr WebAspect kClassic{"4:3", 4u, 3u};
    static constexpr WebAspect kWide{"16:9", 16u, 9u};
    static constexpr WebAspect kAuto{"auto", 0u, 0u};
    static constexpr std::array<WebAspect, 6u> kAspects{{
        kClassic,
        kWide,
        kAuto,
        {"16:10", 16u, 10u},
        {"21:9", 21u, 9u},
        {"32:9", 32u, 9u},
    }};
    // Keep requests separate from the effective mode. Desktop-only pipelines cannot run on the web host.
    static constexpr std::array<core::StrView, 11u> kPresets{"vanilla",   "enhanced", "hd2d",     "smooth",
                                                             "modern-hd", "crisp_hd", "crisp-hd", "hd2d_plus",
                                                             "hd2d-plus", "diorama",  "balanced"};
    core::StrView request = "hd2d";
    WebAspect aspect = kWide;
    bool vanilla = false;
    bool policy_applied = true;
    bool texture_filter = true;
    bool scene_lighting = true;
    bool local_lights = true;
    bool light_shadows = true;
    bool geometry_precision = true;
    bool water_effects = true;

    [[nodiscard]] bool Parse(const core::json::Value& msg) noexcept {
        if (const auto* preset = msg.find("preset")) {
            const auto it = std::ranges::find(kPresets, preset->AsString().value_or(""));
            if (it == kPresets.end()) return false;
            request = *it;
            vanilla = request == "vanilla";
        }
        if (const auto* field = msg.find("aspect")) {
            const auto it = std::ranges::find(kAspects, field->AsString().value_or(""), &WebAspect::name);
            if (it == kAspects.end()) return false;
            aspect = *it;
        } else if (vanilla)
            aspect = kClassic;
        const auto read = [&](core::StrView name, bool& value) {
            const auto* field = msg.find(name);
            if (!field) return true;
            const auto flag = field->AsBool();
            if (!flag) return false;
            value = *flag;
            return true;
        };
        return read("textureFilter", texture_filter) && read("sceneLighting", scene_lighting) &&
               read("localLights", local_lights) && read("lightShadows", light_shadows) &&
               read("geometryPrecision", geometry_precision) && read("waterEffects", water_effects);
    }

    [[nodiscard]] core::StrView Preset() const noexcept {
        if (vanilla) return "vanilla";
        return request == "hd2d" ? "hd2d" : "enhanced";
    }

    [[nodiscard]] WebAspect EffectiveAspect(core::UVec2 size) const noexcept {
        // The narrowest game projection is 4:3. A portrait canvas needs bars above and below it.
        const bool narrow = aspect.name == kAuto.name && u64{size.x} * kClassic.height < u64{size.y} * kClassic.width;
        return vanilla || narrow ? kClassic : aspect;
    }

    void SetLogicalViewport(sim::HostBridge& bridge, core::UVec2 size) const noexcept {
        const auto frame = EffectiveAspect(size).Fit(size);
        bridge.width = frame.width;
        bridge.height = frame.height;
    }

    void Describe(core::json::Writer& writer, core::StrView applied_preset, core::StrView applied_aspect) const;
};

inline void WebDisplay::Describe(core::json::Writer& writer, core::StrView applied_preset,
                                 core::StrView applied_aspect) const {
    const bool aspect_ok = aspect.name == applied_aspect || aspect.name == kAuto.name;
    const bool preset_ok = policy_applied && applied_preset == request;
    writer.Key("rendererRevision").value(1u);
    writer.Key("requestedPreset").value(request).Key("requestedAspect").value(aspect.name);
    writer.Key("preset").value(applied_preset).Key("aspect").value(applied_aspect);
    writer.Key("renderMode").value(applied_preset == "vanilla" ? "vanilla" : "enhanced");
    writer.Key("presetApplied").value(preset_ok).Key("aspectApplied").value(aspect_ok);
    writer.Key("settingsApplied").value(preset_ok && aspect_ok);
    writer.Key("textureFilter").value(!vanilla && texture_filter);
    writer.Key("sceneLighting").value(!vanilla && scene_lighting);
    writer.Key("localLights").value(!vanilla && local_lights);
    writer.Key("lightShadows").value(!vanilla && local_lights && light_shadows);
    writer.Key("geometryPrecision").value(!vanilla && geometry_precision);
    writer.Key("waterEffects").value(!vanilla && water_effects);
}

struct WebCameraBasis {
    Vec3 eye{0.0f, 6.0f, 12.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    f32 focal_x = 1.5f;
    f32 focal_y = 2.0f;
    f32 near_plane = 0.1f;
    f32 far_plane = 120.0f;

    [[nodiscard]] static WebCameraBasis FromScene(const sim::SceneCamera& cam, u32 width, u32 height) noexcept {
        using core::math::Cross;
        using core::math::SafeNormalize;
        WebCameraBasis out{};
        // The scene module unprojects screen geometry with the camera quaternion. Recover the same axes here.
        const auto& q = cam.rotation;
        const core::Quat rotation{q.w, q.x, q.y, q.z};
        const bool identity =
            std::abs(q.x) < 1e-4f && std::abs(q.y) < 1e-4f && std::abs(q.z) < 1e-4f && std::abs(q.w - 1.0f) < 1e-4f;
        if (!identity && std::abs(core::math::LengthSq(rotation) - 1.0f) < 0.1f) {
            out.forward = core::math::Rotate(rotation, out.forward);
            out.right = core::math::Rotate(rotation, out.right);
            out.up = core::math::Rotate(rotation, out.up);
        } else {
            const f32 cp = std::cos(cam.angles.x);
            out.forward = {-std::sin(cam.angles.z) * cp, std::sin(cam.angles.x), -std::cos(cam.angles.z) * cp};
            out.right = SafeNormalize(Cross(out.forward, Vec3{0.0f, 1.0f, 0.0f}), Vec3{1.0f, 0.0f, 0.0f});
            out.up = Cross(out.right, out.forward);
        }
        const f32 dist = cam.distance > 0.05f ? cam.distance : 12.0f;

        out.eye = cam.target - out.forward * dist;
        const f32 aspect = static_cast<f32>(std::max(1u, width)) / static_cast<f32>(std::max(1u, height));
        out.focal_y = cam.focal_length > 0.1f ? cam.focal_length : 1.55f;
        out.focal_x = out.focal_y / std::max(0.25f, aspect);
        out.near_plane = std::max(0.05f, cam.near_plane);
        out.far_plane = std::max(out.near_plane + 1.0f, cam.far_plane);
        return out;
    }

    [[nodiscard]] bool Project(Vec3 world_pos, Vec3& out_ndc) const noexcept {
        const Vec3 view = ViewVector(world_pos - eye);
        if (view.z <= near_plane) return false;
        out_ndc.x = (view.x * focal_x) / view.z;
        out_ndc.y = (view.y * focal_y) / view.z;
        out_ndc.z = std::clamp((view.z - near_plane) / (far_plane - near_plane), 0.0f, 1.0f);
        return true;
    }

    [[nodiscard]] Vec3 ViewVector(Vec3 v) const noexcept {
        return {core::math::Dot(v, right), core::math::Dot(v, up), core::math::Dot(v, forward)};
    }

    [[nodiscard]] bool InView(Vec3 center, f32 radius) const noexcept {
        if (center.z < near_plane || center.z > far_plane) return false;
        // A lamp outside the frame can still illuminate a visible surface.
        const auto intersects = [&](f32 v, f32 focal) {
            return std::abs(v) * focal - center.z <= radius * std::sqrt(focal * focal + 1.0f);
        };
        return intersects(center.x, focal_x) && intersects(center.y, focal_y);
    }
};

struct WebVertex {
    Vec3 pos{};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec3 uv_row{};
};
static_assert(sizeof(WebVertex) == 40u);
static_assert(offsetof(WebVertex, pos) == 0u);
static_assert(offsetof(WebVertex, color) == 12u);
static_assert(offsetof(WebVertex, uv_row) == 28u);

// The physical canvas stays fixed. Map normalized overlays and projected meshes to the same content rectangle.
inline void FitWebVertices(core::MutSpan<WebVertex> vertices, const rhi::ScissorRect& area, core::UVec2 size) {
    if (!area.width) return;
    const core::Vec2 scale = core::Vec2{area.width, area.height} / core::Vec2{size};
    const core::Vec2 offset = core::Vec2{area.x, area.y} * 2.0f / core::Vec2{size} + scale - 1.0f;
    for (WebVertex& v : vertices) {
        v.pos.x = v.pos.x * scale.x + offset.x;
        v.pos.y = v.pos.y * scale.y - offset.y;
    }
}

// Keep the sampled frame ABI unchanged. Only a lit mesh needs the extra attribute.
struct WebLitVertex {
    WebVertex vertex;
    Vec4 normal_depth{0.0f}; // view normal divided by depth, reciprocal depth
};
static_assert(sizeof(WebLitVertex) == 56u && offsetof(WebLitVertex, normal_depth) == sizeof(WebVertex));

struct WebLamp {
    Vec4 position_radius{0.0f};
    Vec4 linear_rgb_intensity{0.0f};

    [[nodiscard]] static std::optional<WebLamp> Project(const sim::LocalLight& src, const WebCameraBasis& cam,
                                                        Vec4 view, f32 target_depth) noexcept {
        const f32 peak = std::max({src.r, src.g, src.b});
        if (!(peak > 0.0f && src.intensity > 0.0f)) return std::nullopt;
        Vec3 position{src.x, src.y, src.z};
        f32 radius = src.radius;
        if ((src.flags & ENGINE_LIGHT_FLAG_WORLD_SPACE) != 0u) {
            position = cam.ViewVector(position - cam.eye);
        } else {
            const f32 depth = (src.flags & ENGINE_LIGHT_FLAG_VIEW_DEPTH) != 0u ? src.z : target_depth;
            const f32 scale = depth * view.z;
            position = {(src.x - view.x) * scale, (view.y - src.y) * scale, depth};
            radius *= scale;
        }
        if (!(radius > 0.0f) || !std::isfinite(radius) || !cam.InView(position, radius)) return std::nullopt;
        // Match the native renderer's common energy limit without clipping individual color channels.
        constexpr f32 kMaxLightEnergy = 4.0f;
        const f32 scale = std::max(peak, 1.0f);
        const Vec3 rgb = Vec3{src.r, src.g, src.b} / scale;
        return WebLamp{{position, radius}, {rgb, std::min(src.intensity * scale, kMaxLightEnergy)}};
    }
};

struct WebLightBlock {
    static constexpr u32 kLimit = 8u;
    Vec4 view{}; // viewport center, reciprocal focal length in pixels, light count
    std::array<WebLamp, kLimit> lights{};

    [[nodiscard]] WebLightBlock ForWebGl(u32 height) const noexcept {
        // WebGL measures the pixel center from the bottom. Odd-height bars can differ by one pixel.
        auto result = *this;
        result.view.y = static_cast<f32>(height) - view.y;
        return result;
    }
};
static_assert(sizeof(WebLightBlock) == 17u * sizeof(Vec4));

struct WebGpuLighting {
    const WebLitVertex* vertices;
    const WebLightBlock* uniform;
};

struct WebCutout {
    const sim::SceneTexture* page = nullptr;
    core::Span<const u32> palette{};
    usize pitch = 0u;

    [[nodiscard]] static WebCutout Resolve(const sim::HostBridge& bridge, const sim::SceneMesh& mesh) noexcept {
        const auto& frame = bridge.frame;
        const auto tex = bridge.texture_cache.by_id.find(mesh.texture_id);
        if (tex == bridge.texture_cache.by_id.end() || tex->second >= frame.textures.size()) return {};
        const auto& page = frame.textures[tex->second];
        const auto layout = sim::TextureLayout(page);
        if (page.id != mesh.texture_id || !layout.byte_count || layout.byte_count != page.rgba8.size()) return {};
        if (page.format == contract::kTextureFormatRGBA8) {
            if (!page.nearest) return {};
            return {&page, {}, layout.pitch};
        }
        const auto pal = bridge.palette_cache.by_id.find(mesh.palette_id);
        if (pal == bridge.palette_cache.by_id.end() || pal->second >= frame.palettes.size()) return {};
        const auto& [id, colors] = frame.palettes[pal->second];
        const usize width = page.format == contract::kTextureFormatR8Indexed16 ? 16u : 256u;
        const usize start = mesh.palette_row * width;
        if (id != mesh.palette_id || start >= colors.size()) return {};
        return {&page, std::span{colors}.subspan(start, std::min(width, colors.size() - start)), layout.pitch};
    }

    [[nodiscard]] bool Covers(Vec2 uv) const noexcept {
        const auto texel = [](f32 value, u32 extent) {
            return std::min(extent - 1u, static_cast<u32>(std::clamp(value, 0.0f, 1.0f) * static_cast<f32>(extent)));
        };
        const usize x = texel(uv.x, page->width);
        const auto* row = page->rgba8.data() + pitch * texel(uv.y, page->height);
        if (palette.empty()) return std::to_integer<core::u8>(row[4u * x + 3u]) >= 128u;
        const auto index = std::to_integer<core::u8>(row[x]);
        return index < palette.size() && (palette[index] >> 24u) >= 128u;
    }
};

struct WebOcclusion {
    static constexpr u32 kSourceLimit = 3u;
    std::vector<u32> depth;
    core::UVec2 size{};
    Vec2 scale{};
    Vec2 clip_min{};
    Vec2 clip_max{};
    core::UVec2 occupied_min{};
    core::UVec2 occupied_max{};
    u32 sources = 0u;
    bool populated = false;

    void Reset() {
        depth.clear();
        sources = 0u;
        populated = false;
    }

    [[nodiscard]] bool Casts(const sim::SceneMesh& mesh, u32 flags) const noexcept {
        constexpr u32 kDepthFlags = contract::kDrawMetaFlagOccluder | contract::kDrawMetaFlagPainterDepth;
        return sources && (flags & kDepthFlags) == contract::kDrawMetaFlagOccluder && mesh.depth_write &&
               !mesh.semi_transparent && mesh.blend == sim::BlendMode::Alpha && !mesh.flash && mesh.texture_id;
    }

    void Prepare(core::UVec2 canvas, core::UVec2 area, const WebLightBlock& block);

    struct Corner {
        Vec2 p;
        Vec2 uv;
        f32 inv_z;
    };

    void Record(const WebCutout& cutout, core::Span<const WebVertex> src, core::Span<const WebLitVertex> lit) {
        if (!cutout.page || src.empty()) return;
        if (depth.empty()) depth.resize(static_cast<usize>(size.x) * TextureSize().y);
        const auto corner = [&](usize i) {
            return Corner{Vec2{src[i].pos} * scale + Vec2{size} * 0.5f, Vec2{src[i].uv_row}, lit[i].normal_depth.w};
        };
        for (usize i = 0u; i + 2u < src.size(); i += 3u) {
            if (src[i].color.w < 1.0f || src[i + 1u].color.w < 1.0f || src[i + 2u].color.w < 1.0f) continue;
            Rasterize(cutout, corner(i), corner(i + 1u), corner(i + 2u));
        }
    }

    void Rasterize(const WebCutout& cutout, Corner a, Corner b, Corner c);
    [[nodiscard]] core::UVec2 TextureSize() const noexcept { return {size.x, size.y + 1u}; }
    void Finish();
};

inline void WebOcclusion::Finish() {
    if (!populated) return;
    // The final texel of a separate row holds conservative normalized bounds for the shader.
    const auto lo = occupied_min * 255u / size;
    const auto hi = (occupied_max * 255u + size - 1u) / size;
    depth.back() = lo.x | (lo.y << 8u) | (hi.x << 16u) | (hi.y << 24u);
}

inline void WebOcclusion::Prepare(core::UVec2 canvas, core::UVec2 area, const WebLightBlock& block) {
    // Trace in logical pixels, aligned to the physical principal point even with odd letterboxing.
    constexpr u32 kLogicalHeight = 240u;
    const f32 center_x = block.view.x;
    const auto height = std::min(canvas.y, kLogicalHeight);
    const f32 width = std::round(2.0f * center_x * static_cast<f32>(height) / static_cast<f32>(canvas.y));
    size = {static_cast<u32>(std::clamp(width, 1.0f, 1024.0f)), height};
    occupied_min = size;
    occupied_max = {};
    const f32 ratio = static_cast<f32>(size.x) / (2.0f * center_x);
    scale = Vec2{area} * Vec2{0.5f, -0.5f} * ratio;
    // A ray to a lit receiver stays inside the projected light sphere. Bound
    // its silhouette by the two tangent slopes on each axis, plus a texel.
    const f32 focal = ratio / block.view.z;
    clip_min = Vec2{size};
    clip_max = {};
    for (u32 i = 0u; i < kSourceLimit; ++i) {
        if ((sources & (1u << i)) == 0u) continue;
        const auto& p = block.lights[i].position_radius;
        const f32 d = p.z * p.z - p.w * p.w;
        if (!(d > 0.0f)) {
            clip_min = {};
            clip_max = Vec2{size};
            break;
        }
        const Vec2 axis{p.x, -p.y};
        const Vec2 center = Vec2{size} * 0.5f + axis * (focal * p.z / d);
        const Vec2 extent = glm::sqrt(axis * axis + d) * (focal * p.w / d) + 1.0f;
        clip_min = glm::min(clip_min, center - extent);
        clip_max = glm::max(clip_max, center + extent);
    }
}

inline void WebOcclusion::Rasterize(const WebCutout& cutout, Corner a, Corner b, Corner c) {
    const auto cross = [](Vec2 u, Vec2 v) { return u.x * v.y - u.y * v.x; };
    const Vec2 ab = b.p - a.p;
    const Vec2 ac = c.p - a.p;
    const f32 area = cross(ab, ac);
    if (!std::isfinite(area) || std::abs(area) <= std::numeric_limits<f32>::epsilon()) return;
    const auto low = glm::max(clip_min, glm::min(a.p, glm::min(b.p, c.p)));
    const auto high = glm::min(clip_max, glm::max(a.p, glm::max(b.p, c.p)));
    if (high.x <= low.x || high.y <= low.y) return;
    const core::UVec2 begin{glm::clamp(glm::floor(low), Vec2{}, Vec2{size})};
    const core::UVec2 end{glm::clamp(glm::ceil(high), Vec2{}, Vec2{size})};
    occupied_min = glm::min(occupied_min, begin);
    occupied_max = glm::max(occupied_max, end);
    const f32 inverse_area = 1.0f / area;
    for (u32 y = begin.y; y < end.y; ++y) {
        for (u32 x = begin.x; x < end.x; ++x) {
            const Vec2 p = Vec2{x, y} + 0.5f - a.p;
            const f32 v = cross(p, ac) * inverse_area;
            const f32 w = cross(ab, p) * inverse_area;
            const f32 u = 1.0f - v - w;
            if (std::min({u, v, w}) < 0.0f || !cutout.Covers(a.uv * u + b.uv * v + c.uv * w)) continue;
            const f32 z = 1.0f / (a.inv_z * u + b.inv_z * v + c.inv_z * w);
            // RGB stores the high 24 bits of positive view depth. Alpha selects the source rays.
            depth[static_cast<usize>(y) * size.x + x] = (std::bit_cast<u32>(z) >> 8u) | (sources << 24u);
            populated = true;
        }
    }
}

struct WebLightFrame {
    WebLightBlock block;
    WebOcclusion occlusion;
    std::vector<WebLitVertex> vertices;
    WebGpuLighting gpu{};
    u32 count = 0u;

    void Begin(const WebCameraBasis& cam, const sim::RenderFrameOutput& frame, core::UVec2 size, rhi::ScissorRect area,
               const WebDisplay& display) {
        block = {};
        count = 0u;
        gpu = {};
        vertices.clear();
        occlusion.Reset();
        if (!frame.camera.active || display.vanilla) return;

        const core::UVec2 viewport{area.width, area.height};
        if (display.local_lights) Gather(cam, frame, viewport, display.light_shadows);
        block.view.x += static_cast<f32>(area.x);
        block.view.y += static_cast<f32>(area.y);
        if (occlusion.sources) occlusion.Prepare(size, viewport, block);
    }

    void Gather(const WebCameraBasis& cam, const sim::RenderFrameOutput& frame, core::UVec2 size, bool shadows);
    void Record(const WebCameraBasis& cam, usize first, std::array<const sim::SceneVertex*, 3u> triangle);
    void Finish(core::Span<const WebVertex> source);
};

inline void WebLightFrame::Gather(const WebCameraBasis& cam, const sim::RenderFrameOutput& frame, core::UVec2 size,
                                  bool shadows) {
    if (!frame.environment.hd_lighting || frame.local_lights.empty()) return;
    const f32 cx = static_cast<f32>(size.x) * 0.5f;
    const f32 cy = static_cast<f32>(size.y) * 0.5f;
    const f32 inv_focal = 1.0f / (cy * cam.focal_y);
    const f32 target_depth = core::math::Dot(frame.camera.target - cam.eye, cam.forward);
    block.view = {cx, cy, inv_focal, 0.0f};
    for (const bool persistent : {true, false}) {
        for (const auto& source : frame.local_lights) {
            if ((source.priority == ENGINE_LIGHT_PRIORITY_PERSISTENT_WORLD) != persistent) continue;
            const auto lamp = WebLamp::Project(source, cam, block.view, target_depth);
            if (!lamp) continue;
            // The native visibility pass traces the first three forward sources.
            if (shadows && count < WebOcclusion::kSourceLimit &&
                (persistent || (source.flags & ENGINE_LIGHT_FLAG_CASTS_SHADOW) != 0u))
                occlusion.sources |= 1u << count;
            block.lights[count++] = *lamp;
            block.view.w = static_cast<f32>(count);
            if (count == WebLightBlock::kLimit) return;
        }
    }
}

inline void WebLightFrame::Record(const WebCameraBasis& cam, usize first,
                                  std::array<const sim::SceneVertex*, 3u> triangle) {
    vertices.resize(first + triangle.size());
    for (usize i = 0u; i < triangle.size(); ++i) {
        const auto& v = *triangle[i];
        const f32 depth = core::math::Dot(v.position - cam.eye, cam.forward);
        vertices[first + i].normal_depth = Vec4{cam.ViewVector(v.normal), 1.0f} / depth;
    }
}

inline void WebLightFrame::Finish(core::Span<const WebVertex> source) {
    if (vertices.empty()) return;
    occlusion.Finish();
    vertices.resize(source.size());
    for (usize i = 0u; i < source.size(); ++i) vertices[i].vertex = source[i];
    gpu = {vertices.data(), &block};
}

struct WebDrawBatch {
    u32 first_vertex = 0u;
    u32 vertex_count = 0u;
    u32 blend_mode = 0u; // 0=Alpha, 1=Additive, 2=Subtractive, 3=QuarterAdditive
    u32 image = 0u;
    u64 texture_id = 0u;
    u64 palette_id = 0u;

    void Append(std::vector<WebDrawBatch>& batches) const {
        if (!batches.empty()) {
            auto& last = batches.back();
            if (last.blend_mode == blend_mode && last.texture_id == texture_id && last.palette_id == palette_id &&
                last.image == image && last.first_vertex + last.vertex_count == first_vertex) {
                last.vertex_count += vertex_count;
                return;
            }
        }
        batches.push_back(*this);
    }
};
static_assert(sizeof(WebDrawBatch) == 32u);

struct WebGpuTexture {
    const byte* pixels;
    u32 width;
    u32 height;
    u32 flags;
    u64 digest;
};

struct WebGpuDraw {
    u32 first;
    u32 count;
    u32 blend;
    u32 page;
    u32 palette;
};

struct WebGpuFrame {
    const WebVertex* vertices;
    const WebGpuDraw* draws;
    const WebGpuTexture* textures;
    u32 texture_count;
};

#if defined(__EMSCRIPTEN__)
static_assert(sizeof(WebGpuTexture) == 24u && sizeof(WebGpuDraw) == 20u && sizeof(WebGpuFrame) == 16u);
#endif

struct WebTexture {
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    u32 width = 0u;
    u32 height = 0u;
    bool indexed = false;
    bool compact_palette = false;
    enum class State { Unused, Requested, Ready };
    State state = State::Unused;
    std::vector<byte> snapshot;
    u64 digest = 0u;
    u32 gpu_slot = 0u;

    void Export(std::vector<WebGpuTexture>& table, core::ByteSpan bytes, const rhi::SamplerDesc& filter) {
        const u64 hash = ankerl::unordered_dense::detail::hash_bytes(bytes.data(), bytes.size());
        if (hash != digest || snapshot.size() != bytes.size()) {
            snapshot.assign(bytes.begin(), bytes.end());
            digest = hash;
        }
        const u32 flags = (filter.linear ? 1u : 0u) | (filter.repeat ? 2u : 0u) | (indexed ? 4u : 0u);
        table.push_back({snapshot.data(), width, height, flags, digest});
        gpu_slot = static_cast<u32>(table.size());
        state = State::Ready;
    }

    void Upload(rhi::Device& device, core::UVec2 size, bool is_indexed, core::ByteSpan bytes, rhi::SamplerHandle filter,
                std::vector<WebGpuTexture>* output) {
        const u64 pixels = u64{size.x} * size.y;
        if (pixels == 0u || pixels > bytes.size() || pixels * (is_indexed ? 1u : 4u) != bytes.size()) return;
        if (width != size.x || height != size.y || indexed != is_indexed) {
            if (texture) device.DestroyTexture(texture);
            texture = {};
        }
        width = size.x;
        height = size.y;
        indexed = is_indexed;
        sampler = filter;
        if (output) {
            Export(*output, bytes, device.GetSamplerDesc(filter).value_or(rhi::SamplerDesc{}));
            return;
        }
        if (!texture) {
            const auto format = indexed ? rhi::TextureFormat::R8Unorm : rhi::TextureFormat::RGBA8Unorm;
            texture = device.CreateTexture({width, height, 1u, format, "web_texture", false, true});
        }
        if (!texture) return;
        const bool ok = indexed ? device.UploadTextureR8(texture, bytes) : device.UploadTextureRgba8(texture, bytes);
        if (ok) state = State::Ready;
    }
};

struct WebTextures {
    using Map = ankerl::unordered_dense::map<u64, WebTexture>;
    Map pages;
    Map palettes;
    Map compact_palettes;
    Map images;
    WebTexture occlusion;
    std::array<rhi::SamplerHandle, 4u> samplers{};
    std::vector<byte> packed;
    std::vector<WebGpuTexture> gpu_textures;
    std::vector<WebGpuDraw> gpu_draws;
    bool webgpu = false;
    bool nearest_only = false;

    [[nodiscard]] rhi::SamplerHandle Sampler(rhi::Device& device, bool linear, bool repeat = false) {
        linear = linear && !nearest_only;
        auto& handle = samplers[static_cast<usize>(linear) + 2u * static_cast<usize>(repeat)];
        if (!handle) handle = device.CreateSampler({linear, repeat});
        return handle;
    }

    [[nodiscard]] core::ByteSpan PackRows(const sim::SceneTexture& page);
    struct Binding {
        const WebTexture* page = nullptr;
        const WebTexture* palette = nullptr;
    };
    [[nodiscard]] std::optional<Binding> Resolve(const WebDrawBatch& batch) const;
    void ExportDraws(core::Span<const WebDrawBatch> batches);
    void UploadPages(rhi::Device& device, const sim::RenderFrameOutput& frame);
    void UploadPalettes(rhi::Device& device, const sim::RenderFrameOutput& frame, Map& cache, u32 width);
    void UploadImages(rhi::Device& device, const sim::RenderFrameOutput& frame);
    void UploadOcclusion(rhi::Device& device, const WebOcclusion& map) {
        occlusion.state = WebTexture::State::Unused;
        if (!map.populated) return;
        const auto bytes = std::as_bytes(std::span{map.depth});
        const auto size = map.TextureSize();
        if (webgpu) {
            constexpr u32 kOccluderDepth = 8u;
            const auto digest = ankerl::unordered_dense::detail::hash_bytes(bytes.data(), bytes.size());
            gpu_textures.push_back({bytes.data(), size.x, size.y, kOccluderDepth, digest});
        } else {
            occlusion.Upload(device, size, false, bytes, Sampler(device, false), nullptr);
        }
    }
    void BindOcclusion(rhi::Device& device, rhi::CommandListHandle cmd) const {
        if (occlusion.state == WebTexture::State::Ready)
            (void)device.CmdBindFragmentSampler(cmd, occlusion.texture, occlusion.sampler, 2u);
    }
    void Sync(rhi::Device& device, const sim::RenderFrameOutput& frame, core::Span<const WebDrawBatch> batches);
    [[nodiscard]] bool Bind(rhi::Device& device, rhi::CommandListHandle cmd, const WebDrawBatch& batch) const;
    void Release(rhi::Device& device);
};

inline core::ByteSpan WebTextures::PackRows(const sim::SceneTexture& page) {
    const auto layout = sim::TextureLayout(page);
    if (layout.byte_count != page.rgba8.size()) return {};
    if (layout.row_bytes == layout.pitch) return page.rgba8;
    packed.resize(layout.row_bytes * page.height);
    for (usize y = 0u; y < page.height; ++y) {
        std::memcpy(packed.data() + y * layout.row_bytes, page.rgba8.data() + y * layout.pitch, layout.row_bytes);
    }
    return packed;
}

inline std::optional<WebTextures::Binding> WebTextures::Resolve(const WebDrawBatch& batch) const {
    if (batch.image == 0u && batch.texture_id == 0u) return Binding{};
    const auto& map = batch.image != 0u ? images : pages;
    const auto page = map.find(batch.image != 0u ? batch.image : batch.texture_id);
    if (page == map.end()) return std::nullopt;
    if (!page->second.indexed) return Binding{&page->second};
    const auto& cache = page->second.compact_palette ? compact_palettes : palettes;
    const auto clut = cache.find(batch.palette_id);
    if (clut == cache.end()) return std::nullopt;
    return Binding{&page->second, &clut->second};
}

inline void WebTextures::Sync(rhi::Device& device, const sim::RenderFrameOutput& frame,
                              core::Span<const WebDrawBatch> batches) {
    using State = WebTexture::State;
    gpu_textures.clear();
    gpu_draws.clear();
    for (auto* cache : {&images, &pages, &palettes, &compact_palettes}) {
        for (auto& [id, item] : *cache) item.state = State::Unused;
    }
    for (const auto& batch : batches) {
        if (batch.image != 0u) images[batch.image].state = State::Requested;
        if (batch.texture_id != 0u) pages[batch.texture_id].state = State::Requested;
    }
    UploadPages(device, frame);
    for (const auto& batch : batches) {
        if (batch.palette_id == 0u) continue;
        const auto page = pages.find(batch.texture_id);
        if (page == pages.end() || !page->second.indexed) continue;
        auto& cache = page->second.compact_palette ? compact_palettes : palettes;
        cache[batch.palette_id].state = State::Requested;
    }
    constexpr u32 kIndex8Colors = 256u;
    constexpr u32 kIndex4Colors = 16u;
    UploadPalettes(device, frame, palettes, kIndex8Colors);
    UploadPalettes(device, frame, compact_palettes, kIndex4Colors);
    UploadImages(device, frame);
    for (auto* cache : {&images, &pages, &palettes, &compact_palettes}) {
        for (auto it = cache->begin(); it != cache->end();) {
            if (it->second.state == State::Ready) {
                ++it;
            } else {
                if (it->second.texture) device.DestroyTexture(it->second.texture);
                it = cache->erase(it);
            }
        }
    }
    if (webgpu) ExportDraws(batches);
}

inline void WebTextures::UploadPages(rhi::Device& device, const sim::RenderFrameOutput& frame) {
    for (const auto& page : frame.textures) {
        auto dst = pages.find(page.id);
        if (dst == pages.end() || dst->second.state != WebTexture::State::Requested) continue;
        dst->second.compact_palette = page.format == contract::kTextureFormatR8Indexed16;
        const bool indexed = dst->second.compact_palette || page.format == contract::kTextureFormatR8Indexed;
        dst->second.Upload(device, {page.width, page.height}, indexed, PackRows(page),
                           Sampler(device, !page.nearest && !indexed), webgpu ? &gpu_textures : nullptr);
    }
}

inline void WebTextures::UploadPalettes(rhi::Device& device, const sim::RenderFrameOutput& frame, Map& cache,
                                        u32 width) {
    if (cache.empty()) return;
    for (const auto& [id, colors] : frame.palettes) {
        auto dst = cache.find(id);
        if (dst == cache.end() || dst->second.state != WebTexture::State::Requested || colors.empty()) continue;
        core::ByteSpan pixels = std::as_bytes(std::span{colors});
        const auto rows = static_cast<u32>(1u + (colors.size() - 1u) / width);
        if (colors.size() % width != 0u) {
            packed.assign(pixels.begin(), pixels.end());
            packed.resize(static_cast<usize>(rows) * width * sizeof(u32), byte{});
            pixels = packed;
        }
        dst->second.Upload(device, {width, rows}, false, pixels, Sampler(device, false),
                           webgpu ? &gpu_textures : nullptr);
    }
}

inline void WebTextures::UploadImages(rhi::Device& device, const sim::RenderFrameOutput& frame) {
    for (usize i = 0u; i < frame.images.size(); ++i) {
        auto dst = images.find(i + 1u);
        if (dst == images.end() || dst->second.state != WebTexture::State::Requested) continue;
        const auto& image = frame.images[i];
        const auto pixels = image.view.empty() ? core::ByteSpan{image.rgba} : image.view;
        dst->second.Upload(device, {image.width, image.height}, false, pixels,
                           Sampler(device, !image.pixel_art, image.repeat), webgpu ? &gpu_textures : nullptr);
    }
}

inline void WebTextures::ExportDraws(core::Span<const WebDrawBatch> batches) {
    for (const auto& batch : batches) {
        WebGpuDraw draw{batch.first_vertex, batch.vertex_count, batch.blend_mode, 0u, 0u};
        if (const auto binding = Resolve(batch)) {
            if (binding->page) draw.page = binding->page->gpu_slot;
            if (binding->palette) draw.palette = binding->palette->gpu_slot;
        } else {
            draw.count = 0u;
        }
        gpu_draws.push_back(draw);
    }
}

inline bool WebTextures::Bind(rhi::Device& device, rhi::CommandListHandle cmd, const WebDrawBatch& batch) const {
    const auto binding = Resolve(batch);
    if (!binding) return false;
    const auto bind = [&](const WebTexture* item, u32 slot) {
        return !item || device.CmdBindFragmentSampler(cmd, item->texture, item->sampler, slot);
    };
    return bind(binding->page, 0u) && bind(binding->palette, 1u);
}

inline void WebTextures::Release(rhi::Device& device) {
    if (occlusion.texture) device.DestroyTexture(occlusion.texture);
    occlusion = {};
    for (auto* cache : {&images, &pages, &palettes, &compact_palettes}) {
        for (auto& [id, item] : *cache) {
            if (item.texture) device.DestroyTexture(item.texture);
        }
        cache->clear();
    }
    for (auto& sampler : samplers) {
        if (sampler) device.DestroySampler(sampler);
        sampler = {};
    }
}

} // namespace web
