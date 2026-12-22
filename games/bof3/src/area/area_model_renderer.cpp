#include "area/area_render_internal.hpp"

namespace bof3::area_render_detail {
namespace {

constexpr Vec3 kModelLightDir{0.35f, 0.85f, 0.40f};
constexpr f32 kModelAmbientShade = 0.55f;
constexpr f32 kModelDiffuseShade = 0.45f;
constexpr u32 kOpaqueModelLayer = 2u;
constexpr u32 kSemiModelLayer = 3u;

std::vector<u32> bind_model_textures(sim::RenderFrameOutput& frame, const FieldMap& area) {
    std::vector<u32> ids(area.model_textures.size(), 0u);
    for (usize i = 0; i < area.model_textures.size(); ++i) {
        const auto& tex = area.model_textures[i];
        const ByteSpan span = !tex.view.empty() ? tex.view : ByteSpan(tex.rgba.data(), tex.rgba.size());
        ids[i] = bind_static_image(frame, tex.width, tex.height, span);
    }
    return ids;
}

void emit_model_quad(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads, const FieldCamera& camera,
                     const ViewportCanvas& canvas, const AreaModel& model, const AreaModelQuad& q,
                     const ModelInstance& inst, u32 texture, BlendMode blend) {
    std::array<Vec3, 4> world_verts{};
    for (usize j = 0; j < kQuadVertexCount; ++j) {
        world_verts[j] = inst.position + rotate_y_facing(q.vertices[j], inst.direction);
    }
    ProjectedQuad pq{};
    if (!project_quad(camera, canvas, world_verts, pq)) return;

    f32 shade = 1.0f;
    if (model.lit) {
        const Vec3 rn = rotate_y_facing(q.normal, inst.direction);
        const f32 ndotl = std::max(0.0f, rn.x * kModelLightDir.x + rn.y * kModelLightDir.y + rn.z * kModelLightDir.z);
        shade = kModelAmbientShade + kModelDiffuseShade * ndotl;
    }
    const Vec4 color{inst.tint.x * shade, inst.tint.y * shade, inst.tint.z * shade, inst.tint.w};
    const u32 layer = model.semi_transparent ? kSemiModelLayer : kOpaqueModelLayer;
    emit_quad_triangles(frame, semi_quads, pq, q.uv, color, layer, texture, blend, model.semi_transparent);
}

void emit_model_instance(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads, const FieldMap& area,
                         const FieldCamera& camera, const ViewportCanvas& canvas, Span<const u32> tex_ids,
                         const ModelInstance& inst, usize& emitted_models) {
    if (inst.model_index >= area.models.size()) return;
    const auto& model = area.models[inst.model_index];
    const BlendMode blend = blend_from_abr(model.semi_transparent, model.abr);
    ++emitted_models;
    for (const auto& q : model.quads) {
        if (q.texture >= tex_ids.size() || tex_ids[q.texture] == 0u) continue;
        emit_model_quad(frame, semi_quads, camera, canvas, model, q, inst, tex_ids[q.texture], blend);
    }
}

} // namespace

usize render_area_models(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads, const FieldMap& area,
                         const FieldCamera& camera, const ViewportCanvas& canvas, const FieldStory& story,
                         Span<const ModelInstance> extra_models) {
    if (area.models.empty() || area.model_textures.empty()) return 0u;
    const std::vector<u32> model_tex_ids = bind_model_textures(frame, area);
    usize emitted_models = 0u;
    for (const auto& placement : area.placements) {
        if (!placement.model_index.has_value() || !placement.active(story, area)) continue;
        const f32 y = sample_terrain_height(area.width, area.height, area.corner_heights, placement.position);
        const ModelInstance inst{*placement.model_index, Vec3{placement.position.x, y, placement.position.y},
                                 placement.direction};
        emit_model_instance(frame, semi_quads, area, camera, canvas, model_tex_ids, inst, emitted_models);
    }
    for (const auto& inst : extra_models) {
        emit_model_instance(frame, semi_quads, area, camera, canvas, model_tex_ids, inst, emitted_models);
    }
    return emitted_models;
}

} // namespace bof3::area_render_detail
