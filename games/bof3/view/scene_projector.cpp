#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/view/scene_projector.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <stdexcept>

namespace bof3::view {

namespace {

inline constexpr f32 kPi = 3.14159265358979323846f;
inline constexpr f32 kFixedToFloat = 1.0f / 65536.0f;
inline constexpr f32 kAngleUnitsToRad = (2.0f * kPi) / 4096.0f;
inline constexpr f32 kAlphaCutoutDefault = 0.5f;
inline constexpr u32 kTmdMagic = 0x00000041u;
inline constexpr u32 kTimMagic = 0x00000010u;
inline constexpr u32 kMaxTmdObjects = 256u;
inline constexpr u32 kMaxTmdVertices = 65536u;
inline constexpr u32 kMaxTmdPrims = 65536u;
inline constexpr u32 kCampDefaultAreaId = 90u;
inline constexpr u32 kFishingDefaultAreaId = 30u;
inline constexpr u32 kWorldMapDefaultAreaId = 16u;
inline constexpr u32 kBattleDefaultAreaId = 20u;
inline constexpr u32 kFairyDefaultAreaId = 160u;

struct AreaAssetBindings {
    u64 tex_id = 0u;
    u64 clut_id = 0u;
    Str emi_path{};
    const data::AreaPrototype* area_proto = nullptr;
    const CachedEmiAreaAsset* attached_emi = nullptr;
};

struct PrismMeshDesc {
    u64 draw_id = 0u;
    sdk::Float3 center{0.0f, 0.0f, 0.0f};
    sdk::Float3 half_ext{0.5f, 0.5f, 0.5f};
    bool is_occluder = true;
    u64 clut_id = 0u;
    StrView source_emi{};
};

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

[[nodiscard]] u64 HashKey64(u64 domain, StrView text, u64 extra = 0u) noexcept {
    u64 h = 14695981039346656037ull ^ domain;
    h *= 1099511628211ull;
    if (!text.empty()) {
        h ^= ::core::Fnv1a64(std::as_bytes(Span<const char>{text.data(), text.size()}));
        h *= 1099511628211ull;
    }
    h ^= extra;
    h *= 1099511628211ull;
    return h == 0u ? 1u : h;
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

[[nodiscard]] u32 PsxBgr555ToRgba8888(u16 bgr555) noexcept {
    if (bgr555 == 0u) return 0u;
    const u32 r = ((bgr555 & 0x1Fu) * 255u) / 31u;
    const u32 g = (((bgr555 >> 5u) & 0x1Fu) * 255u) / 31u;
    const u32 b = (((bgr555 >> 10u) & 0x1Fu) * 255u) / 31u;
    return r | (g << 8u) | (b << 16u) | 0xFF000000u;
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

void EmitPrismMesh(ProjectedSceneFrame& out, const PrismMeshDesc& desc, const SurfaceMaterialSpec& mat) {
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();

    const f32 x0 = desc.center.x - desc.half_ext.x;
    const f32 x1 = desc.center.x + desc.half_ext.x;
    const f32 y0 = desc.center.y;
    const f32 y1 = desc.center.y + desc.half_ext.y * 2.0f;
    const f32 z0 = desc.center.z - desc.half_ext.z;
    const f32 z1 = desc.center.z + desc.half_ext.z;

    const std::array<sdk::Float2, 4u> uvs{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
    AppendQuadWithTbn(out, {{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}}, uvs, mat.srgb_albedo);
    AppendQuadWithTbn(out, {{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}}, uvs, mat.srgb_albedo);

    ProjectedAreaMesh area_mesh{};
    area_mesh.draw_id = desc.draw_id;
    area_mesh.vertex_offset = v_off;
    area_mesh.vertex_count = out.vertices.size() - v_off;
    area_mesh.index_offset = i_off;
    area_mesh.index_count = out.indices.size() - i_off;
    area_mesh.aabb_min = {x0, y0, z0};
    area_mesh.aabb_max = {x1, y1, z1};
    area_mesh.material = mat;
    area_mesh.is_occluder = desc.is_occluder;
    area_mesh.casts_shadow = desc.is_occluder;
    area_mesh.clut_palette_id = desc.clut_id;
    area_mesh.source_emi_path = Str{desc.source_emi};
    out.area_meshes.push_back(std::move(area_mesh));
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

struct TileBucketSource {
    Span<const sim_field::FieldTile> tiles{};
    u32 width = 0u;
    u32 height = 0u;
    u8 bucket = 0u;
    AssetDescriptorSource source = AssetDescriptorSource::CatalogMetadata;
    const AreaAssetBindings* bindings = nullptr;
};

void EmitTileSpanBucket(const TileBucketSource& src, const EnhancementPolicy& policy, ProjectedSceneFrame& out) {
    if (src.width == 0u || src.height == 0u ||
        src.tiles.size() < static_cast<usize>(src.width) * static_cast<usize>(src.height)) {
        return;
    }
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();
    sdk::Float3 bmin{std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max()};
    sdk::Float3 bmax{std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(),
                     std::numeric_limits<f32>::lowest()};
    SurfaceMaterialSpec bucket_mat{};
    bool has_any = false;
    const f32 raise = (src.bucket == 1u) ? 0.85f : 0.0f;
    const std::array<sdk::Float2, 4u> uvs{{{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}}};

    const usize total = static_cast<usize>(src.width) * static_cast<usize>(src.height);
    for (usize idx = 0u; idx < total; ++idx) {
        const u32 cx = static_cast<u32>(idx % src.width);
        const u32 cy = static_cast<u32>(idx / src.width);
        const auto& tile = src.tiles[idx];
        SurfaceMaterialSpec mat = BuildTileMaterial(tile.code, policy);
        if (ClassifyTileBucket(mat.kind) != src.bucket) continue;
        if (src.bindings != nullptr) mat.albedo_tex_id = src.bindings->tex_id;
        if (!has_any) {
            bucket_mat = mat;
            has_any = true;
        }
        const f32 x0 = static_cast<f32>(cx) * kCellWorldSize;
        const f32 z0 = static_cast<f32>(cy) * kCellWorldSize;
        const std::array<sdk::Float3, 4u> quad{{
            {x0, static_cast<f32>(tile.corners[0u]) * kHeightUnitScale + raise, z0},
            {x0, static_cast<f32>(tile.corners[2u]) * kHeightUnitScale + raise, z0 + kCellWorldSize},
            {x0 + kCellWorldSize, static_cast<f32>(tile.corners[3u]) * kHeightUnitScale + raise, z0 + kCellWorldSize},
            {x0 + kCellWorldSize, static_cast<f32>(tile.corners[1u]) * kHeightUnitScale + raise, z0},
        }};
        AppendQuadWithTbn(out, quad, uvs, mat.srgb_albedo);
        ExpandBounds(bmin, bmax, quad);
    }

    if (!has_any) return;
    ProjectedAreaMesh mesh{};
    mesh.draw_id = 0x1000u + static_cast<u64>(out.area_id) * 16u + src.bucket;
    mesh.vertex_offset = v_off;
    mesh.vertex_count = out.vertices.size() - v_off;
    mesh.index_offset = i_off;
    mesh.index_count = out.indices.size() - i_off;
    mesh.aabb_min = bmin;
    mesh.aabb_max = bmax;
    mesh.material = bucket_mat;
    mesh.is_occluder = (src.bucket == 1u);
    mesh.casts_shadow = (src.bucket == 1u);
    if (src.bindings != nullptr) {
        mesh.clut_palette_id = src.bindings->clut_id;
        mesh.source_emi_path = src.bindings->emi_path;
    }
    mesh.clut_row = src.bucket;
    mesh.asset_source = src.source;
    out.area_meshes.push_back(std::move(mesh));
}

void EmitTerrainBucket(const sim_field::FieldMapGrid& map, const EnhancementPolicy& policy,
                       const AreaAssetBindings& bindings, ProjectedSceneFrame& out) {
    const u32 width = map.Width();
    const u32 height = map.Height();
    std::vector<sim_field::FieldTile> tiles;
    tiles.reserve(static_cast<usize>(width) * static_cast<usize>(height));
    for (u32 cy = 0u; cy < height; ++cy) {
        for (u32 cx = 0u; cx < width; ++cx) {
            const auto* t = map.TileAt(static_cast<i32>(cx), static_cast<i32>(cy));
            tiles.push_back(t != nullptr ? *t : sim_field::FieldTile{});
        }
    }
    for (u8 bucket = 0u; bucket < 3u; ++bucket) {
        EmitTileSpanBucket(TileBucketSource{.tiles = tiles,
                                            .width = width,
                                            .height = height,
                                            .bucket = bucket,
                                            .source = AssetDescriptorSource::CatalogMetadata,
                                            .bindings = &bindings},
                           policy, out);
    }
}

[[nodiscard]] const data::AreaPrototype* FindAreaPrototype(const data::PrototypeCatalog* catalog, u32 area_id,
                                                           sim_world::GamePhase phase) noexcept {
    if (catalog == nullptr) return nullptr;
    const auto all = catalog->Areas().All();
    const data::AreaPrototype* fallback = nullptr;
    for (const auto& area : all) {
        if (!area.active) continue;
        if (area.area_index == area_id) return &area;
        if (fallback == nullptr) {
            fallback = &area;
        } else if (phase == sim_world::GamePhase::Battle && area.enemy_count > fallback->enemy_count) {
            fallback = &area;
        } else if (phase == sim_world::GamePhase::WorldMap && area.tile_count > fallback->tile_count) {
            fallback = &area;
        }
    }
    return fallback;
}

[[nodiscard]] u32 ResolveActiveAreaId(const SceneProjectionInput& input) noexcept {
    if (input.phase == sim_world::GamePhase::Battle) {
        if (input.battle != nullptr && input.battle->area_id != 0u) return input.battle->area_id;
        if (input.world_nav != nullptr) {
            if (const auto bf = sim_world::FindWorldMapBattlefield(input.world_nav->current_area_id); bf.has_value()) {
                return *bf;
            }
        }
        return (input.field != nullptr && input.field->CurrentAreaId() != 0u) ? input.field->CurrentAreaId()
                                                                              : kBattleDefaultAreaId;
    }
    if (input.phase == sim_world::GamePhase::WorldMap) {
        if (input.world_nav != nullptr && input.world_nav->current_area_id != 0u) {
            return input.world_nav->current_area_id;
        }
        return (input.field != nullptr && input.field->CurrentAreaId() != 0u) ? input.field->CurrentAreaId()
                                                                              : kWorldMapDefaultAreaId;
    }
    if (input.phase == sim_world::GamePhase::Camp) {
        if (input.world_nav != nullptr) {
            if (const auto dest = sim_world::FindWorldMapCampDestination(input.world_nav->current_area_id);
                dest.has_value()) {
                return dest->camp_area_id;
            }
        }
        return (input.party != nullptr && input.party->area_id != 0u) ? input.party->area_id : kCampDefaultAreaId;
    }
    if (input.phase == sim_world::GamePhase::Fishing) {
        return (input.field != nullptr && input.field->CurrentAreaId() != 0u) ? input.field->CurrentAreaId()
                                                                              : kFishingDefaultAreaId;
    }
    if (input.phase == sim_world::GamePhase::FairyVillage) {
        return (input.field != nullptr && input.field->CurrentAreaId() != 0u) ? input.field->CurrentAreaId()
                                                                              : kFairyDefaultAreaId;
    }
    if (input.curr_snapshot != nullptr && input.curr_snapshot->area_id != 0u) return input.curr_snapshot->area_id;
    if (input.field != nullptr && input.field->CurrentAreaId() != 0u) return input.field->CurrentAreaId();
    if (input.world_nav != nullptr && input.world_nav->current_area_id != 0u) return input.world_nav->current_area_id;
    if (input.catalog != nullptr) {
        for (const auto& a : input.catalog->Areas().All()) {
            if (a.active) return a.area_index;
        }
    }
    return 0u;
}

void AppendClutIfMissing(ProjectedSceneFrame& out, ProjectedClutAtlas clut) {
    const bool exists =
        std::any_of(out.clut_palettes.begin(), out.clut_palettes.end(),
                    [id = clut.palette_id](const ProjectedClutAtlas& c) noexcept { return c.palette_id == id; });
    if (!exists) out.clut_palettes.push_back(std::move(clut));
}

void AppendTextureIfMissing(ProjectedSceneFrame& out, ProjectedTextureAtlas tex) {
    const bool exists =
        std::any_of(out.textures.begin(), out.textures.end(),
                    [id = tex.texture_id](const ProjectedTextureAtlas& t) noexcept { return t.texture_id == id; });
    if (!exists) out.textures.push_back(std::move(tex));
}

[[nodiscard]] ProjectedClutAtlas BuildCatalogClut(u64 palette_id, u32 area_id, StrView source_emi,
                                                  sdk::ColorRGBA base_tint, sdk::ColorRGBA accent_tint) {
    ProjectedClutAtlas clut{};
    clut.palette_id = palette_id;
    clut.area_id = area_id;
    clut.row_count = 1u;
    clut.colors_per_row = 16u;
    clut.source = AssetDescriptorSource::CatalogMetadata;
    clut.source_emi_path = Str{source_emi};
    clut.rgba8888.resize(16u, 0u);
    clut.rgba8888[0u] = 0u; // PS1 index 0 transparent
    for (u32 i = 1u; i < 16u; ++i) {
        const f32 t = static_cast<f32>(i) / 15.0f;
        const u32 r = static_cast<u32>(
            std::clamp(base_tint.r * (1.0f - t * 0.45f) + accent_tint.r * (t * 0.45f), 0.0f, 1.0f) * 255.0f + 0.5f);
        const u32 g = static_cast<u32>(
            std::clamp(base_tint.g * (1.0f - t * 0.45f) + accent_tint.g * (t * 0.45f), 0.0f, 1.0f) * 255.0f + 0.5f);
        const u32 b = static_cast<u32>(
            std::clamp(base_tint.b * (1.0f - t * 0.45f) + accent_tint.b * (t * 0.45f), 0.0f, 1.0f) * 255.0f + 0.5f);
        clut.rgba8888[i] = r | (g << 8u) | (b << 16u) | 0xFF000000u;
    }
    return clut;
}

[[nodiscard]] ProjectedTextureAtlas BuildCatalogIndexedTexture(u64 texture_id, u64 palette_id, u32 area_id,
                                                               StrView source_emi, u32 width, u32 height) {
    ProjectedTextureAtlas tex{};
    tex.texture_id = texture_id;
    tex.clut_palette_id = palette_id;
    tex.area_id = area_id;
    tex.width = width;
    tex.height = height;
    tex.format = sdk::kTextureFormatR8Indexed;
    tex.tim_bpp = 4u;
    tex.nearest = true;
    tex.source = AssetDescriptorSource::CatalogMetadata;
    tex.source_emi_path = Str{source_emi};
    tex.pixels.resize(static_cast<usize>(width) * static_cast<usize>(height));
    for (u32 y = 0u; y < height; ++y) {
        for (u32 x = 0u; x < width; ++x) {
            const u8 idx = static_cast<u8>(1u + (((x >> 2u) + (y >> 2u) + area_id) % 15u));
            tex.pixels[static_cast<usize>(y) * width + x] = static_cast<::core::byte>(idx);
        }
    }
    return tex;
}

void EmitPhaseCatalogGeometry(sim_world::GamePhase phase, const AreaAssetBindings& bindings,
                              const EnhancementPolicy& policy, ProjectedSceneFrame& out) {
    const u32 raw_w =
        (bindings.area_proto != nullptr && bindings.area_proto->width > 0u) ? bindings.area_proto->width : 8u;
    const u32 raw_h =
        (bindings.area_proto != nullptr && bindings.area_proto->height > 0u) ? bindings.area_proto->height : 8u;
    const u32 grid_w = std::clamp(raw_w, 6u, 12u);
    const u32 grid_h = std::clamp(raw_h, 6u, 12u);

    std::vector<sim_field::FieldTile> tiles(static_cast<usize>(grid_w) * static_cast<usize>(grid_h));
    for (u32 cy = 0u; cy < grid_h; ++cy) {
        for (u32 cx = 0u; cx < grid_w; ++cx) {
            auto& tile = tiles[static_cast<usize>(cy) * grid_w + cx];
            tile.code = static_cast<u8>(sim_field::CellType::Open);
            if (phase == sim_world::GamePhase::Fishing) {
                if (cy < 2u) {
                    if (cx >= grid_w / 2u - 1u && cx <= grid_w / 2u) {
                        tile.code = static_cast<u8>(sim_field::CellType::Prop);
                    }
                } else {
                    tile.code = static_cast<u8>(sim_field::CellType::Hazard);
                }
            } else if (phase == sim_world::GamePhase::Camp) {
                if (cx == 0u || cy == 0u || cx + 1u == grid_w) tile.code = static_cast<u8>(sim_field::CellType::Prop);
            } else if (phase == sim_world::GamePhase::WorldMap) {
                if (cx == 0u || cy + 1u == grid_h) {
                    tile.code = static_cast<u8>(sim_field::CellType::Hazard);
                } else if ((cx + cy) % 5u == 0u) {
                    tile.code = static_cast<u8>(sim_field::CellType::Prop);
                    tile.corners = {2, 4, 2, 4};
                }
            } else if (phase == sim_world::GamePhase::Battle) {
                if (cy == 0u && (cx == 0u || cx + 1u == grid_w)) {
                    tile.code = static_cast<u8>(sim_field::CellType::Solid);
                }
            } else if ((cx == 0u && cy == 0u) || (cx + 1u == grid_w && cy == 0u)) {
                tile.code = static_cast<u8>(sim_field::CellType::Prop);
            }
        }
    }

    for (u8 bucket = 0u; bucket < 3u; ++bucket) {
        EmitTileSpanBucket(TileBucketSource{.tiles = tiles,
                                            .width = grid_w,
                                            .height = grid_h,
                                            .bucket = bucket,
                                            .source = AssetDescriptorSource::CatalogMetadata,
                                            .bindings = &bindings},
                           policy, out);
    }

    if (phase == sim_world::GamePhase::Camp) {
        SurfaceMaterialSpec hearth = BuildTileMaterial(static_cast<u8>(sim_field::CellType::Prop), policy);
        hearth.albedo_tex_id = bindings.tex_id;
        const f32 mid_x = static_cast<f32>(grid_w) * 0.5f;
        const f32 mid_z = static_cast<f32>(grid_h) * 0.5f;
        EmitPrismMesh(out,
                      PrismMeshDesc{.draw_id = 0xCA01u,
                                    .center = {mid_x, 0.0f, mid_z},
                                    .half_ext = {0.45f, 0.25f, 0.45f},
                                    .is_occluder = true,
                                    .clut_id = bindings.clut_id,
                                    .source_emi = bindings.emi_path},
                      hearth);
        if (!policy.IsVanilla() && policy.hd_lighting) {
            out.local_lights.push_back(sdk::LocalLight{
                .x = mid_x,
                .y = 0.65f,
                .z = mid_z,
                .radius = 6.5f,
                .r = 1.0f,
                .g = 0.68f,
                .b = 0.34f,
                .intensity = 0.42f,
                .priority = sdk::kLightPrioritySecondaryAccent,
                .flags = 0u,
            });
        }
    }
}

void EmitAttachedTmdMesh(const CachedTmdMesh& tmd, const EnhancementPolicy& policy, const AreaAssetBindings& bindings,
                         ProjectedSceneFrame& out) {
    if (tmd.vertices.empty() || tmd.indices.empty()) return;
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();
    const u32 base = static_cast<u32>(v_off);

    out.vertices.insert(out.vertices.end(), tmd.vertices.begin(), tmd.vertices.end());
    out.tangents.insert(out.tangents.end(), tmd.tangents.begin(), tmd.tangents.end());
    for (u32 idx : tmd.indices) out.indices.push_back(base + idx);

    SurfaceMaterialSpec mat = BuildTileMaterial(static_cast<u8>(sim_field::CellType::Prop), policy);
    mat.albedo_tex_id = bindings.tex_id;
    ProjectedAreaMesh am{};
    am.draw_id = tmd.mesh_id;
    am.vertex_offset = v_off;
    am.vertex_count = tmd.vertices.size();
    am.index_offset = i_off;
    am.index_count = tmd.indices.size();
    am.aabb_min = tmd.aabb_min;
    am.aabb_max = tmd.aabb_max;
    am.material = mat;
    am.is_occluder = true;
    am.casts_shadow = true;
    am.clut_palette_id = bindings.clut_id;
    am.asset_source = AssetDescriptorSource::RetailTmdBinary;
    am.source_emi_path = tmd.source_path;
    out.area_meshes.push_back(std::move(am));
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
        md.palette_id = am.clut_palette_id;
        md.palette_row = am.clut_row;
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

void EnsureActorSpriteAtlas(const ActorVisualSnapshot& actor, StrView emi_path, ProjectedSceneFrame& out) {
    const u64 pal_id = actor.palette_id != 0u ? actor.palette_id : HashKey64(0xC107u, emi_path, actor.texture_id + 1u);
    const sdk::ColorRGBA base_tint =
        (actor.role == VisualActorRole::BattleBoss)    ? sdk::ColorRGBA{0.78f, 0.28f, 0.34f, 1.0f}
        : (actor.role == VisualActorRole::BattleEnemy) ? sdk::ColorRGBA{0.72f, 0.44f, 0.26f, 1.0f}
        : (actor.role == VisualActorRole::FishingFish) ? sdk::ColorRGBA{0.28f, 0.64f, 0.86f, 1.0f}
                                                       : sdk::ColorRGBA{0.34f, 0.52f, 0.88f, 1.0f};
    AppendClutIfMissing(out, BuildCatalogClut(pal_id, actor.area_id, emi_path, base_tint, {0.92f, 0.88f, 0.78f, 1.0f}));
    if (actor.texture_id != 0u) {
        AppendTextureIfMissing(out,
                               BuildCatalogIndexedTexture(actor.texture_id, pal_id, actor.area_id, emi_path, 32u, 32u));
    }
}

void AppendBillboardAndMeta(const ActorVisualSnapshot& curr, sdk::Float3 pos, f32 ground_y, Vec3 camera_pos,
                            usize first_sprite, const modding::SpriteCompositionResult& comp, bool inherit_shadow,
                            StrView emi_path, ProjectedSceneFrame& out) {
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
    bb.palette_id = curr.palette_id;
    bb.palette_row = curr.palette_row;
    bb.sprite_source_id = Str{emi_path};
    out.billboard_actors.push_back(std::move(bb));

    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    meta.draw_id = curr.entity_id;
    meta.render_class = static_cast<u8>(sdk::RenderClass::Actor);
    meta.flags = curr.grounded ? static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagGrounded)
                               : sdk::kDrawMetaFlagNoBloom;
    meta.support_y = ground_y;
    out.draw_metas.push_back(meta);
}

void ProjectSingleActor(const ActorVisualSnapshot& curr_in, const ActorVisualSnapshot* prev,
                        const SceneProjectionInput& input, bool use_comp, f32 interp_t, Vec3 camera_pos,
                        Span<const modding::SpriteJointBox> present_joints, StrView emi_path,
                        ProjectedSceneFrame& out) {
    ActorVisualSnapshot curr = curr_in;
    if (curr.texture_id == 0u) curr.texture_id = HashKey64(0x5B17u, emi_path, curr.entity_id);
    if (curr.palette_id == 0u) curr.palette_id = HashKey64(0xC107u, emi_path, curr.texture_id + 1u);
    EnsureActorSpriteAtlas(curr, emi_path, out);

    const sdk::Float3 pos = prev != nullptr
                                ? FromVec3(::core::math::Lerp(ToVec3(prev->position), ToVec3(curr.position), interp_t))
                                : curr.position;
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
    AppendBillboardAndMeta(curr, pos, ground_y, camera_pos, first_sprite, comp, inherit_shadow, emi_path, out);
}

[[nodiscard]] const SceneActorStateSnapshot* ResolveActorSnapshot(const SceneProjectionInput& input,
                                                                  const ProjectedSceneFrame& out,
                                                                  SceneActorStateSnapshot& fallback) {
    if (input.curr_snapshot != nullptr && !input.curr_snapshot->actors.empty()) return input.curr_snapshot;
    if (input.field == nullptr) return input.curr_snapshot;
    fallback = SceneProjector::CaptureActors(ActorCaptureContext{
        .field = input.field,
        .battle = input.battle,
        .fishing = input.fishing,
        .party = input.party,
        .world_nav = input.world_nav,
        .fairy_village = input.fairy_village,
        .catalog = input.catalog,
        .phase = input.phase,
        .tick = out.tick,
        .cut_epoch = out.cut_epoch,
    });
    return &fallback;
}

void ProjectActorsWithComposition(const SceneProjectionInput& input, const EnhancementPolicy& policy, f32 interp_t,
                                  Vec3 camera_pos, StrView emi_path, ProjectedSceneFrame& out) {
    SceneActorStateSnapshot fallback_snap{};
    const SceneActorStateSnapshot* curr_snap = ResolveActorSnapshot(input, out, fallback_snap);
    if (curr_snap == nullptr) return;
    const bool use_comp = policy.sprite_composition && !policy.IsVanilla();

    std::vector<modding::SpriteJointBox> present_joints{};
    present_joints.reserve(curr_snap->actors.size());
    for (const auto& a : curr_snap->actors) {
        if (a.visible) present_joints.push_back(modding::SpriteJointBox{a.joint_u, a.joint_v, a.joint_size});
    }

    for (const auto& curr : curr_snap->actors) {
        if (!curr.visible) continue;
        const ActorVisualSnapshot* prev = nullptr;
        if (input.prev_snapshot != nullptr) {
            const auto it = std::find_if(
                input.prev_snapshot->actors.begin(), input.prev_snapshot->actors.end(),
                [id = curr.entity_id](const ActorVisualSnapshot& a) noexcept { return a.entity_id == id; });
            if (it != input.prev_snapshot->actors.end()) prev = &(*it);
        }
        ProjectSingleActor(curr, prev, input, use_comp, interp_t, camera_pos, present_joints, emi_path, out);
    }
}

void AppendCatalogBattlePreview(const sim_party::PartySimulationState* party, const data::PrototypeCatalog* catalog,
                                SceneActorStateSnapshot& snap) {
    u32 party_idx = 0u;
    const auto push_party = [&](u32 cid) {
        ActorVisualSnapshot av{};
        av.entity_id = 0xB000u + party_idx;
        av.slot = party_idx;
        av.character_id = cid;
        av.role = VisualActorRole::PartyMember;
        av.position = {-2.4f, 0.0f, static_cast<f32>(party_idx) * 1.6f - 1.6f};
        av.area_id = snap.area_id;
        av.texture_id = 0x4000u + cid;
        av.palette_id = 0x4400u + cid;
        av.sprite_key_hash = MakeActorSpriteKeyHash(av.area_id, cid, av.role);
        snap.actors.push_back(av);
        ++party_idx;
    };
    if (party != nullptr && !party->roster.empty()) {
        for (const auto& rec : party->roster) {
            if (party_idx >= 3u) break;
            push_party(rec.character_id);
        }
    } else if (catalog != nullptr) {
        for (const auto& ch : catalog->Characters().All()) {
            if (!ch.active || party_idx >= 3u) continue;
            push_party(ch.retail_index);
        }
    }
    if (catalog == nullptr) return;
    u32 enemy_idx = 0u;
    for (const auto& en : catalog->Enemies().All()) {
        if (!en.active || enemy_idx >= 2u) continue;
        ActorVisualSnapshot av{};
        av.entity_id = 0xB010u + enemy_idx;
        av.slot = 3u + enemy_idx;
        av.character_id = en.retail_index;
        av.role = en.is_boss ? VisualActorRole::BattleBoss : VisualActorRole::BattleEnemy;
        av.position = {2.4f, 0.0f, static_cast<f32>(enemy_idx) * 1.8f - 0.9f};
        av.half_width = en.is_boss ? 0.95f : 0.45f;
        av.half_height = en.is_boss ? 1.65f : 0.95f;
        av.area_id = snap.area_id;
        av.texture_id = 0x4800u + en.retail_index;
        av.palette_id = 0x4C00u + en.retail_index;
        av.sprite_key_hash = MakeActorSpriteKeyHash(av.area_id, en.retail_index, av.role);
        snap.actors.push_back(av);
        ++enemy_idx;
    }
}

void CaptureBattleActors(const sim_battle::BattleState* battle, const sim_party::PartySimulationState* party,
                         const data::PrototypeCatalog* catalog, SceneActorStateSnapshot& snap) {
    if (battle == nullptr || battle->combatants.empty()) {
        AppendCatalogBattlePreview(party, catalog, snap);
        return;
    }
    if (battle->area_id != 0u) snap.area_id = battle->area_id;
    for (const auto& c : battle->combatants) {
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
        av.area_id = snap.area_id;
        av.texture_id = 0x4000u + c.character_id;
        av.palette_id = 0x4400u + c.character_id;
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
    angler.palette_id = 0x5401u;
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
    lure.palette_id = 0x5402u;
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
        fv.palette_id = 0x5500u + f.species_index;
        fv.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, f.species_index, VisualActorRole::FishingFish);
        snap.actors.push_back(fv);
    }
}

void CaptureWorldMapActors(const sim_world::WorldNavState* world_nav, const sim_party::PartySimulationState* party,
                           SceneActorStateSnapshot& snap) {
    const u32 area = world_nav != nullptr ? world_nav->current_area_id : kWorldMapDefaultAreaId;
    snap.area_id = area;
    const f32 wx = world_nav != nullptr ? static_cast<f32>(world_nav->x_fixed) * kFixedToFloat : 4.0f;
    const f32 wz = world_nav != nullptr ? static_cast<f32>(world_nav->y_fixed) * kFixedToFloat : 4.0f;
    const u32 leader_id = (party != nullptr && !party->roster.empty()) ? party->roster[0u].character_id : 0u;

    ActorVisualSnapshot leader{};
    leader.entity_id = 0xA001u;
    leader.slot = 0u;
    leader.character_id = leader_id;
    leader.role = VisualActorRole::PartyMember;
    leader.facing = world_nav != nullptr ? world_nav->facing : 0u;
    leader.position = {wx, 0.0f, wz};
    leader.area_id = area;
    leader.texture_id = 0x2000u + leader_id;
    leader.palette_id = 0x2400u + leader_id;
    leader.sprite_key_hash = MakeActorSpriteKeyHash(area, leader_id, leader.role);
    snap.actors.push_back(leader);

    if (world_nav != nullptr && (world_nav->travel_mode == sim_world::TravelMode::Boat ||
                                 world_nav->travel_mode == sim_world::TravelMode::BlackShip)) {
        ActorVisualSnapshot vessel{};
        vessel.entity_id = 0xA002u;
        vessel.slot = 1u;
        vessel.character_id = world_nav->travel_mode == sim_world::TravelMode::BlackShip ? 2u : 1u;
        vessel.role = VisualActorRole::FieldNpc;
        vessel.position = {wx, 0.0f, wz + 0.35f};
        vessel.half_width = 0.85f;
        vessel.half_height = 0.65f;
        vessel.area_id = area;
        vessel.texture_id = 0x6000u + vessel.character_id;
        vessel.palette_id = 0x6400u + vessel.character_id;
        vessel.sprite_key_hash = MakeActorSpriteKeyHash(area, vessel.character_id, vessel.role);
        snap.actors.push_back(vessel);
    }
}

void CaptureCampActors(const sim_party::PartySimulationState* party, const data::PrototypeCatalog* catalog,
                       SceneActorStateSnapshot& snap) {
    if (snap.area_id == 0u) snap.area_id = kCampDefaultAreaId;
    const f32 radius = 2.0f;
    u32 count = 0u;
    if (party != nullptr && !party->roster.empty()) {
        for (const auto& rec : party->roster) {
            if (count >= 6u) break;
            const f32 angle = (static_cast<f32>(count) / 6.0f) * kPi * 1.4f - 0.7f * kPi;
            ActorVisualSnapshot av{};
            av.entity_id = 0xCA10u + count;
            av.slot = count;
            av.character_id = rec.character_id;
            av.role = VisualActorRole::PartyMember;
            av.position = {4.0f + std::cos(angle) * radius, 0.0f, 4.0f + std::sin(angle) * radius};
            av.area_id = snap.area_id;
            av.texture_id = 0x2000u + rec.character_id;
            av.palette_id = 0x2400u + rec.character_id;
            av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, rec.character_id, av.role);
            snap.actors.push_back(av);
            ++count;
        }
    }
    if (count == 0u) {
        u32 cid = 0u;
        if (catalog != nullptr) {
            for (const auto& ch : catalog->Characters().All()) {
                if (ch.active) {
                    cid = ch.retail_index;
                    break;
                }
            }
        }
        ActorVisualSnapshot av{};
        av.entity_id = 0xCA10u;
        av.character_id = cid;
        av.role = VisualActorRole::PartyMember;
        av.position = {3.2f, 0.0f, 4.0f};
        av.area_id = snap.area_id;
        av.texture_id = 0x2000u + cid;
        av.palette_id = 0x2400u + cid;
        av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, cid, av.role);
        snap.actors.push_back(av);
    }
}

void CaptureFairyVillageActors(const sim_minigames::FairyVillageState* fv, SceneActorStateSnapshot& snap) {
    if (snap.area_id == 0u) snap.area_id = kFairyDefaultAreaId;
    u32 emitted = 0u;
    if (fv != nullptr) {
        for (usize i = 0u; i < fv->fairies.size(); ++i) {
            const auto& f = fv->fairies[i];
            if (!f.active) continue;
            ActorVisualSnapshot av{};
            av.entity_id = 0xFA00u + static_cast<u64>(i);
            av.slot = static_cast<u32>(i);
            av.character_id = f.archetype_index;
            av.role = VisualActorRole::FieldNpc;
            av.position = {2.0f + static_cast<f32>(emitted % 4u) * 1.4f, 0.0f,
                           2.0f + static_cast<f32>(emitted / 4u) * 1.4f};
            av.half_width = 0.30f;
            av.half_height = 0.55f;
            av.area_id = snap.area_id;
            av.texture_id = 0x7000u + f.archetype_index;
            av.palette_id = 0x7400u + f.archetype_index;
            av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, f.archetype_index, av.role);
            snap.actors.push_back(av);
            ++emitted;
        }
    }
    if (emitted == 0u) {
        ActorVisualSnapshot starter{};
        starter.entity_id = 0xFA00u;
        starter.role = VisualActorRole::FieldNpc;
        starter.position = {3.0f, 0.0f, 3.0f};
        starter.half_width = 0.30f;
        starter.half_height = 0.55f;
        starter.area_id = snap.area_id;
        starter.texture_id = 0x7000u;
        starter.palette_id = 0x7400u;
        starter.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, 0u, starter.role);
        snap.actors.push_back(starter);
    }
}

void AppendFallbackFieldLeader(const sim_party::PartySimulationState* party, const data::PrototypeCatalog* catalog,
                               SceneActorStateSnapshot& snap) {
    if (!snap.actors.empty() || (party == nullptr && catalog == nullptr)) return;
    u32 cid = 0u;
    if (party != nullptr && !party->roster.empty()) {
        cid = party->roster[0u].character_id;
    } else if (catalog != nullptr) {
        for (const auto& ch : catalog->Characters().All()) {
            if (ch.active) {
                cid = ch.retail_index;
                break;
            }
        }
    }
    ActorVisualSnapshot leader{};
    leader.entity_id = 0x100u;
    leader.character_id = cid;
    leader.role = VisualActorRole::PartyMember;
    leader.position = {3.0f, 0.0f, 3.0f};
    leader.area_id = snap.area_id;
    leader.texture_id = 0x2000u + cid;
    leader.palette_id = 0x2400u + cid;
    leader.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, cid, leader.role);
    snap.actors.push_back(leader);
}

void CaptureFieldActors(const sim_field::FieldEngine& field, const sim_party::PartySimulationState* party,
                        const data::PrototypeCatalog* catalog, SceneActorStateSnapshot& snap) {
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
        av.palette_id = 0x2400u + pm.character_id;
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
        av.palette_id = 0x3400u + act.scene_record_id;
        av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, act.scene_record_id, av.role);
        av.joint_u = static_cast<u16>((act.scene_record_id & 7u) * 32u);
        av.joint_v = 32u;
        snap.actors.push_back(av);
    }
    AppendFallbackFieldLeader(party, catalog, snap);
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

[[nodiscard]] bool DecodeTimPayload(u64 texture_id, u64 palette_id, u32 area_id, StrView source_path,
                                    Span<const ::core::byte> tim_bytes, ProjectedTextureAtlas& out_tex,
                                    Opt<ProjectedClutAtlas>& out_clut) {
    if (tim_bytes.size() < 20u) return false;
    try {
        const auto tim = bof3::assets::formats::DecodeTim(tim_bytes);
        if (tim.clut.has_value() && !tim.clut->words.empty()) {
            ProjectedClutAtlas clut{};
            clut.palette_id = palette_id != 0u ? palette_id : HashKey64(0x714Cu, source_path, texture_id);
            clut.area_id = area_id;
            clut.colors_per_row = tim.clut->width > 0u ? tim.clut->width : 16u;
            clut.row_count = tim.clut->height > 0u ? tim.clut->height : 1u;
            clut.source = AssetDescriptorSource::RetailTimBinary;
            clut.source_emi_path = Str{source_path};
            clut.rgba8888.reserve(tim.clut->words.size());
            for (u16 word : tim.clut->words) clut.rgba8888.push_back(PsxBgr555ToRgba8888(word));
            out_clut = std::move(clut);
        }

        out_tex = ProjectedTextureAtlas{};
        out_tex.texture_id = texture_id;
        out_tex.clut_palette_id = out_clut.has_value() ? out_clut->palette_id : palette_id;
        out_tex.area_id = area_id;
        out_tex.nearest = true;
        out_tex.source = AssetDescriptorSource::RetailTimBinary;
        out_tex.source_emi_path = Str{source_path};

        const u32 h = tim.image.height;
        if (tim.mode == bof3::assets::formats::TimMode::Indexed4) {
            out_tex.tim_bpp = 4u;
            out_tex.format = sdk::kTextureFormatR8Indexed;
            out_tex.width = static_cast<u32>(tim.image.width) * 4u;
            out_tex.height = h;
            out_tex.pixels.reserve(tim.image.words.size() * 4u);
            for (u16 word : tim.image.words) {
                for (u32 shift = 0u; shift < 16u; shift += 4u) {
                    out_tex.pixels.push_back(static_cast<::core::byte>((static_cast<u32>(word) >> shift) & 0x0Fu));
                }
            }
        } else if (tim.mode == bof3::assets::formats::TimMode::Indexed8) {
            out_tex.tim_bpp = 8u;
            out_tex.format = sdk::kTextureFormatR8Indexed;
            out_tex.width = static_cast<u32>(tim.image.width) * 2u;
            out_tex.height = h;
            out_tex.pixels.reserve(tim.image.words.size() * 2u);
            for (u16 word : tim.image.words) {
                out_tex.pixels.push_back(static_cast<::core::byte>(word & 0xFFu));
                out_tex.pixels.push_back(static_cast<::core::byte>((word >> 8u) & 0xFFu));
            }
        } else {
            out_tex.tim_bpp = tim.mode == bof3::assets::formats::TimMode::Direct24 ? 24u : 15u;
            out_tex.format = sdk::kTextureFormatRGBA8;
            out_tex.width = tim.image.width;
            out_tex.height = h;
            out_tex.pixels.resize(tim.image.words.size() * 4u);
            for (usize i = 0u; i < tim.image.words.size(); ++i) {
                const u32 px = PsxBgr555ToRgba8888(tim.image.words[i]);
                std::memcpy(out_tex.pixels.data() + i * 4u, &px, sizeof(px));
            }
        }
        return out_tex.width > 0u && out_tex.height > 0u && !out_tex.pixels.empty();
    } catch (const std::exception&) {
        return false;
    }
}

void AppendTmdPolygon(Span<const sdk::Float3> verts, Span<const sdk::Float3> norms, Span<const ::core::byte> prim_body,
                      u8 mode, CachedTmdMesh& mesh) {
    if ((mode & 0xE0u) != 0x20u || prim_body.size() < 8u) return;
    const bool is_quad = (mode & 0x08u) != 0u;
    const u32 vcount = is_quad ? 4u : 3u;
    if (prim_body.size() < static_cast<usize>(vcount) * 2u) return;

    const usize vidx_off = prim_body.size() - static_cast<usize>(vcount) * 2u;
    std::array<sdk::Float3, 4u> pos{};
    for (u32 k = 0u; k < vcount; ++k) {
        const u16 vi = ::core::LoadLe<u16>(prim_body.data() + vidx_off + static_cast<usize>(k) * 2u);
        if (vi >= verts.size()) return;
        pos[k] = verts[vi];
    }

    const Vec3 fn =
        SafeNormalize(::core::math::Cross(ToVec3(pos[1u]) - ToVec3(pos[0u]), ToVec3(pos[2u]) - ToVec3(pos[0u])),
                      Vec3{0.0f, 1.0f, 0.0f});
    const sdk::Float3 n_out = !norms.empty() ? norms[0u] : FromVec3(fn);
    const std::array<sdk::Float2, 4u> uvs{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
    PbrVertexTangent tbn{};
    SceneProjector::ComputeOrthonormalTbn(pos[0u], pos[1u], pos[2u], uvs[0u], uvs[1u], uvs[2u], n_out, tbn);

    const u32 base_v = static_cast<u32>(mesh.vertices.size());
    for (u32 k = 0u; k < vcount; ++k) {
        mesh.vertices.push_back(sdk::MeshVertex{
            .position = pos[k],
            .uv = uvs[k],
            .color = {0.72f, 0.72f, 0.72f, 1.0f},
            .normal = n_out,
        });
        mesh.tangents.push_back(tbn);
        mesh.aabb_min.x = std::min(mesh.aabb_min.x, pos[k].x);
        mesh.aabb_min.y = std::min(mesh.aabb_min.y, pos[k].y);
        mesh.aabb_min.z = std::min(mesh.aabb_min.z, pos[k].z);
        mesh.aabb_max.x = std::max(mesh.aabb_max.x, pos[k].x);
        mesh.aabb_max.y = std::max(mesh.aabb_max.y, pos[k].y);
        mesh.aabb_max.z = std::max(mesh.aabb_max.z, pos[k].z);
    }
    mesh.indices.push_back(base_v + 0u);
    mesh.indices.push_back(base_v + 1u);
    mesh.indices.push_back(base_v + 2u);
    if (is_quad) {
        mesh.indices.push_back(base_v + 0u);
        mesh.indices.push_back(base_v + 2u);
        mesh.indices.push_back(base_v + 3u);
    }
}

[[nodiscard]] bool DecodeTmdObject(u32 area_id, StrView source_path, Span<const ::core::byte> bytes, usize base,
                                   u32 obj_idx, std::vector<CachedTmdMesh>& out_meshes) {
    const usize entry_off = 12u + static_cast<usize>(obj_idx) * 28u;
    const u32 vert_top = ::core::LoadLe<u32>(bytes.data() + entry_off + 0u);
    const u32 n_vert = ::core::LoadLe<u32>(bytes.data() + entry_off + 4u);
    const u32 norm_top = ::core::LoadLe<u32>(bytes.data() + entry_off + 8u);
    const u32 n_norm = ::core::LoadLe<u32>(bytes.data() + entry_off + 12u);
    const u32 prim_top = ::core::LoadLe<u32>(bytes.data() + entry_off + 16u);
    const u32 n_prim = ::core::LoadLe<u32>(bytes.data() + entry_off + 20u);
    const i32 scale = static_cast<i32>(::core::LoadLe<u32>(bytes.data() + entry_off + 24u));
    if (n_vert == 0u || n_vert > kMaxTmdVertices || n_prim == 0u || n_prim > kMaxTmdPrims) return true;

    const usize v_start = base + vert_top;
    const usize n_start = base + norm_top;
    const usize p_start = base + prim_top;
    if (v_start + static_cast<usize>(n_vert) * 8u > bytes.size() || p_start >= bytes.size()) return false;
    if (n_norm > 0u && n_start + static_cast<usize>(n_norm) * 8u > bytes.size()) return false;

    const f32 unit_scale = std::ldexp(1.0f / 256.0f, std::clamp(scale, -8, 8));
    std::vector<sdk::Float3> verts(n_vert);
    for (u32 i = 0u; i < n_vert; ++i) {
        const usize off = v_start + static_cast<usize>(i) * 8u;
        const i16 vx = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 0u));
        const i16 vy = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 2u));
        const i16 vz = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 4u));
        verts[i] = {static_cast<f32>(vx) * unit_scale, -static_cast<f32>(vy) * unit_scale,
                    static_cast<f32>(vz) * unit_scale};
    }

    std::vector<sdk::Float3> norms(n_norm);
    for (u32 i = 0u; i < n_norm; ++i) {
        const usize off = n_start + static_cast<usize>(i) * 8u;
        const i16 nx = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 0u));
        const i16 ny = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 2u));
        const i16 nz = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 4u));
        norms[i] = FromVec3(SafeNormalize(
            Vec3{static_cast<f32>(nx) / 4096.0f, -static_cast<f32>(ny) / 4096.0f, static_cast<f32>(nz) / 4096.0f},
            Vec3{0.0f, 1.0f, 0.0f}));
    }

    CachedTmdMesh mesh{};
    mesh.area_id = area_id;
    mesh.mesh_id = HashKey64(0x70D0u, source_path, obj_idx);
    mesh.source_path = Str{source_path};
    mesh.aabb_min = {std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max()};
    mesh.aabb_max = {std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(),
                     std::numeric_limits<f32>::lowest()};

    usize cursor = p_start;
    for (u32 p = 0u; p < n_prim; ++p) {
        if (cursor + 4u > bytes.size()) return false;
        const u8 ilen = static_cast<u8>(bytes[cursor + 1u]);
        const u8 mode = static_cast<u8>(bytes[cursor + 3u]);
        cursor += 4u;
        const usize body_bytes = static_cast<usize>(ilen) * 4u;
        if (cursor + body_bytes > bytes.size()) return false;
        AppendTmdPolygon(verts, norms, bytes.subspan(cursor, body_bytes), mode, mesh);
        cursor += body_bytes;
    }
    if (!mesh.vertices.empty()) out_meshes.push_back(std::move(mesh));
    return true;
}

[[nodiscard]] bool ParsePsxTmdPayload(u32 area_id, StrView source_path, Span<const ::core::byte> bytes,
                                      std::vector<CachedTmdMesh>& out_meshes) {
    if (bytes.size() < 12u) return false;
    const u32 id = ::core::LoadLe<u32>(bytes.data());
    const u32 flags = ::core::LoadLe<u32>(bytes.data() + 4u);
    const u32 nobj = ::core::LoadLe<u32>(bytes.data() + 8u);
    if (id != kTmdMagic || nobj == 0u || nobj > kMaxTmdObjects) return false;
    if (12u + static_cast<usize>(nobj) * 28u > bytes.size()) return false;
    const usize base = (flags & 1u) != 0u ? 0u : 12u;

    for (u32 obj = 0u; obj < nobj; ++obj) {
        if (!DecodeTmdObject(area_id, source_path, bytes, base, obj, out_meshes)) return false;
    }
    return !out_meshes.empty();
}

void IngestEmiMapEntry(const bof3::assets::formats::EmiEntry& entry, CachedEmiAreaAsset& asset) {
    try {
        const auto parsed = bof3::assets::formats::ParseArea(entry.payload);
        const auto& layout = parsed.Layout();
        asset.map_width = layout.width;
        asset.map_height = layout.height;
        asset.tile_count = static_cast<u32>(layout.tiles.size());
        asset.cell_count = static_cast<u32>(layout.cells.size());
        asset.tiles.reserve(layout.tiles.size());
        for (const auto& mt : layout.tiles) {
            asset.tiles.push_back(sim_field::FieldTile{.corners = mt.corners, .code = mt.code, .grid = mt.grid});
        }
    } catch (const std::exception&) {
    }
}

void IngestEmiPaletteEntry(const bof3::assets::formats::EmiEntry& entry, u32 area_id, StrView emi_path,
                           CachedEmiAreaAsset& asset) {
    try {
        const auto pal = bof3::assets::formats::ParsePalette(entry.ram_ptr, entry.payload,
                                                             bof3::assets::formats::kUsaAddresses.palettes);
        if (pal.colors.empty()) return;
        ProjectedClutAtlas clut{};
        clut.palette_id = HashKey64(0xE1C1u, emi_path, entry.ram_ptr);
        clut.area_id = area_id;
        clut.colors_per_row = 16u;
        clut.row_count = static_cast<u16>(std::max<usize>(1u, pal.colors.size() / 16u));
        clut.source = AssetDescriptorSource::RetailEmiArchive;
        clut.source_emi_path = Str{emi_path};
        clut.rgba8888.reserve(pal.colors.size());
        for (u16 c : pal.colors) clut.rgba8888.push_back(PsxBgr555ToRgba8888(c));
        asset.cluts.push_back(std::move(clut));
    } catch (const std::exception&) {
    }
}

void IngestEmiRawTextureEntry(const bof3::assets::formats::EmiEntry& entry, usize idx, u32 area_id, StrView emi_path,
                              CachedEmiAreaAsset& asset) {
    try {
        const auto tex_data = bof3::assets::formats::ParseTexture(entry.ram_ptr, entry.payload);
        if (tex_data.image.words.empty()) return;
        ProjectedTextureAtlas tex{};
        tex.texture_id = HashKey64(0xE151u, emi_path, entry.ram_ptr + static_cast<u32>(idx));
        tex.clut_palette_id = asset.cluts.empty() ? 0u : asset.cluts.front().palette_id;
        tex.area_id = area_id;
        tex.width = static_cast<u32>(tex_data.image.width) * 4u;
        tex.height = tex_data.image.height;
        tex.format = sdk::kTextureFormatR8Indexed;
        tex.tim_bpp = 4u;
        tex.nearest = true;
        tex.source = AssetDescriptorSource::RetailEmiArchive;
        tex.source_emi_path = Str{emi_path};
        tex.pixels.reserve(tex_data.image.words.size() * 4u);
        for (u16 word : tex_data.image.words) {
            for (u32 shift = 0u; shift < 16u; shift += 4u) {
                tex.pixels.push_back(static_cast<::core::byte>((static_cast<u32>(word) >> shift) & 0x0Fu));
            }
        }
        if (tex.width > 0u && tex.height > 0u && !tex.pixels.empty()) asset.textures.push_back(std::move(tex));
    } catch (const std::exception&) {
    }
}

void IngestEmiEntry(const bof3::assets::formats::EmiEntry& entry, usize idx, u32 area_id, StrView emi_path,
                    CachedEmiAreaAsset& asset) {
    if (entry.payload.empty()) return;
    const auto& addrs = bof3::assets::formats::kUsaAddresses;
    if (entry.file_type == 0u && entry.ram_ptr == addrs.map) {
        IngestEmiMapEntry(entry, asset);
    } else if (entry.file_type == 0u && entry.ram_ptr >= addrs.palettes.begin &&
               entry.ram_ptr <= addrs.palettes.last_start) {
        IngestEmiPaletteEntry(entry, area_id, emi_path, asset);
    } else if (entry.payload.size() >= 20u && ::core::LoadLe<u32>(entry.payload.data()) == kTimMagic) {
        ProjectedTextureAtlas tex{};
        Opt<ProjectedClutAtlas> clut{};
        if (DecodeTimPayload(HashKey64(0xE171u, emi_path, idx), HashKey64(0xE172u, emi_path, idx), area_id, emi_path,
                             entry.payload, tex, clut)) {
            tex.source = AssetDescriptorSource::RetailEmiArchive;
            asset.textures.push_back(std::move(tex));
            if (clut.has_value()) {
                clut->source = AssetDescriptorSource::RetailEmiArchive;
                asset.cluts.push_back(std::move(*clut));
            }
        }
    } else if (entry.payload.size() >= 12u && ::core::LoadLe<u32>(entry.payload.data()) == kTmdMagic) {
        (void)ParsePsxTmdPayload(area_id, emi_path, entry.payload, asset.tmd_meshes);
    } else if (entry.file_type == 1u && entry.payload.size() >= 8u) {
        IngestEmiRawTextureEntry(entry, idx, area_id, emi_path, asset);
    }
}

[[nodiscard]] AreaAssetBindings ResolveAreaBindings(const SceneProjectionInput& input, const AttachedAssetCache& cache,
                                                    ProjectedSceneFrame& out) {
    AreaAssetBindings b{};
    b.area_proto = FindAreaPrototype(input.catalog, out.area_id, input.phase);
    for (const auto& a : cache.areas) {
        if (a.area_id == out.area_id) {
            b.attached_emi = &a;
            break;
        }
    }
    b.emi_path = (b.attached_emi != nullptr && !b.attached_emi->emi_path.empty())
                     ? b.attached_emi->emi_path
                     : ((b.area_proto != nullptr && !b.area_proto->emi_path.empty())
                            ? b.area_proto->emi_path
                            : std::format("bin/world00/area{:03}.emi", out.area_id));
    b.clut_id = HashKey64(0xA4EA'C107ull, b.emi_path, out.area_id);
    b.tex_id = HashKey64(0xA4EA'7E10ull, b.emi_path, out.area_id);

    if (b.attached_emi != nullptr) {
        for (const auto& c : b.attached_emi->cluts) AppendClutIfMissing(out, c);
        for (const auto& t : b.attached_emi->textures) AppendTextureIfMissing(out, t);
        if (!b.attached_emi->cluts.empty()) b.clut_id = b.attached_emi->cluts.front().palette_id;
        if (!b.attached_emi->textures.empty()) b.tex_id = b.attached_emi->textures.front().texture_id;
    }
    for (const auto& c : cache.tim_cluts) {
        if (c.area_id == out.area_id || c.area_id == 0u) AppendClutIfMissing(out, c);
    }
    for (const auto& t : cache.tims) {
        if (t.area_id == out.area_id || t.area_id == 0u) AppendTextureIfMissing(out, t);
    }

    const sdk::ColorRGBA area_base =
        (input.phase == sim_world::GamePhase::Fishing) ? sdk::ColorRGBA{0.20f, 0.54f, 0.72f, 1.0f}
        : (input.phase == sim_world::GamePhase::Camp)  ? sdk::ColorRGBA{0.34f, 0.50f, 0.30f, 1.0f}
                                                       : sdk::ColorRGBA{0.46f, 0.56f, 0.38f, 1.0f};
    AppendClutIfMissing(out, BuildCatalogClut(b.clut_id, out.area_id, b.emi_path, area_base,
                                              sdk::ColorRGBA{0.78f, 0.74f, 0.66f, 1.0f}));
    AppendTextureIfMissing(out, BuildCatalogIndexedTexture(b.tex_id, b.clut_id, out.area_id, b.emi_path, 32u, 32u));
    return b;
}

void EmitSpecialProps(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                      const AreaAssetBindings& bindings, ProjectedSceneFrame& out) {
    for (const auto& prop : input.chrysm_props) {
        SurfaceMaterialSpec mat = SceneProjector::BuildChrysmMaterial(prop.broken_shard, policy);
        mat.albedo_tex_id = prop.albedo_tex_id != 0u ? prop.albedo_tex_id : bindings.tex_id;
        mat.normal_tex_id = prop.normal_tex_id;
        EmitPrismMesh(out,
                      PrismMeshDesc{.draw_id = prop.entity_id,
                                    .center = prop.position,
                                    .half_ext = prop.half_extents,
                                    .is_occluder = true,
                                    .clut_id = bindings.clut_id,
                                    .source_emi = bindings.emi_path},
                      mat);
    }
    const bool vanilla = policy.IsVanilla();
    for (const auto& prop : input.dragon_gene_props) {
        SurfaceMaterialSpec mat = SceneProjector::BuildDragonGeneMaterial(prop.gene_id, prop.reactivity, policy);
        mat.albedo_tex_id = prop.albedo_tex_id != 0u ? prop.albedo_tex_id : bindings.tex_id;
        mat.normal_tex_id = prop.normal_tex_id;
        EmitPrismMesh(out,
                      PrismMeshDesc{.draw_id = prop.entity_id,
                                    .center = prop.position,
                                    .half_ext = {prop.radius, prop.radius, prop.radius},
                                    .is_occluder = true,
                                    .clut_id = bindings.clut_id,
                                    .source_emi = bindings.emi_path},
                      mat);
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
}

u32 EmitAreaGeometryAndTmds(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                            const AttachedAssetCache& cache, const AreaAssetBindings& bindings,
                            ProjectedSceneFrame& out) {
    const bool use_field_grid =
        input.field != nullptr && !input.field->Map().Empty() &&
        (input.phase == sim_world::GamePhase::Field || input.phase == sim_world::GamePhase::Dialogue ||
         input.phase == sim_world::GamePhase::Shop || input.phase == sim_world::GamePhase::Cutscene);

    if (use_field_grid) {
        EmitTerrainBucket(input.field->Map(), policy, bindings, out);
    } else if (bindings.attached_emi != nullptr && !bindings.attached_emi->tiles.empty()) {
        for (u8 bucket = 0u; bucket < 3u; ++bucket) {
            EmitTileSpanBucket(TileBucketSource{.tiles = bindings.attached_emi->tiles,
                                                .width = bindings.attached_emi->map_width,
                                                .height = bindings.attached_emi->map_height,
                                                .bucket = bucket,
                                                .source = AssetDescriptorSource::RetailEmiArchive,
                                                .bindings = &bindings},
                               policy, out);
        }
    } else {
        EmitPhaseCatalogGeometry(input.phase, bindings, policy, out);
    }

    u32 tmd_count = 0u;
    if (bindings.attached_emi != nullptr) {
        for (const auto& tmd : bindings.attached_emi->tmd_meshes) {
            EmitAttachedTmdMesh(tmd, policy, bindings, out);
            ++tmd_count;
        }
    }
    for (const auto& tmd : cache.tmds) {
        if (tmd.area_id == out.area_id || tmd.area_id == 0u) {
            EmitAttachedTmdMesh(tmd, policy, bindings, out);
            ++tmd_count;
        }
    }
    return tmd_count;
}

void PopulateEmiSummary(const AreaAssetBindings& bindings, u32 tmd_count, ProjectedSceneFrame& out) {
    out.emi_summary.area_id = out.area_id;
    out.emi_summary.emi_path = bindings.emi_path;
    out.emi_summary.backed_by_raw_emi = (bindings.attached_emi != nullptr);
    if (bindings.attached_emi != nullptr) {
        out.emi_summary.map_width = bindings.attached_emi->map_width;
        out.emi_summary.map_height = bindings.attached_emi->map_height;
        out.emi_summary.tile_count = bindings.attached_emi->tile_count;
        out.emi_summary.cell_count = bindings.attached_emi->cell_count;
    } else if (bindings.area_proto != nullptr) {
        out.emi_summary.map_width = bindings.area_proto->width;
        out.emi_summary.map_height = bindings.area_proto->height;
        out.emi_summary.tile_count = bindings.area_proto->tile_count;
        out.emi_summary.cell_count = bindings.area_proto->cell_count;
    }
    out.emi_summary.tmd_object_count = tmd_count;
    out.emi_summary.tim_texture_count = static_cast<u32>(out.textures.size());
    out.emi_summary.clut_bank_count = static_cast<u32>(out.clut_palettes.size());
}

} // namespace

bool SceneProjector::AttachAreaEmiBytes(u32 area_id, StrView emi_path, Span<const ::core::byte> emi_bytes) {
    if (emi_bytes.size() < bof3::assets::formats::kEmiHeaderSize) return false;
    try {
        const auto emi = bof3::assets::formats::ParseEmi(emi_bytes);
        CachedEmiAreaAsset asset{};
        asset.area_id = area_id;
        asset.emi_path = Str{emi_path};
        for (usize idx = 0u; idx < emi.entries.size(); ++idx) {
            IngestEmiEntry(emi.entries[idx], idx, area_id, emi_path, asset);
        }
        if (asset.tiles.empty() && asset.cluts.empty() && asset.textures.empty() && asset.tmd_meshes.empty()) {
            return false;
        }
        for (auto& existing : m_attached.areas) {
            if (existing.area_id == area_id) {
                existing = std::move(asset);
                return true;
            }
        }
        m_attached.areas.push_back(std::move(asset));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool SceneProjector::AttachTimBytes(u64 texture_id, u64 palette_id, u32 area_id, StrView source_path,
                                    Span<const ::core::byte> tim_bytes) {
    ProjectedTextureAtlas tex{};
    Opt<ProjectedClutAtlas> clut{};
    if (!DecodeTimPayload(texture_id, palette_id, area_id, source_path, tim_bytes, tex, clut)) return false;
    m_attached.tims.push_back(std::move(tex));
    if (clut.has_value()) m_attached.tim_cluts.push_back(std::move(*clut));
    return true;
}

bool SceneProjector::AttachTmdBytes(u32 area_id, StrView source_path, Span<const ::core::byte> tmd_bytes) {
    std::vector<CachedTmdMesh> parsed;
    if (!ParsePsxTmdPayload(area_id, source_path, tmd_bytes, parsed)) return false;
    for (auto& m : parsed) m_attached.tmds.push_back(std::move(m));
    return true;
}

bool SceneProjector::HasAttachedAreaEmi(u32 area_id) const noexcept {
    for (const auto& area : m_attached.areas) {
        if (area.area_id == area_id) return true;
    }
    return false;
}

SceneActorStateSnapshot SceneProjector::CaptureActors(const sim_field::FieldEngine& field,
                                                      const sim_battle::BattleState* battle,
                                                      const sim_minigames::FishingState* fishing,
                                                      sim_world::GamePhase phase, u64 tick, u64 cut_epoch) {
    return CaptureActors(ActorCaptureContext{
        .field = &field,
        .battle = battle,
        .fishing = fishing,
        .phase = phase,
        .tick = tick,
        .cut_epoch = cut_epoch,
    });
}

SceneActorStateSnapshot SceneProjector::CaptureActors(const ActorCaptureContext& ctx) {
    SceneActorStateSnapshot snap{};
    snap.tick = ctx.tick;
    snap.cut_epoch = ctx.cut_epoch;
    if (ctx.field != nullptr) {
        snap.area_id = ctx.field->CurrentAreaId();
        const auto& cam = ctx.field->Camera().State();
        snap.camera_target = {static_cast<f32>(cam.scroll_x_fixed) * kFixedToFloat,
                              static_cast<f32>(cam.height) * kHeightUnitScale,
                              static_cast<f32>(cam.scroll_y_fixed) * kFixedToFloat};
        snap.camera_angles = {static_cast<f32>(cam.angle.vx) * kAngleUnitsToRad,
                              static_cast<f32>(cam.angle.vy) * kAngleUnitsToRad,
                              static_cast<f32>(cam.angle.vz) * kAngleUnitsToRad};
        snap.camera_distance = 12.0f + static_cast<f32>(cam.offset_z) * 0.01f;
    }

    switch (ctx.phase) {
    case sim_world::GamePhase::Battle:
        CaptureBattleActors(ctx.battle, ctx.party, ctx.catalog, snap);
        break;
    case sim_world::GamePhase::Fishing:
        if (ctx.fishing != nullptr) CaptureFishingActors(*ctx.fishing, snap);
        break;
    case sim_world::GamePhase::WorldMap:
        CaptureWorldMapActors(ctx.world_nav, ctx.party, snap);
        break;
    case sim_world::GamePhase::Camp:
        CaptureCampActors(ctx.party, ctx.catalog, snap);
        break;
    case sim_world::GamePhase::FairyVillage:
        CaptureFairyVillageActors(ctx.fairy_village, snap);
        break;
    default:
        if (ctx.field != nullptr) CaptureFieldActors(*ctx.field, ctx.party, ctx.catalog, snap);
        break;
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
    mat.srgb_albedo =
        broken_shard ? sdk::ColorRGBA{0.62f, 0.25f, 0.90f, 1.0f} : sdk::ColorRGBA{0.58f, 0.22f, 0.88f, 1.0f};
    mat.linear_albedo = SrgbToLinear(mat.srgb_albedo);
    mat.ao = 1.0f;
    mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
    if (policy.pbr_materials && !policy.IsVanilla()) {
        const f32 peak = std::max({mat.linear_albedo.x, mat.linear_albedo.y, mat.linear_albedo.z, 1e-4f});
        mat.roughness = broken_shard ? 0.16f : 0.12f;
        mat.fresnel_sheen = broken_shard ? 0.72f : 0.88f;
        mat.ior = 1.54f;
        mat.emissive_rgb = {mat.linear_albedo.x / peak, mat.linear_albedo.y / peak, mat.linear_albedo.z / peak};
        mat.emissive_intensity = broken_shard ? 0.18f : 0.26f;
        mat.reactivity = 0.35f;
        mat.draw_meta_flags = sdk::kDrawMetaFlagOccluder;
    } else {
        mat.roughness = 0.80f;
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
    }
    out.area_id = ResolveActiveAreaId(input);

    const AreaAssetBindings bindings = ResolveAreaBindings(input, m_attached, out);
    Vec3 cam_pos{};
    PopulateCameraAndEnvironment(input, policy, can_interp, static_cast<f32>(out.interpolation_alpha), out, cam_pos);

    const u32 tmd_count = EmitAreaGeometryAndTmds(input, policy, m_attached, bindings, out);
    EmitSpecialProps(input, policy, bindings, out);
    FinalizeMeshDraws(out);
    ProjectActorsWithComposition(input, policy, static_cast<f32>(out.interpolation_alpha), cam_pos, bindings.emi_path,
                                 out);
    PopulateEmiSummary(bindings, tmd_count, out);
    return out;
}

void SceneProjector::PopulateRenderFrameOutput(const ProjectedSceneFrame& frame, ::sim::RenderFrameOutput& out) const {
    out.clear_color = {frame.environment.clear_color.r, frame.environment.clear_color.g,
                       frame.environment.clear_color.b, frame.environment.clear_color.a};

    out.camera.target = ToVec3(frame.camera.target);
    out.camera.angles = ToVec3(frame.camera.angles);
    out.camera.rotation =
        Vec4{frame.camera.rotation.x, frame.camera.rotation.y, frame.camera.rotation.z, frame.camera.rotation.w};
    out.camera.distance = frame.camera.distance;
    out.camera.focal_length = frame.camera.focal_length;
    out.camera.near_plane = frame.camera.near_plane;
    out.camera.far_plane = frame.camera.far_plane;
    out.camera.cut_epoch = frame.camera.cut_epoch;
    out.camera.allow_widescreen = frame.camera.allow_widescreen;
    out.camera.active = true;

    out.environment.clear_color = out.clear_color;
    out.environment.ambient_color = {frame.environment.ambient_color.r, frame.environment.ambient_color.g,
                                     frame.environment.ambient_color.b, frame.environment.ambient_color.a};
    out.environment.sun_direction = ToVec3(frame.environment.sun_direction);
    out.environment.sun_color = {frame.environment.sun_color.r, frame.environment.sun_color.g,
                                 frame.environment.sun_color.b, frame.environment.sun_color.a};
    out.environment.weather_kind = frame.environment.weather_kind;
    out.environment.weather_intensity = frame.environment.weather_intensity;
    out.environment.time_of_day = frame.environment.time_of_day;
    out.environment.tonemap = frame.environment.tonemap;
    out.environment.interior = frame.environment.interior;
    out.environment.widescreen_mode = frame.environment.widescreen_mode;
    out.environment.hd_lighting = frame.environment.hd_lighting;
    out.environment.presentation_phase = frame.environment.presentation_phase;
    out.environment.warp_epoch = frame.environment.warp_epoch;

    out.textures.reserve(out.textures.size() + frame.textures.size());
    for (const auto& tex : frame.textures) {
        ::sim::SceneTexture st{};
        st.id = tex.texture_id;
        st.width = tex.width;
        st.height = tex.height;
        st.rgba8 = tex.pixels;
        st.revision = frame.tick + 1u;
        st.nearest = tex.nearest;
        st.format = tex.format;
        out.textures.push_back(std::move(st));
    }

    out.palettes.reserve(out.palettes.size() + frame.clut_palettes.size());
    for (const auto& clut : frame.clut_palettes) out.palettes.emplace_back(clut.palette_id, clut.rgba8888);

    out.world_meshes.reserve(out.world_meshes.size() + frame.area_meshes.size());
    for (const auto& am : frame.area_meshes) {
        ::sim::SceneMesh sm{};
        sm.vertices.reserve(am.vertex_count);
        for (usize v = 0u; v < am.vertex_count; ++v) {
            const auto& mv = frame.vertices[am.vertex_offset + v];
            sm.vertices.push_back(::sim::SceneVertex{
                .position = ToVec3(mv.position),
                .uv = Vec2{mv.uv.x, mv.uv.y},
                .color = Vec4{mv.color.r, mv.color.g, mv.color.b, mv.color.a},
                .normal = ToVec3(mv.normal),
            });
        }
        sm.indices.reserve(am.index_count);
        const u32 base_v = static_cast<u32>(am.vertex_offset);
        for (usize idx = 0u; idx < am.index_count; ++idx) {
            const u32 raw_idx = frame.indices[am.index_offset + idx];
            sm.indices.push_back(raw_idx >= base_v ? (raw_idx - base_v) : 0u);
        }
        sm.texture_id = am.material.albedo_tex_id;
        sm.brightmap_id = am.material.emissive_tex_id;
        sm.layer = (am.material.kind == SurfaceMaterialKind::Water) ? 2u : 1u;
        sm.blend = ::sim::BlendMode::Alpha;
        sm.depth_test = true;
        sm.depth_write = (am.material.kind != SurfaceMaterialKind::Water);
        sm.palette_id = am.clut_palette_id;
        sm.palette_row = am.clut_row;
        out.world_meshes.push_back(std::move(sm));
    }

    out.world_sprites.reserve(out.world_sprites.size() + frame.sprites.size());
    for (const auto& sd : frame.sprites) {
        ::sim::SceneSprite ss{};
        ss.position = ToVec3(sd.position);
        ss.size = Vec2{sd.size.x, sd.size.y};
        ss.pivot = Vec2{sd.pivot.x, sd.pivot.y};
        ss.uv_min = Vec2{sd.uv_min.x, sd.uv_min.y};
        ss.uv_max = Vec2{sd.uv_max.x, sd.uv_max.y};
        ss.color = Vec4{sd.color.r, sd.color.g, sd.color.b, sd.color.a};
        ss.texture_id = sd.texture_id;
        ss.brightmap_id = sd.brightmap_id;
        ss.layer = sd.layer;
        ss.blend = ::sim::BlendMode::Alpha;
        ss.world_space = sd.world_space;
        ss.mirror = sd.mirror;
        ss.depth_test = sd.depth_test;
        ss.depth_write = sd.depth_write;
        ss.palette_id = sd.palette_id;
        ss.palette_row = sd.palette_row;
        ss.sprite_key_hash = sd.sprite_key_hash;
        ss.joint_u = sd.joint_u;
        ss.joint_v = sd.joint_v;
        ss.joint_size = sd.joint_size;
        ss.area_id = sd.area_id;
        out.world_sprites.push_back(std::move(ss));
    }

    out.draw_meta.insert(out.draw_meta.end(), frame.draw_metas.begin(), frame.draw_metas.end());
    out.local_lights.insert(out.local_lights.end(), frame.local_lights.begin(), frame.local_lights.end());
    out.vfx_cues.insert(out.vfx_cues.end(), frame.vfx_cues.begin(), frame.vfx_cues.end());
    out.location = frame.emi_summary.emi_path;
}

::sim::RenderFrameOutput SceneProjector::ProjectToRenderFrameOutput(const SceneProjectionInput& input,
                                                                    const EnhancementPolicy& policy) const {
    const ProjectedSceneFrame projected = Project(input, policy);
    ::sim::RenderFrameOutput out{};
    PopulateRenderFrameOutput(projected, out);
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
