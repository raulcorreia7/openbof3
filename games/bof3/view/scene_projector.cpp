#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/view/scene_projector.hpp>
#include <engine/core/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace bof3::view {

namespace {

inline constexpr f32 kPi = 3.14159265358979323846f;
inline constexpr f32 kFixedToFloat = 1.0f / 65536.0f;
inline constexpr f32 kAngleUnitsToRad = (2.0f * kPi) / 4096.0f;
inline constexpr f32 kAlphaCutoutDefault = 0.5f;

// Canonical sRGB hues for all 18 Dragon Genes (vivid elemental/mystic palette, never pure white).
inline constexpr std::array<sdk::ColorRGBA, sim_rules::kDragonGeneCount> kDragonGeneHues{{
    {0.94f, 0.34f, 0.14f, 1.0f}, // 0: Flame
    {0.22f, 0.72f, 0.96f, 1.0f}, // 1: Frost
    {0.96f, 0.80f, 0.18f, 1.0f}, // 2: Thunder
    {0.42f, 0.24f, 0.78f, 1.0f}, // 3: Shadow
    {0.95f, 0.86f, 0.44f, 1.0f}, // 4: Radiance
    {0.24f, 0.80f, 0.46f, 1.0f}, // 5: Force
    {0.26f, 0.50f, 0.90f, 1.0f}, // 6: Defender
    {0.82f, 0.26f, 0.74f, 1.0f}, // 7: Eldritch
    {0.34f, 0.90f, 0.82f, 1.0f}, // 8: Miracle
    {0.68f, 0.48f, 0.24f, 1.0f}, // 9: Gross
    {0.58f, 0.78f, 0.24f, 1.0f}, // 10: Thorn
    {0.76f, 0.32f, 0.56f, 1.0f}, // 11: Reverse
    {0.72f, 0.28f, 0.86f, 1.0f}, // 12: Mutant
    {0.48f, 0.62f, 0.88f, 1.0f}, // 13: Unknown
    {0.88f, 0.48f, 0.78f, 1.0f}, // 14: Trance
    {0.56f, 0.42f, 0.48f, 1.0f}, // 15: Failure
    {0.30f, 0.84f, 0.68f, 1.0f}, // 16: Fusion
    {0.64f, 0.42f, 0.96f, 1.0f}, // 17: Infinity
}};

[[nodiscard]] Vec3 ToVec3(sdk::Float3 v) noexcept {
    return Vec3{v.x, v.y, v.z};
}

[[nodiscard]] sdk::Float3 FromVec3(Vec3 v) noexcept {
    return {v.x, v.y, v.z};
}

[[nodiscard]] Vec3 SafeNormalize(Vec3 v, Vec3 fallback) noexcept {
    const f32 len2 = ::core::math::LengthSq(v);
    if (len2 <= 1e-10f) return fallback;
    return v * (1.0f / std::sqrt(len2));
}

[[nodiscard]] Vec3 FallbackTangentForNormal(Vec3 n) noexcept {
    const Vec3 ref = std::fabs(n.y) < 0.95f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    return SafeNormalize(::core::math::Cross(ref, n), Vec3{1.0f, 0.0f, 0.0f});
}

[[nodiscard]] u64 MakeActorSpriteKeyHash(u32 area_id, u32 character_id, VisualActorRole role) noexcept {
    u64 h = 14695981039346656037ull;
    const auto mix = [&h](u64 v) noexcept {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(area_id);
    mix(character_id);
    mix(static_cast<u64>(role));
    return h;
}

[[nodiscard]] SurfaceMaterialSpec BuildTileMaterial(u8 cell_code, const EnhancementPolicy& policy) noexcept {
    SurfaceMaterialSpec mat{};
    const u8 high = static_cast<u8>(cell_code & 0xF0u);
    const bool pbr = policy.pbr_materials && !policy.IsVanilla();

    if (high == static_cast<u8>(sim_field::CellType::Hazard)) {
        mat.kind = SurfaceMaterialKind::Water;
        mat.srgb_albedo = {0.20f, 0.56f, 0.72f, 1.0f};
        mat.roughness = pbr ? 0.16f : 0.75f;
        mat.fresnel_sheen = pbr ? 0.30f : 0.0f;
        mat.ior = 1.33f;
        mat.render_class = static_cast<u8>(sdk::RenderClass::Water);
        mat.draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
    } else if (high == static_cast<u8>(sim_field::CellType::Solid) ||
               high == static_cast<u8>(sim_field::CellType::Prop) ||
               high == static_cast<u8>(sim_field::CellType::Counter)) {
        mat.kind = SurfaceMaterialKind::RaisedProp;
        mat.srgb_albedo = {0.58f, 0.54f, 0.48f, 1.0f};
        mat.roughness = pbr ? 0.64f : 0.80f;
        mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
        mat.draw_meta_flags = static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagOccluder);
    } else {
        mat.kind = SurfaceMaterialKind::Terrain;
        mat.srgb_albedo = {0.46f, 0.56f, 0.38f, 1.0f};
        mat.roughness = pbr ? 0.76f : 0.85f;
        mat.render_class = static_cast<u8>(sdk::RenderClass::Terrain);
        mat.draw_meta_flags = static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagGrounded);
    }

    mat.linear_albedo = SceneProjector::SrgbToLinear(mat.srgb_albedo);
    mat.metalness = 0.0f;
    mat.ao = 1.0f;
    return mat;
}

void AppendQuadWithTbn(ProjectedSceneFrame& out, const std::array<sdk::Float3, 4u>& pos,
                       const std::array<sdk::Float2, 4u>& uvs, sdk::ColorRGBA color) {
    const u32 base = static_cast<u32>(out.vertices.size());
    const Vec3 p0 = ToVec3(pos[0u]);
    const Vec3 n0 =
        SafeNormalize(::core::math::Cross(ToVec3(pos[1u]) - p0, ToVec3(pos[2u]) - p0), Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 n1 =
        SafeNormalize(::core::math::Cross(ToVec3(pos[2u]) - p0, ToVec3(pos[3u]) - p0), Vec3{0.0f, 1.0f, 0.0f});
    const sdk::Float3 avg_n = FromVec3(SafeNormalize(n0 + n1, Vec3{0.0f, 1.0f, 0.0f}));

    PbrVertexTangent tbn0{};
    SceneProjector::ComputeOrthonormalTbn(pos[0u], pos[1u], pos[2u], uvs[0u], uvs[1u], uvs[2u], avg_n, tbn0);
    PbrVertexTangent tbn1{};
    SceneProjector::ComputeOrthonormalTbn(pos[0u], pos[2u], pos[3u], uvs[0u], uvs[2u], uvs[3u], avg_n, tbn1);

    for (usize i = 0u; i < 4u; ++i) {
        out.vertices.push_back(sdk::MeshVertex{
            .position = pos[i],
            .uv = uvs[i],
            .color = color,
            .normal = avg_n,
        });
        out.tangents.push_back(i == 3u ? tbn1 : tbn0);
    }

    out.indices.push_back(base + 0u);
    out.indices.push_back(base + 1u);
    out.indices.push_back(base + 2u);
    out.indices.push_back(base + 0u);
    out.indices.push_back(base + 2u);
    out.indices.push_back(base + 3u);
}

void EmitPrismMesh(ProjectedSceneFrame& out, u64 draw_id, sdk::Float3 center, sdk::Float3 half_ext,
                   const SurfaceMaterialSpec& mat, bool is_occluder) {
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();

    const f32 x0 = center.x - half_ext.x;
    const f32 x1 = center.x + half_ext.x;
    const f32 y0 = center.y;
    const f32 y1 = center.y + half_ext.y * 2.0f;
    const f32 z0 = center.z - half_ext.z;
    const f32 z1 = center.z + half_ext.z;

    const std::array<sdk::Float2, 4u> uvs{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
    AppendQuadWithTbn(out, {{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}}, uvs, mat.srgb_albedo);

    ProjectedAreaMesh area_mesh{};
    area_mesh.draw_id = draw_id;
    area_mesh.vertex_offset = v_off;
    area_mesh.vertex_count = out.vertices.size() - v_off;
    area_mesh.index_offset = i_off;
    area_mesh.index_count = out.indices.size() - i_off;
    area_mesh.aabb_min = {x0, y0, z0};
    area_mesh.aabb_max = {x1, y1, z1};
    area_mesh.material = mat;
    area_mesh.is_occluder = is_occluder;
    area_mesh.casts_shadow = is_occluder;
    out.area_meshes.push_back(area_mesh);
}

[[nodiscard]] u8 ClassifyTileBucket(SurfaceMaterialKind kind) noexcept {
    if (kind == SurfaceMaterialKind::Water) return 2u;
    if (kind == SurfaceMaterialKind::RaisedProp) return 1u;
    return 0u;
}

void ExpandBounds(sdk::Float3& bmin, sdk::Float3& bmax, const std::array<sdk::Float3, 4u>& quad) noexcept {
    for (const sdk::Float3& p : quad) {
        bmin.x = std::min(bmin.x, p.x);
        bmin.y = std::min(bmin.y, p.y);
        bmin.z = std::min(bmin.z, p.z);
        bmax.x = std::max(bmax.x, p.x);
        bmax.y = std::max(bmax.y, p.y);
        bmax.z = std::max(bmax.z, p.z);
    }
}

void EmitTerrainBucket(const sim_field::FieldMapGrid& map, const EnhancementPolicy& policy, u8 bucket,
                       ProjectedSceneFrame& out) {
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();
    sdk::Float3 bmin{std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max()};
    sdk::Float3 bmax{std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(),
                     std::numeric_limits<f32>::lowest()};
    SurfaceMaterialSpec bucket_mat{};
    bool has_any = false;
    const f32 raise = (bucket == 1u) ? 0.85f : 0.0f;
    const std::array<sdk::Float2, 4u> uvs{{{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}}};

    const i32 total = static_cast<i32>(map.Width()) * static_cast<i32>(map.Height());
    const i32 width = static_cast<i32>(map.Width());
    for (i32 idx = 0; idx < total; ++idx) {
        const i32 cx = idx % width;
        const i32 cy = idx / width;
        const auto* tile = map.TileAt(cx, cy);
        if (tile == nullptr) continue;
        const SurfaceMaterialSpec mat = BuildTileMaterial(tile->code, policy);
        if (ClassifyTileBucket(mat.kind) != bucket) continue;
        if (!has_any) {
            bucket_mat = mat;
            has_any = true;
        }
        const f32 x0 = static_cast<f32>(cx) * kCellWorldSize;
        const f32 z0 = static_cast<f32>(cy) * kCellWorldSize;
        const std::array<sdk::Float3, 4u> quad{{
            {x0, static_cast<f32>(tile->corners[0u]) * kHeightUnitScale + raise, z0},
            {x0, static_cast<f32>(tile->corners[2u]) * kHeightUnitScale + raise, z0 + kCellWorldSize},
            {x0 + kCellWorldSize, static_cast<f32>(tile->corners[3u]) * kHeightUnitScale + raise, z0 + kCellWorldSize},
            {x0 + kCellWorldSize, static_cast<f32>(tile->corners[1u]) * kHeightUnitScale + raise, z0},
        }};
        AppendQuadWithTbn(out, quad, uvs, mat.srgb_albedo);
        ExpandBounds(bmin, bmax, quad);
    }

    if (!has_any) return;
    ProjectedAreaMesh mesh{};
    mesh.draw_id = 0x1000u + static_cast<u64>(out.area_id) * 16u + bucket;
    mesh.vertex_offset = v_off;
    mesh.vertex_count = out.vertices.size() - v_off;
    mesh.index_offset = i_off;
    mesh.index_count = out.indices.size() - i_off;
    mesh.aabb_min = bmin;
    mesh.aabb_max = bmax;
    mesh.material = bucket_mat;
    mesh.is_occluder = (bucket == 1u);
    mesh.casts_shadow = (bucket == 1u);
    out.area_meshes.push_back(mesh);
}

void FinalizeMeshDraws(ProjectedSceneFrame& out) {
    out.meshes.reserve(out.area_meshes.size());
    for (const auto& am : out.area_meshes) {
        sdk::MeshDraw md{};
        md.vertices = out.vertices.data() + am.vertex_offset;
        md.vertex_count = am.vertex_count;
        md.indices = out.indices.data() + am.index_offset;
        md.index_count = am.index_count;
        md.texture_id = am.material.albedo_tex_id;
        md.brightmap_id = am.material.emissive_tex_id;
        md.layer = (am.material.kind == SurfaceMaterialKind::Water) ? 2u : 1u;
        md.blend = sdk::kBlendAlpha;
        md.depth_test = true;
        md.depth_write = (am.material.kind != SurfaceMaterialKind::Water);
        out.meshes.push_back(md);

        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        meta.draw_id = am.draw_id;
        meta.render_class = am.material.render_class;
        meta.flags = am.material.draw_meta_flags;
        meta.support_y = am.aabb_min.y;
        meta.normal_tex_id = am.material.normal_tex_id;
        meta.orm_tex_id = am.material.orm_tex_id;
        meta.emissive_tex_id = am.material.emissive_tex_id;
        out.draw_metas.push_back(meta);
    }
}

[[nodiscard]] sdk::SpriteDraw MakeActorSpriteDraw(const ActorVisualSnapshot& actor, sdk::Float3 pos, sdk::Float2 size,
                                                  sdk::Float2 uv_min, sdk::Float2 uv_max, u32 layer, bool mirror_x,
                                                  f32 alpha_scale) noexcept {
    sdk::SpriteDraw sd{};
    sd.position = pos;
    sd.size = size;
    sd.pivot = {0.5f, 1.0f};
    sd.uv_min = uv_min;
    sd.uv_max = uv_max;
    sd.color = {actor.tint.r, actor.tint.g, actor.tint.b, std::clamp(actor.tint.a * alpha_scale, 0.0f, 1.0f)};
    sd.texture_id = actor.texture_id;
    sd.layer = layer;
    sd.blend = sdk::kBlendAlpha;
    sd.world_space = true;
    sd.mirror = mirror_x;
    sd.depth_test = true;
    sd.depth_write = true;
    sd.palette_id = actor.palette_id;
    sd.palette_row = actor.palette_row;
    sd.sprite_key_hash = actor.sprite_key_hash;
    sd.joint_u = actor.joint_u;
    sd.joint_v = actor.joint_v;
    sd.joint_size = actor.joint_size;
    sd.area_id = actor.area_id;
    return sd;
}

void EmitCompositionLayers(const ActorVisualSnapshot& curr, sdk::Float3 pos, sdk::Float2 base_size,
                           const modding::SpriteCompositionResult& comp, bool behind_pass, bool& inherit_shadow,
                           ProjectedSceneFrame& out) {
    for (const auto& layer : comp.layers) {
        if (layer.op == modding::SpriteCompositionOp::Suppress) continue;
        const bool is_behind = (layer.layer_order == modding::SpriteLayerOrder::Behind);
        if (is_behind != behind_pass) continue;
        const sdk::Float3 lpos{pos.x + layer.stitched_x * 0.03125f, pos.y + layer.stitched_y * 0.03125f,
                               pos.z + layer.z_bias * 0.01f};
        const sdk::Float2 lsize{base_size.x * layer.scale_x, base_size.y * layer.scale_y};
        out.sprites.push_back(MakeActorSpriteDraw(curr, lpos, lsize, {layer.uv_min_x, layer.uv_min_y},
                                                  {layer.uv_max_x, layer.uv_max_y}, behind_pass ? 10u : 12u,
                                                  layer.flip_x, layer.alpha));
        if (!layer.material.inherit_shadow) inherit_shadow = false;
    }
}

void ProjectSingleActor(const ActorVisualSnapshot& curr, const ActorVisualSnapshot* prev,
                        const SceneProjectionInput& input, bool use_comp, f32 interp_t, Vec3 camera_pos,
                        Span<const modding::SpriteJointBox> present_joints, ProjectedSceneFrame& out) {
    const Vec3 curr_pos = ToVec3(curr.position);
    const sdk::Float3 pos =
        prev != nullptr ? FromVec3(::core::math::Lerp(ToVec3(prev->position), curr_pos, interp_t)) : curr.position;
    const f32 ground_y =
        prev != nullptr ? (prev->ground_y + (curr.ground_y - prev->ground_y) * interp_t) : curr.ground_y;

    modding::SpriteCompositionResult comp{};
    if (use_comp && input.sprite_extensions != nullptr) {
        modding::SpriteCompositionInput cin{};
        cin.area_id = curr.area_id;
        cin.parent_joint = modding::SpriteJointBox{curr.joint_u, curr.joint_v, curr.joint_size};
        cin.present_joints = present_joints;
        cin.parent_width = curr.half_width * 2.0f;
        cin.parent_height = curr.half_height * 2.0f;
        cin.parent_flip_x = curr.mirror_x;
        cin.anim_time_sec = input.anim_time_sec;
        cin.high_res = true;
        comp = input.sprite_extensions->ResolveComposition(cin);
    }

    const usize first_sprite = out.sprites.size();
    const sdk::Float2 base_size{curr.half_width * 2.0f, curr.half_height * 2.0f};
    bool inherit_shadow = true;

    EmitCompositionLayers(curr, pos, base_size, comp, true, inherit_shadow, out);
    if (!comp.suppress_parent) {
        out.sprites.push_back(
            MakeActorSpriteDraw(curr, pos, base_size, {0.0f, 0.0f}, {1.0f, 1.0f}, 11u, curr.mirror_x, 1.0f));
    }
    EmitCompositionLayers(curr, pos, base_size, comp, false, inherit_shadow, out);

    ProjectedBillboardActor bb{};
    bb.entity_id = curr.entity_id;
    bb.role = curr.role;
    bb.position = pos;
    bb.ground_y = ground_y;
    bb.half_width = curr.half_width;
    bb.half_height = curr.half_height;
    bb.billboard_normal = SceneProjector::ComputeBillboardLightingNormal(FromVec3(ToVec3(pos) - camera_pos), 0.25f);
    bb.texture_id = curr.texture_id;
    bb.sprite_key_hash = curr.sprite_key_hash;
    bb.first_sprite_index = first_sprite;
    bb.sprite_count = out.sprites.size() - first_sprite;
    bb.composition_layer_count = comp.layers.size();
    bb.parent_suppressed = comp.suppress_parent;
    bb.inherit_shadow = inherit_shadow;
    bb.grounded = curr.grounded;
    bb.alpha_cutout_threshold = kAlphaCutoutDefault;
    out.billboard_actors.push_back(bb);

    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    meta.draw_id = curr.entity_id;
    meta.render_class = static_cast<u8>(sdk::RenderClass::Actor);
    meta.flags = curr.grounded ? static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagGrounded)
                               : sdk::kDrawMetaFlagNoBloom;
    meta.support_y = ground_y;
    out.draw_metas.push_back(meta);
}

void ProjectActorsWithComposition(const SceneProjectionInput& input, const EnhancementPolicy& policy, f32 interp_t,
                                  Vec3 camera_pos, ProjectedSceneFrame& out) {
    if (input.curr_snapshot == nullptr) return;
    const bool use_comp = policy.sprite_composition && !policy.IsVanilla();

    std::vector<modding::SpriteJointBox> present_joints{};
    present_joints.reserve(input.curr_snapshot->actors.size());
    for (const auto& a : input.curr_snapshot->actors) {
        if (a.visible) present_joints.push_back(modding::SpriteJointBox{a.joint_u, a.joint_v, a.joint_size});
    }

    for (const auto& curr : input.curr_snapshot->actors) {
        if (!curr.visible) continue;
        const ActorVisualSnapshot* prev = nullptr;
        if (input.prev_snapshot != nullptr) {
            const auto it = std::find_if(
                input.prev_snapshot->actors.begin(), input.prev_snapshot->actors.end(),
                [id = curr.entity_id](const ActorVisualSnapshot& a) noexcept { return a.entity_id == id; });
            if (it != input.prev_snapshot->actors.end()) prev = &(*it);
        }
        ProjectSingleActor(curr, prev, input, use_comp, interp_t, camera_pos, present_joints, out);
    }
}

void CaptureBattleActors(const sim_battle::BattleState& battle, SceneActorStateSnapshot& snap) {
    for (const auto& c : battle.combatants) {
        if (!c.active || c.escaped) continue;
        const bool large_silhouette = c.is_boss || c.IsDragonForm();
        const f32 lane = static_cast<f32>(c.slot % 4u) * 1.8f - 2.7f;
        ActorVisualSnapshot av{};
        av.entity_id = 0xB000u + c.slot;
        av.slot = c.slot;
        av.character_id = c.character_id;
        av.role = c.IsPlayer() ? VisualActorRole::PartyMember
                               : (c.is_boss ? VisualActorRole::BattleBoss : VisualActorRole::BattleEnemy);
        av.visible = c.IsAlive();
        av.is_dragon_form = c.IsDragonForm();
        av.dragon_form_id = c.dragon.form_id;
        av.position = c.IsPlayer() ? sdk::Float3{-2.4f, 0.0f, lane} : sdk::Float3{2.4f, 0.0f, lane};
        av.half_width = large_silhouette ? 0.95f : 0.45f;
        av.half_height = large_silhouette ? 1.65f : 0.95f;
        av.area_id = battle.area_id;
        av.texture_id = 0x4000u + c.character_id;
        av.sprite_key_hash = MakeActorSpriteKeyHash(av.area_id, av.character_id, av.role);
        av.joint_u = static_cast<u16>((c.character_id & 7u) * 32u);
        snap.actors.push_back(av);
    }
}

void CaptureFishingActors(const sim_minigames::FishingState& fishing, SceneActorStateSnapshot& snap) {
    ActorVisualSnapshot angler{};
    angler.entity_id = 0xF001u;
    angler.role = VisualActorRole::FishingActor;
    angler.area_id = snap.area_id;
    angler.texture_id = 0x5001u;
    angler.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, 0u, VisualActorRole::FishingActor);
    snap.actors.push_back(angler);

    ActorVisualSnapshot lure{};
    lure.entity_id = 0xF002u;
    lure.role = VisualActorRole::FishingLure;
    lure.position = {static_cast<f32>(fishing.lure.pos_x) * kFixedToFloat, 0.05f,
                     static_cast<f32>(fishing.lure.pos_y) * kFixedToFloat};
    lure.half_width = 0.18f;
    lure.half_height = 0.18f;
    lure.area_id = snap.area_id;
    lure.texture_id = 0x5002u;
    lure.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, 1u, VisualActorRole::FishingLure);
    snap.actors.push_back(lure);

    for (usize i = 0u; i < fishing.pond_fish.size(); ++i) {
        const auto& f = fishing.pond_fish[i];
        if (!f.active) continue;
        ActorVisualSnapshot fv{};
        fv.entity_id = 0xF100u + static_cast<u64>(i);
        fv.slot = static_cast<u32>(i);
        fv.character_id = f.species_index;
        fv.role = VisualActorRole::FishingFish;
        fv.position = {static_cast<f32>(f.pos_x) * kFixedToFloat,
                       -static_cast<f32>(f.depth_z) * kHeightUnitScale * 0.25f,
                       static_cast<f32>(f.pos_y) * kFixedToFloat};
        fv.ground_y = fv.position.y;
        fv.half_width = 0.35f;
        fv.half_height = 0.22f;
        fv.area_id = snap.area_id;
        fv.texture_id = 0x5100u + f.species_index;
        fv.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, f.species_index, VisualActorRole::FishingFish);
        snap.actors.push_back(fv);
    }
}

void CaptureFieldActors(const sim_field::FieldEngine& field, SceneActorStateSnapshot& snap) {
    for (const auto& pm : field.PartyMembers()) {
        if (pm.hidden || pm.offscreen) continue;
        const bool airborne = pm.motion_mode == sim_field::MemberMotionMode::Jumping ||
                              pm.motion_mode == sim_field::MemberMotionMode::Falling;
        ActorVisualSnapshot av{};
        av.entity_id = 0x100u + pm.slot;
        av.slot = pm.slot;
        av.character_id = pm.character_id;
        av.role = VisualActorRole::PartyMember;
        av.facing = pm.facing;
        av.mirror_x = (pm.facing == static_cast<u8>(sim_field::Facing::Left) ||
                       pm.facing == static_cast<u8>(sim_field::Facing::UpLeft) ||
                       pm.facing == static_cast<u8>(sim_field::Facing::DownLeft));
        av.position = {static_cast<f32>(pm.x_fixed) * kFixedToFloat, static_cast<f32>(pm.PosZInt()) * kHeightUnitScale,
                       static_cast<f32>(pm.y_fixed) * kFixedToFloat};
        av.ground_y = static_cast<f32>(field.Map().SampleHeight(pm.x_fixed, pm.y_fixed, pm.height_offset_enabled)) *
                      kHeightUnitScale;
        av.grounded = !airborne;
        av.area_id = snap.area_id;
        av.texture_id = 0x2000u + pm.character_id;
        av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, pm.character_id, av.role);
        av.joint_u = static_cast<u16>((pm.character_id & 7u) * 32u);
        snap.actors.push_back(av);
    }

    for (const auto& act : field.Actors().Values()) {
        if (!act.InUse() || act.IsHidden()) continue;
        ActorVisualSnapshot av{};
        av.entity_id = 0x2000u + act.slot_index;
        av.slot = act.slot_index;
        av.character_id = act.character_id;
        av.role = act.is_party_actor ? VisualActorRole::PartyMember : VisualActorRole::FieldNpc;
        av.facing = act.direction;
        av.mirror_x = (act.mirror != 0u);
        av.position = {static_cast<f32>(act.x_fixed) * kFixedToFloat,
                       static_cast<f32>(act.PosZInt()) * kHeightUnitScale,
                       static_cast<f32>(act.y_fixed) * kFixedToFloat};
        av.ground_y = static_cast<f32>(field.Map().SampleHeight(act.x_fixed, act.y_fixed, false)) * kHeightUnitScale;
        av.grounded = std::fabs(av.position.y - av.ground_y) <= 0.12f;
        av.half_width = act.half_width > 0 ? static_cast<f32>(act.half_width) * 0.015625f : 0.45f;
        av.half_height = act.half_height > 0 ? static_cast<f32>(act.half_height) * 0.015625f : 0.90f;
        av.area_id = snap.area_id;
        av.texture_id = 0x3000u + act.scene_record_id;
        av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, act.scene_record_id, av.role);
        av.joint_u = static_cast<u16>((act.scene_record_id & 7u) * 32u);
        av.joint_v = 32u;
        snap.actors.push_back(av);
    }
}

void PopulateCameraAndEnvironment(const SceneProjectionInput& input, const EnhancementPolicy& policy, bool can_interp,
                                  f32 interp_t, ProjectedSceneFrame& out, Vec3& out_cam_pos) {
    Vec3 cam_target{0.0f, 0.0f, 0.0f};
    Vec3 cam_angles{-0.52f, 0.0f, 0.785398f};
    f32 cam_dist = 12.0f;
    if (input.curr_snapshot != nullptr) {
        cam_target = can_interp ? ::core::math::Lerp(ToVec3(input.prev_snapshot->camera_target),
                                                     ToVec3(input.curr_snapshot->camera_target), interp_t)
                                : ToVec3(input.curr_snapshot->camera_target);
        cam_angles = can_interp ? ::core::math::Lerp(ToVec3(input.prev_snapshot->camera_angles),
                                                     ToVec3(input.curr_snapshot->camera_angles), interp_t)
                                : ToVec3(input.curr_snapshot->camera_angles);
        cam_dist = can_interp
                       ? (input.prev_snapshot->camera_distance +
                          (input.curr_snapshot->camera_distance - input.prev_snapshot->camera_distance) * interp_t)
                       : input.curr_snapshot->camera_distance;
    }

    out.camera.target = FromVec3(cam_target);
    out.camera.angles = FromVec3(cam_angles);
    out.camera.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    out.camera.distance = cam_dist;
    out.camera.focal_length = 256.0f;
    out.camera.near_plane = 0.5f;
    out.camera.far_plane = 120.0f;
    out.camera.cut_epoch = out.cut_epoch;
    out.camera.allow_widescreen = out.widescreen_active;

    const bool vanilla = policy.IsVanilla();
    const f32 sun_angle = std::clamp(input.time_of_day, 0.0f, 1.0f) * kPi;
    // White-balanced neutral ambient/sun (<= 0.04 max channel deviation) and zero clear-weather fog.
    out.environment.clear_color =
        input.interior ? sdk::ColorRGBA{0.04f, 0.04f, 0.05f, 1.0f} : sdk::ColorRGBA{0.24f, 0.25f, 0.27f, 1.0f};
    out.environment.ambient_color =
        input.interior ? sdk::ColorRGBA{0.30f, 0.30f, 0.31f, 1.0f} : sdk::ColorRGBA{0.42f, 0.42f, 0.43f, 1.0f};
    out.environment.sun_direction =
        FromVec3(SafeNormalize(Vec3{std::cos(sun_angle) * 0.72f, 0.85f, 0.38f}, Vec3{0.35f, 0.85f, 0.39f}));
    out.environment.sun_color = {1.00f, 0.99f, 0.97f, 1.0f};
    out.environment.weather_kind = 0u;
    out.environment.weather_intensity = 0.0f;
    out.environment.time_of_day = input.time_of_day;
    out.environment.tonemap = (!vanilla && policy.hd_lighting) ? static_cast<u8>(sdk::kTonemapPbrNeutral)
                                                               : static_cast<u8>(sdk::kTonemapOriginal);
    out.environment.interior = input.interior;
    out.environment.widescreen_mode = out.widescreen_active ? 1u : 0u;
    out.environment.hd_lighting = policy.hd_lighting && !vanilla;
    out.environment.presentation_phase = static_cast<u8>(input.phase);
    out.environment.warp_epoch = out.cut_epoch;

    out_cam_pos = {
        cam_target.x - std::sin(cam_angles.z) * cam_dist,
        cam_target.y + std::fabs(std::sin(cam_angles.x)) * cam_dist,
        cam_target.z + std::cos(cam_angles.z) * cam_dist,
    };
}

} // namespace

SceneActorStateSnapshot SceneProjector::CaptureActors(const sim_field::FieldEngine& field,
                                                      const sim_battle::BattleState* battle,
                                                      const sim_minigames::FishingState* fishing,
                                                      sim_world::GamePhase phase, u64 tick, u64 cut_epoch) {
    SceneActorStateSnapshot snap{};
    snap.tick = tick;
    snap.cut_epoch = cut_epoch;
    snap.area_id = field.CurrentAreaId();

    const auto& cam = field.Camera().State();
    snap.camera_target = {static_cast<f32>(cam.scroll_x_fixed) * kFixedToFloat,
                          static_cast<f32>(cam.height) * kHeightUnitScale,
                          static_cast<f32>(cam.scroll_y_fixed) * kFixedToFloat};
    snap.camera_angles = {static_cast<f32>(cam.angle.vx) * kAngleUnitsToRad,
                          static_cast<f32>(cam.angle.vy) * kAngleUnitsToRad,
                          static_cast<f32>(cam.angle.vz) * kAngleUnitsToRad};
    snap.camera_distance = 12.0f + static_cast<f32>(cam.offset_z) * 0.01f;

    if (phase == sim_world::GamePhase::Battle && battle != nullptr && !battle->combatants.empty()) {
        CaptureBattleActors(*battle, snap);
    } else if (phase == sim_world::GamePhase::Fishing && fishing != nullptr) {
        CaptureFishingActors(*fishing, snap);
    } else {
        CaptureFieldActors(field, snap);
    }
    return snap;
}

sdk::Float3 SceneProjector::SrgbToLinear(sdk::ColorRGBA srgb) noexcept {
    const auto to_lin = [](f32 c) noexcept -> f32 { return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f); };
    return {to_lin(srgb.r), to_lin(srgb.g), to_lin(srgb.b)};
}

SurfaceMaterialSpec SceneProjector::BuildChrysmMaterial(bool broken_shard, const EnhancementPolicy& policy) noexcept {
    SurfaceMaterialSpec mat{};
    mat.kind = SurfaceMaterialKind::ChrysmCrystal;
    // Vivid amethyst-violet hue (~277 deg): strong B and R, low G, zero white washout.
    mat.srgb_albedo =
        broken_shard ? sdk::ColorRGBA{0.62f, 0.25f, 0.90f, 1.0f} : sdk::ColorRGBA{0.58f, 0.22f, 0.88f, 1.0f};
    mat.linear_albedo = SrgbToLinear(mat.srgb_albedo);
    mat.metalness = 0.0f;
    mat.ao = 1.0f;
    mat.emissive_rgb = {0.0f, 0.0f, 0.0f};
    mat.emissive_intensity = 0.0f;
    mat.reactivity = 0.0f;
    mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);

    if (policy.pbr_materials && !policy.IsVanilla()) {
        mat.roughness = broken_shard ? 0.16f : 0.12f;
        mat.fresnel_sheen = broken_shard ? 0.72f : 0.88f;
        mat.ior = 1.54f;
        mat.draw_meta_flags = static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagOccluder);
    } else {
        mat.roughness = 0.80f;
        mat.fresnel_sheen = 0.0f;
        mat.ior = 1.50f;
        mat.draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
    }
    return mat;
}

SurfaceMaterialSpec SceneProjector::BuildDragonGeneMaterial(u8 gene_id, f32 reactivity,
                                                            const EnhancementPolicy& policy) noexcept {
    SurfaceMaterialSpec mat{};
    mat.kind = SurfaceMaterialKind::DragonGene;
    const usize idx = static_cast<usize>(gene_id) % kDragonGeneHues.size();
    mat.srgb_albedo = kDragonGeneHues[idx];
    mat.linear_albedo = SrgbToLinear(mat.srgb_albedo);
    mat.ao = 1.0f;
    mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);

    if (policy.pbr_materials && !policy.IsVanilla()) {
        const f32 react = std::clamp(reactivity, 0.0f, 1.0f);
        const f32 peak = std::max({mat.linear_albedo.x, mat.linear_albedo.y, mat.linear_albedo.z, 1e-4f});
        mat.roughness = 0.18f;
        mat.metalness = 0.05f;
        mat.fresnel_sheen = 0.35f;
        mat.ior = 1.62f;
        mat.reactivity = react;
        mat.emissive_intensity = react * kDefaultMaxDragonGeneEmissive;
        mat.emissive_rgb = {mat.linear_albedo.x / peak, mat.linear_albedo.y / peak, mat.linear_albedo.z / peak};
        mat.draw_meta_flags = sdk::kDrawMetaFlagOccluder;
    } else {
        mat.roughness = 0.80f;
        mat.metalness = 0.0f;
        mat.fresnel_sheen = 0.0f;
        mat.ior = 1.50f;
        mat.reactivity = 0.0f;
        mat.emissive_rgb = {0.0f, 0.0f, 0.0f};
        mat.emissive_intensity = 0.0f;
        mat.draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
    }
    return mat;
}

sdk::Float3 SceneProjector::ComputeBillboardLightingNormal(const sdk::Float3& camera_to_actor,
                                                           f32 vertical_bias) noexcept {
    const Vec3 toward_cam = SafeNormalize(Vec3{-camera_to_actor.x, 0.0f, -camera_to_actor.z}, Vec3{0.0f, 0.0f, 1.0f});
    const f32 vb = std::clamp(vertical_bias, -0.5f, 0.75f);
    return FromVec3(SafeNormalize(Vec3{toward_cam.x, vb, toward_cam.z}, Vec3{0.0f, 0.25f, 0.968246f}));
}

void SceneProjector::ComputeOrthonormalTbn(const sdk::Float3& p0, const sdk::Float3& p1, const sdk::Float3& p2,
                                           const sdk::Float2& uv0, const sdk::Float2& uv1, const sdk::Float2& uv2,
                                           const sdk::Float3& normal, PbrVertexTangent& out_tbn) noexcept {
    const Vec3 n = SafeNormalize(ToVec3(normal), Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 e1 = ToVec3(p1) - ToVec3(p0);
    const Vec3 e2 = ToVec3(p2) - ToVec3(p0);
    const f32 du1 = uv1.x - uv0.x;
    const f32 dv1 = uv1.y - uv0.y;
    const f32 du2 = uv2.x - uv0.x;
    const f32 dv2 = uv2.y - uv0.y;
    const f32 det = du1 * dv2 - du2 * dv1;

    Vec3 raw_t{};
    Vec3 raw_b{};
    if (std::fabs(det) > 1e-8f) {
        const f32 inv = 1.0f / det;
        raw_t = (e1 * dv2 - e2 * dv1) * inv;
        raw_b = (e2 * du1 - e1 * du2) * inv;
    } else {
        raw_t = FallbackTangentForNormal(n);
        raw_b = SafeNormalize(::core::math::Cross(n, raw_t), Vec3{0.0f, 0.0f, 1.0f});
    }

    const Vec3 t = SafeNormalize(raw_t - n * ::core::math::Dot(n, raw_t), FallbackTangentForNormal(n));
    const Vec3 cross_nt = ::core::math::Cross(n, t);
    const f32 sign = (::core::math::Dot(cross_nt, raw_b) < 0.0f) ? -1.0f : 1.0f;
    const Vec3 b = SafeNormalize(cross_nt * sign, Vec3{0.0f, 0.0f, 1.0f});

    out_tbn.tangent_and_sign = {t.x, t.y, t.z, sign};
    out_tbn.bitangent = FromVec3(b);
}

ProjectedSceneFrame SceneProjector::Project(const SceneProjectionInput& input, const EnhancementPolicy& policy) const {
    ProjectedSceneFrame out{};
    const bool vanilla = policy.IsVanilla();
    out.vanilla_bypass = vanilla;
    out.viewport_width = input.viewport_width > 0u ? input.viewport_width : 320u;
    out.viewport_height = input.viewport_height > 0u ? input.viewport_height : 240u;
    out.widescreen_active = policy.widescreen && !vanilla && (out.viewport_width * 3u > out.viewport_height * 4u);
    out.target_refresh_hz = vanilla ? 60u : std::max(policy.target_refresh_hz, 60u);

    const bool can_interp = !vanilla && policy.subtick_interpolation && input.prev_snapshot != nullptr &&
                            input.curr_snapshot != nullptr &&
                            input.prev_snapshot->cut_epoch == input.curr_snapshot->cut_epoch;
    out.interpolation_alpha = can_interp ? std::clamp(input.alpha, 0.0, 1.0) : 1.0;
    out.subtick_interpolated = can_interp;

    if (input.curr_snapshot != nullptr) {
        out.tick = input.curr_snapshot->tick;
        out.cut_epoch = input.curr_snapshot->cut_epoch;
        out.area_id = input.curr_snapshot->area_id;
    } else if (input.field != nullptr) {
        out.area_id = input.field->CurrentAreaId();
    }

    Vec3 cam_pos{};
    PopulateCameraAndEnvironment(input, policy, can_interp, static_cast<f32>(out.interpolation_alpha), out, cam_pos);

    if (input.field != nullptr && !input.field->Map().Empty()) {
        for (u8 bucket = 0u; bucket < 3u; ++bucket) {
            EmitTerrainBucket(input.field->Map(), policy, bucket, out);
        }
    }

    for (const auto& prop : input.chrysm_props) {
        SurfaceMaterialSpec mat = BuildChrysmMaterial(prop.broken_shard, policy);
        mat.albedo_tex_id = prop.albedo_tex_id;
        mat.normal_tex_id = prop.normal_tex_id;
        EmitPrismMesh(out, prop.entity_id, prop.position, prop.half_extents, mat, true);
    }

    for (const auto& prop : input.dragon_gene_props) {
        SurfaceMaterialSpec mat = BuildDragonGeneMaterial(prop.gene_id, prop.reactivity, policy);
        mat.albedo_tex_id = prop.albedo_tex_id;
        mat.normal_tex_id = prop.normal_tex_id;
        EmitPrismMesh(out, prop.entity_id, prop.position, {prop.radius, prop.radius, prop.radius}, mat, true);
        if (!vanilla && policy.hd_lighting && mat.emissive_intensity > 1e-4f) {
            out.local_lights.push_back(sdk::LocalLight{
                .x = prop.position.x,
                .y = prop.position.y + prop.radius,
                .z = prop.position.z,
                .radius = std::max(prop.radius * 5.0f, 1.5f),
                .r = mat.emissive_rgb.x,
                .g = mat.emissive_rgb.y,
                .b = mat.emissive_rgb.z,
                .intensity = std::min(mat.emissive_intensity * 0.85f, 0.45f),
                .priority = sdk::kLightPrioritySecondaryAccent,
                .flags = 0u,
            });
        }
    }

    FinalizeMeshDraws(out);
    ProjectActorsWithComposition(input, policy, static_cast<f32>(out.interpolation_alpha), cam_pos, out);
    return out;
}

bool SceneProjector::SubmitToRender(const sdk::HostServiceTable& services,
                                    const ProjectedSceneFrame& frame) const noexcept {
    if (!sdk::SupportsRender(&services)) return false;
    const auto* r = services.render;
    void* host = services.host;
    bool ok = (r->set_camera == nullptr || r->set_camera(host, &frame.camera));
    ok = (r->set_environment == nullptr || r->set_environment(host, &frame.environment)) && ok;
    if (r->draw_meshes != nullptr && !frame.meshes.empty()) {
        ok = r->draw_meshes(host, frame.meshes.data(), frame.meshes.size()) && ok;
    }
    if (r->draw_sprites != nullptr && !frame.sprites.empty()) {
        ok = r->draw_sprites(host, frame.sprites.data(), frame.sprites.size()) && ok;
    }
    if (sdk::SupportsDrawMeta(&services) && !frame.draw_metas.empty()) {
        ok = r->submit_draw_meta(host, frame.draw_metas.data(), frame.draw_metas.size()) && ok;
    }
    if (sdk::SupportsLocalLights(&services) && !frame.local_lights.empty()) {
        ok = sdk::SubmitLocalLights(&services, frame.local_lights) && ok;
    }
    if (sdk::SupportsVfxCues(&services) && !frame.vfx_cues.empty()) {
        ok = sdk::SubmitVfxCues(&services, frame.vfx_cues) && ok;
    }
    return ok;
}

} // namespace bof3::view
