#include <bof3/adapter/legacy_coord_adapter.hpp>
#include <bof3/assets/schema/map_geometry.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/field/field_camera.hpp>
#include <bof3/sim/minigames/fairy_village_sim.hpp>
#include <bof3/sim/minigames/fishing_sim.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <bof3/view/scene_projector.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math.hpp>
#include <engine/core/math/color.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <utility>

namespace bof3::view {

namespace {

inline constexpr f32 kPi = std::numbers::pi_v<f32>;

// The field projects a cell as 128 units and halves the simulation height before projection.
inline constexpr f32 kFixedToFloat = 1.0f / 65536.0f;
inline constexpr f32 kAngleUnitsToRad = (2.0f * kPi) / 4096.0f;
inline constexpr f32 kAlphaCutoutDefault = 0.5f;
inline constexpr u64 kDynamicMeshDrawIdTag = 1ULL << 61u;
inline constexpr u64 kDrawIdPayloadMask = (1ULL << 60u) - 1ULL;
inline constexpr sdk::Float3 kCampHearth{4.0f, 0.0f, 4.0f};
inline constexpr u32 kCampDefaultAreaId = 90u;
inline constexpr u32 kFishingDefaultAreaId = 30u;
inline constexpr u32 kWorldMapDefaultAreaId = 16u;
inline constexpr u32 kBattleDefaultAreaId = 20u;
inline constexpr u32 kFairyDefaultAreaId = 160u;

inline constexpr usize kEmiPathBufSize = 64u;

struct AreaAssetBindings {
    u64 tex_id = 0u;
    u64 clut_id = 0u;
    std::array<char, kEmiPathBufSize> emi_path_buf{};
    StrView emi_path{};
    const data::AreaPrototype* area_proto = nullptr;
    const CachedEmiAreaAsset* attached_emi = nullptr;
    const AttachedAssetCache* assets = nullptr;
};

struct PrismMeshDesc {
    u64 draw_id = 0u;
    sdk::Float3 center{0.0f, 0.0f, 0.0f};
    sdk::Float3 half_ext{0.5f, 0.5f, 0.5f};
    bool is_occluder = true;
    u64 clut_id = 0u;
    StrView source_emi{};
};

[[nodiscard]] Vec3 ToVec3(sdk::Float3 v) noexcept {
    return Vec3{v.x, v.y, v.z};
}

[[nodiscard]] sdk::Float3 FromVec3(Vec3 v) noexcept {
    return {v.x, v.y, v.z};
}

[[nodiscard]] Vec3 SafeNormalize(Vec3 v, Vec3 fallback) noexcept {
    const f32 len2 = ::core::math::LengthSq(v);
    constexpr f32 kMinVectorLengthSq = 1e-10f;
    if (len2 <= kMinVectorLengthSq) return fallback;
    return v * (1.0f / std::sqrt(len2));
}

[[nodiscard]] Vec3 FallbackTangentForNormal(Vec3 n) noexcept {
    const Vec3 ref = std::fabs(n.y) < 0.95f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    return SafeNormalize(::core::math::Cross(ref, n), Vec3{1.0f, 0.0f, 0.0f});
}

[[nodiscard]] u64 MakeActorSpriteKeyHash(u32 area_id, u32 character_id, VisualActorRole role) noexcept {
    u64 h = ::core::kFnv1a64OffsetBasis;
    const auto mix = [&h](u64 v) noexcept {
        h ^= v;
        h *= ::core::kFnv1a64Prime;
    };
    mix(area_id);
    mix(character_id);
    mix(static_cast<u64>(role));
    return h;
}

} // namespace

void ProjectedMeshBuffers::AppendQuadWithTbn(usize vertex_offset, const std::array<sdk::Float3, kQuadSize>& pos,
                                             const std::array<sdk::Float2, kQuadSize>& uvs, sdk::ColorRGBA color,
                                             QuadShading shading) {
    const u32 base = static_cast<u32>(vertices.size() - vertex_offset);
    const Vec3 p0 = ToVec3(pos[0u]);
    constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};
    // Triangular walls repeat a corner. Their zero-area half contributes no tilt.
    const bool terrain = shading == QuadShading::Terrain;
    const auto fallback = terrain ? Vec3{0.0f} : kUp;
    const Vec3 diagonal = ToVec3(pos[2u]) - p0;
    const auto n0 = SafeNormalize(::core::math::Cross(ToVec3(pos[1u]) - p0, diagonal), fallback);
    const auto n1 = SafeNormalize(::core::math::Cross(diagonal, ToVec3(pos[3u]) - p0), fallback);
    const auto basis = [&](usize first, sdk::Float3 normal) {
        PbrVertexTangent tbn{};
        SceneProjector::ComputeOrthonormalTbn(pos[0], pos[first], pos[first + 1], uvs[0], uvs[first], uvs[first + 1],
                                              normal, tbn);
        return tbn;
    };
    // On folded tiles the hidden slope can point away from the light. Each triangle
    // needs its own normal at the diagonal to keep that slope from darkening its neighbor.
    if (terrain && n0 != n1 && n0 != Vec3{0.0f} && n1 != Vec3{0.0f}) {
        const auto append_face = [&](usize face, sdk::Float3 normal) {
            const auto tbn = basis(face, normal);
            for (const usize i : {usize{0}, face, face + 1u}) {
                indices.push_back(static_cast<u32>(vertices.size() - vertex_offset));
                vertices.push_back({pos[i], uvs[i], color, normal});
                tangents.push_back(tbn);
            }
        };
        append_face(1u, FromVec3(n0));
        append_face(2u, FromVec3(n1));
        return;
    }
    const auto shared = FromVec3(SafeNormalize(n0 + n1, kUp));
    const auto tbn0 = basis(n0 == Vec3{0.0f} ? 2u : 1u, shared);
    const auto tbn1 = n1 == Vec3{0.0f} ? tbn0 : basis(2u, shared);

    for (usize i = 0u; i < pos.size(); ++i) {
        vertices.push_back(sdk::MeshVertex{
            .position = pos[i],
            .uv = uvs[i],
            .color = color,
            .normal = shared,
        });
        tangents.push_back(i + 1u == pos.size() ? tbn1 : tbn0);
    }

    indices.insert(indices.end(), {base, base + 1u, base + 2u, base, base + 2u, base + kQuadSize - 1u});
}

namespace {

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
    out.AppendQuadWithTbn(v_off, {{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}, uvs, mat.srgb_albedo);
    out.AppendQuadWithTbn(v_off, {{{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}}, uvs, mat.srgb_albedo);
    out.AppendQuadWithTbn(v_off, {{{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}}, uvs, mat.srgb_albedo);
    out.AppendQuadWithTbn(v_off, {{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}}, uvs, mat.srgb_albedo);
    out.AppendQuadWithTbn(v_off, {{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}}, uvs, mat.srgb_albedo);

    ProjectedAreaMesh& area_mesh = out.EmplaceAreaMesh();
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
    area_mesh.source_emi_path.assign(desc.source_emi.data(), desc.source_emi.size());
}

constexpr u32 kCellTypeShift = static_cast<u32>(std::countr_zero(kCellCodeTypeMask));
using TileMaterials = std::array<SurfaceMaterialSpec, 1u + (kCellCodeTypeMask >> kCellTypeShift)>;
constexpr std::array kTileLayers{
    SurfaceMaterialKind::Terrain,
    SurfaceMaterialKind::RaisedProp,
    SurfaceMaterialKind::Water,
};

struct TileGrid {
    Span<const sim_field::FieldTile> tiles{};
    u32 width = 0u;
    u32 height = 0u;
    AssetDescriptorSource source = AssetDescriptorSource::CatalogMetadata;
    sdk::Float2 origin{};

    void AppendLayer(usize layer, const AreaAssetBindings& bindings, const TileMaterials& materials,
                     ProjectedSceneFrame& out) const;
};

void TileGrid::AppendLayer(usize layer, const AreaAssetBindings& bindings, const TileMaterials& materials,
                           ProjectedSceneFrame& out) const {
    constexpr f32 kPropHeight = 0.85f;
    const bool raised = kTileLayers[layer] == SurfaceMaterialKind::RaisedProp;
    const f32 raise = raised ? kPropHeight : 0.0f;
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();
    ProjectedAreaMesh mesh{};
    constexpr std::array<sdk::Float2, kQuadSize> kUvs{{{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}}};
    for (usize idx = 0u; idx < tiles.size(); ++idx) {
        const auto& tile = tiles[idx];
        const auto& mat = materials[(tile.code & kCellCodeTypeMask) >> kCellTypeShift];
        if (mat.kind != kTileLayers[layer]) continue;
        const f32 x0 = origin.x + static_cast<f32>(idx % width) * kCellWorldSize;
        const usize row = idx / width;
        const f32 z0 = origin.y + static_cast<f32>(row) * kCellWorldSize;
        const std::array<sdk::Float3, kQuadSize> quad{{
            {x0, static_cast<f32>(tile.corners[0u]) * kHeightUnitScale + raise, z0},
            {x0, static_cast<f32>(tile.corners[2u]) * kHeightUnitScale + raise, z0 + kCellWorldSize},
            {x0 + kCellWorldSize, static_cast<f32>(tile.corners[3u]) * kHeightUnitScale + raise, z0 + kCellWorldSize},
            {x0 + kCellWorldSize, static_cast<f32>(tile.corners[1u]) * kHeightUnitScale + raise, z0},
        }};
        if (out.vertices.size() == v_off) {
            mesh.material = mat;
            mesh.material.albedo_tex_id = bindings.tex_id;
            mesh.aabb_min = mesh.aabb_max = quad.front();
        }
        out.AppendQuadWithTbn(v_off, quad, kUvs, mat.srgb_albedo);
        mesh.ExpandBounds(quad);
    }
    if (out.vertices.size() == v_off) return;
    mesh.draw_id = GroundDrawId(out.area_id) + layer;
    mesh.vertex_offset = v_off;
    mesh.vertex_count = out.vertices.size() - v_off;
    mesh.index_offset = i_off;
    mesh.index_count = out.indices.size() - i_off;
    mesh.is_occluder = raised;
    mesh.casts_shadow = raised;
    mesh.clut_palette_id = bindings.clut_id;
    const auto palette = std::ranges::find(out.clut_palettes, mesh.clut_palette_id, &ProjectedClutAtlas::palette_id);
    if (palette != out.clut_palettes.end() && layer < palette->row_count) mesh.clut_row = static_cast<u16>(layer);
    mesh.asset_source = source;
    auto& dst = out.EmplaceAreaMesh();
    auto reused_path = std::move(dst.source_emi_path);
    reused_path.assign(bindings.emi_path.data(), bindings.emi_path.size());
    dst = std::move(mesh);
    dst.source_emi_path = std::move(reused_path);
}

[[nodiscard]] TileGrid SampleMapTiles(const sim_field::FieldMapGrid& map, std::vector<sim_field::FieldTile>& tiles) {
    const u32 width = map.Width();
    const u32 height = map.Height();
    tiles.reserve(static_cast<usize>(width) * static_cast<usize>(height));
    for (u32 cy = 0u; cy < height; ++cy) {
        for (u32 cx = 0u; cx < width; ++cx) {
            const auto* t = map.TileAt(static_cast<i32>(cx), static_cast<i32>(cy));
            tiles.push_back(t != nullptr ? *t : sim_field::FieldTile{});
        }
    }
    return {tiles, width, height};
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

[[nodiscard]] bool SubmitAtlases(const sdk::HostServiceTable& services, const ProjectedSceneFrame& frame) noexcept {
    const auto render = sdk::HostServices{&services}.Render();
    for (const auto& clut : frame.clut_palettes) {
        if (!render.SetPalette(clut.palette_id, clut.rgba8888.data(), clut.rgba8888.size())) return false;
    }
    return std::ranges::all_of(frame.textures, [&](const ProjectedTextureAtlas& t) {
        const auto bytes = t.Pixels();
        const auto* pixels = reinterpret_cast<const u8*>(bytes.data());
        const sdk::TextureUpload upload{t.texture_id, t.width, t.height, pixels, bytes.size(), t.nearest, t.format};
        return render.UploadTexture(upload);
    });
}

void AppendClutIfMissing(ProjectedSceneFrame& out, const ProjectedClutAtlas& clut) {
    if (std::ranges::contains(out.clut_palettes, clut.palette_id, &ProjectedClutAtlas::palette_id)) return;
    auto& dst = out.EmplaceClut();
    dst.palette_id = clut.palette_id;
    dst.area_id = clut.area_id;
    dst.row_count = clut.row_count;
    dst.colors_per_row = clut.colors_per_row;
    dst.source = clut.source;
    dst.source_emi_path.assign(clut.source_emi_path.data(), clut.source_emi_path.size());
    dst.rgba8888.assign(clut.rgba8888.begin(), clut.rgba8888.end());
}

void AppendTextureIfMissing(ProjectedSceneFrame& out, const ProjectedTextureAtlas& tex) {
    if (std::ranges::contains(out.textures, tex.texture_id, &ProjectedTextureAtlas::texture_id)) return;
    auto& dst = out.EmplaceTexture();
    dst.texture_id = tex.texture_id;
    dst.revision = tex.revision;
    dst.clut_palette_id = tex.clut_palette_id;
    dst.area_id = tex.area_id;
    dst.width = tex.width;
    dst.height = tex.height;
    dst.format = tex.format;
    dst.tim_bpp = tex.tim_bpp;
    dst.nearest = tex.nearest;
    dst.source = tex.source;
    dst.source_emi_path.assign(tex.source_emi_path.data(), tex.source_emi_path.size());
    dst.shared_pixels = tex.shared_pixels;
    if (!dst.shared_pixels) dst.pixels.assign(tex.pixels.begin(), tex.pixels.end());
}

constexpr u32 kCatalogBitsPerIndex = 4u;
constexpr u32 kCatalogColors = 1u << kCatalogBitsPerIndex;
constexpr u32 kCatalogExtent = 32u;

[[nodiscard]] const std::shared_ptr<const std::vector<::core::byte>>& CatalogIndexedPixels(u32 area_id) {
    constexpr u32 kColorCount = kCatalogColors - 1u;
    static const auto patterns = [] {
        std::array<std::shared_ptr<const std::vector<::core::byte>>, kColorCount> table{};
        for (u32 phase = 0u; phase < kColorCount; ++phase) {
            auto pixels = std::make_shared<std::vector<::core::byte>>(usize{kCatalogExtent} * kCatalogExtent);
            for (u32 y = 0u; y < kCatalogExtent; ++y) {
                for (u32 x = 0u; x < kCatalogExtent; ++x) {
                    const u8 idx = static_cast<u8>(1u + (((x >> 2u) + (y >> 2u) + phase) % kColorCount));
                    (*pixels)[usize{y} * kCatalogExtent + x] = static_cast<::core::byte>(idx);
                }
            }
            table[phase] = std::move(pixels);
        }
        return table;
    }();
    return patterns[area_id % kColorCount];
}

void AppendCatalogClutIfMissing(ProjectedSceneFrame& out, u64 palette_id, u32 area_id, StrView source_emi,
                                sdk::ColorRGBA base_tint, sdk::ColorRGBA accent_tint) {
    if (std::ranges::contains(out.clut_palettes, palette_id, &ProjectedClutAtlas::palette_id)) return;
    auto& clut = out.EmplaceClut();
    clut.palette_id = palette_id;
    clut.area_id = area_id;
    clut.row_count = 1u;
    clut.colors_per_row = kCatalogColors;
    clut.source = AssetDescriptorSource::CatalogMetadata;
    clut.source_emi_path.assign(source_emi.data(), source_emi.size());
    clut.rgba8888.resize(kCatalogColors, 0u);
    clut.rgba8888[0u] = 0u; // PS1 index 0 transparent
    constexpr f32 kAccentStrength = 0.45f;
    for (u32 i = 1u; i < kCatalogColors; ++i) {
        const f32 t = static_cast<f32>(i) / (kCatalogColors - 1u) * kAccentStrength;
        const auto channel = [t](f32 base, f32 accent) {
            const f32 value = std::clamp(base * (1.0f - t) + accent * t, 0.0f, 1.0f);
            return static_cast<u8>(std::lround(value * std::numeric_limits<u8>::max()));
        };
        clut.rgba8888[i] = ::core::Color{channel(base_tint.r, accent_tint.r), channel(base_tint.g, accent_tint.g),
                                         channel(base_tint.b, accent_tint.b)}
                               .PackRgba8();
    }
}

void AppendCatalogIndexedTextureIfMissing(ProjectedSceneFrame& out, u64 texture_id, u64 palette_id, u32 area_id,
                                          StrView source_emi, u32 width, u32 height) {
    if (std::ranges::contains(out.textures, texture_id, &ProjectedTextureAtlas::texture_id)) return;
    auto& tex = out.EmplaceTexture();
    tex.texture_id = texture_id;
    tex.revision = static_cast<u64>(area_id) + 1u;
    tex.clut_palette_id = palette_id;
    tex.area_id = area_id;
    tex.width = width;
    tex.height = height;
    tex.format = sdk::kTextureFormatR8Indexed16;
    tex.tim_bpp = kCatalogBitsPerIndex;
    tex.nearest = true;
    tex.source = AssetDescriptorSource::CatalogMetadata;
    tex.source_emi_path.assign(source_emi.data(), source_emi.size());
    if (width == kCatalogExtent && height == kCatalogExtent) {
        tex.shared_pixels = CatalogIndexedPixels(area_id);
        return;
    }
    tex.pixels.resize(static_cast<usize>(width) * static_cast<usize>(height));
    for (u32 y = 0u; y < height; ++y) {
        for (u32 x = 0u; x < width; ++x) {
            const u8 idx = static_cast<u8>(1u + (((x >> 2u) + (y >> 2u) + area_id) % (kCatalogColors - 1u)));
            tex.pixels[static_cast<usize>(y) * width + x] = static_cast<::core::byte>(idx);
        }
    }
}

void PopulatePhaseCatalogTile(sim_world::GamePhase phase, u32 cx, u32 cy, u32 grid_w, u32 grid_h,
                              sim_field::FieldTile& tile) noexcept {
    tile.code = static_cast<u8>(sim_field::CellType::Open);
    constexpr u32 kRidgeInterval = 5u;
    constexpr decltype(tile.corners) kRidgeHeights{2, 4, 2, 4};
    const bool side_edge = (cx == 0u || cx + 1u == grid_w);
    switch (phase) {
    case sim_world::GamePhase::Fishing:
        if (cy >= 2u)
            tile.code = static_cast<u8>(sim_field::CellType::Hazard);
        else if (cx >= grid_w / 2u - 1u && cx <= grid_w / 2u)
            tile.code = static_cast<u8>(sim_field::CellType::Prop);
        break;
    case sim_world::GamePhase::Camp:
        if (side_edge || cy == 0u) tile.code = static_cast<u8>(sim_field::CellType::Prop);
        break;
    case sim_world::GamePhase::WorldMap:
        if (cx == 0u || cy + 1u == grid_h) {
            tile.code = static_cast<u8>(sim_field::CellType::Hazard);
        } else if ((cx + cy) % kRidgeInterval == 0u) {
            tile.code = static_cast<u8>(sim_field::CellType::Prop);
            tile.corners = kRidgeHeights;
        }
        break;
    case sim_world::GamePhase::Battle:
        if (cy == 0u && side_edge) tile.code = static_cast<u8>(sim_field::CellType::Solid);
        break;
    default:
        if (cy == 0u && side_edge) tile.code = static_cast<u8>(sim_field::CellType::Prop);
        break;
    }
}

void EmitCampHearthProps(const AreaAssetBindings& bindings, const EnhancementPolicy& policy, ProjectedSceneFrame& out) {
    SurfaceMaterialSpec hearth = BuildTileMaterial(static_cast<u8>(sim_field::CellType::Prop), policy);
    hearth.albedo_tex_id = bindings.tex_id;
    constexpr u64 kHearthDrawId = 0xCA01u;
    constexpr sdk::Float3 kHearthHalfExtent{0.45f, 0.25f, 0.45f};
    EmitPrismMesh(out, {kHearthDrawId, kCampHearth, kHearthHalfExtent, true, bindings.clut_id, bindings.emi_path},
                  hearth);
    if (!policy.IsVanilla() && policy.hd_lighting) {
        constexpr sdk::LocalLight kHearthLight{kCampHearth.x,
                                               kCampHearth.y + 0.65f,
                                               kCampHearth.z,
                                               6.5f,
                                               1.0f,
                                               0.68f,
                                               0.34f,
                                               0.42f,
                                               sdk::kLightPrioritySecondaryAccent,
                                               sdk::kLightFlagWorldSpace};
        out.local_lights.push_back(kHearthLight);
    }
}

[[nodiscard]] TileGrid SampleCatalogTiles(sim_world::GamePhase phase, const AreaAssetBindings& bindings,
                                          std::vector<sim_field::FieldTile>& tiles) {
    constexpr u32 kDefaultSize = 8u;
    constexpr u32 kMinSize = 6u;
    constexpr u32 kMaxSize = 12u;
    const u32 raw_w =
        (bindings.area_proto != nullptr && bindings.area_proto->width > 0u) ? bindings.area_proto->width : kDefaultSize;
    const u32 raw_h = (bindings.area_proto != nullptr && bindings.area_proto->height > 0u) ? bindings.area_proto->height
                                                                                           : kDefaultSize;
    const u32 grid_w = std::clamp(raw_w, kMinSize, kMaxSize);
    const u32 grid_h = std::clamp(raw_h, kMinSize, kMaxSize);

    tiles.resize(static_cast<usize>(grid_w) * static_cast<usize>(grid_h));
    for (u32 cy = 0u; cy < grid_h; ++cy) {
        for (u32 cx = 0u; cx < grid_w; ++cx) {
            PopulatePhaseCatalogTile(phase, cx, cy, grid_w, grid_h, tiles[static_cast<usize>(cy) * grid_w + cx]);
        }
    }

    return {tiles, grid_w, grid_h};
}

void EmitAttachedTmdMesh(const CachedTmdMesh& tmd, const EnhancementPolicy& policy, const AreaAssetBindings& bindings,
                         ProjectedSceneFrame& out) {
    if (tmd.vertices.empty() || tmd.indices.empty()) return;
    const usize v_off = out.vertices.size();
    const usize i_off = out.indices.size();

    out.vertices.insert(out.vertices.end(), tmd.vertices.begin(), tmd.vertices.end());
    out.tangents.insert(out.tangents.end(), tmd.tangents.begin(), tmd.tangents.end());
    out.indices.insert(out.indices.end(), tmd.indices.begin(), tmd.indices.end());

    SurfaceMaterialSpec mat = BuildTileMaterial(static_cast<u8>(sim_field::CellType::Prop), policy);
    mat.albedo_tex_id = bindings.tex_id;
    ProjectedAreaMesh& am = out.EmplaceAreaMesh();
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
    am.source_emi_path.assign(tmd.source_path.data(), tmd.source_path.size());
}

void FinalizeMeshDraws(ProjectedSceneFrame& out) {
    out.meshes.reserve(out.area_meshes.size());
    for (const auto& am : out.area_meshes) {
        sdk::MeshDraw md{};
        const auto& geometry = am.Geometry(out);
        md.vertices = geometry.vertices.data() + am.vertex_offset;
        md.vertex_count = am.vertex_count;
        md.indices = geometry.indices.data() + am.index_offset;
        md.index_count = am.index_count;
        md.texture_id = am.material.albedo_tex_id;
        // Retained field surfaces keep their native depth and blend order, including opaque seas.
        const bool overlay_water = am.material.kind == SurfaceMaterialKind::Water && !am.fixed_geometry;
        md.layer = overlay_water ? 2u : 1u;
        md.blend = am.blend;
        md.depth_test = true;
        md.depth_write = !am.semi_transparent && !overlay_water;
        md.palette_id = am.clut_palette_id;
        md.palette_row = am.clut_row;
        out.meshes.push_back(md);

        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        meta.draw_id = kDynamicMeshDrawIdTag | (am.draw_id & kDrawIdPayloadMask);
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
                           const modding::SpriteCompositionInput& cin, const modding::SpriteCompositionPlan& plan,
                           bool behind_pass, bool& inherit_shadow, ProjectedSceneFrame& out) {
    for (const auto& transform : plan.transforms) {
        if (transform.tile == nullptr || transform.tile->op == modding::SpriteCompositionOp::Suppress) continue;
        const bool is_behind = (transform.tile->layer_order == modding::SpriteLayerOrder::Behind);
        if (is_behind != behind_pass) continue;
        const auto placement = modding::PlaceSpriteLayer(cin, transform);
        const sdk::Float3 lpos{pos.x + placement.stitched_x * 0.03125f, pos.y + placement.stitched_y * 0.03125f,
                               pos.z + transform.z_bias * 0.01f};
        const sdk::Float2 lsize{base_size.x * transform.scale_x, base_size.y * transform.scale_y};
        out.sprites.push_back(MakeActorSpriteDraw(
            curr, lpos, lsize, {placement.uv_min_x, placement.uv_min_y}, {placement.uv_max_x, placement.uv_max_y},
            behind_pass ? kActorLayer - 1u : kActorLayer + 1u, placement.flip_x, transform.alpha));
        if (!transform.tile->material.inherit_shadow) inherit_shadow = false;
    }
}

constexpr u64 kSpriteTextureDomain = 0x5B17u;

void BindCatalogActorAtlas(ActorVisualSnapshot& actor, StrView emi_path, ProjectedSceneFrame& out) {
    constexpr u64 kSpritePaletteDomain = 0xC107u;
    if (!actor.texture_id) actor.texture_id = AttachedAssetCache::Key(kSpriteTextureDomain, emi_path, actor.entity_id);
    if (!actor.palette_id)
        actor.palette_id = AttachedAssetCache::Key(kSpritePaletteDomain, emi_path, actor.texture_id + 1u);
    constexpr sdk::ColorRGBA kBossTint{0.78f, 0.28f, 0.34f, 1.0f};
    constexpr sdk::ColorRGBA kEnemyTint{0.72f, 0.44f, 0.26f, 1.0f};
    constexpr sdk::ColorRGBA kFishTint{0.28f, 0.64f, 0.86f, 1.0f};
    constexpr sdk::ColorRGBA kActorTint{0.34f, 0.52f, 0.88f, 1.0f};
    auto base_tint = kActorTint;
    if (actor.role == VisualActorRole::BattleBoss) base_tint = kBossTint;
    if (actor.role == VisualActorRole::BattleEnemy) base_tint = kEnemyTint;
    if (actor.role == VisualActorRole::FishingFish) base_tint = kFishTint;
    constexpr sdk::ColorRGBA kHighlight{0.92f, 0.88f, 0.78f, 1.0f};
    AppendCatalogClutIfMissing(out, actor.palette_id, actor.area_id, emi_path, base_tint, kHighlight);
    AppendCatalogIndexedTextureIfMissing(out, actor.texture_id, actor.palette_id, actor.area_id, emi_path,
                                         kCatalogExtent, kCatalogExtent);
}

struct SpritePose {
    StrView source;
    sdk::Float2 uv_min{};
    sdk::Float2 uv_max{1.0f, 1.0f};
    sdk::Float2 pivot{0.5f, 1.0f};
};

const assets::import::FieldSpriteClip*
FindActorClip(const ActorVisualSnapshot& actor, const SceneProjectionInput& input, const AreaAssetBindings& bindings) {
    using sim_world::GamePhase;
    const auto phase = input.phase;
    if (phase != GamePhase::Field && phase != GamePhase::Dialogue && phase != GamePhase::Shop &&
        phase != GamePhase::Cutscene)
        return nullptr;
    if (actor.role == VisualActorRole::PartyMember)
        return bindings.assets->party.Find(actor.character_id, actor.anim_script_id);
    if (!bindings.attached_emi || !bindings.attached_emi->actors || actor.role != VisualActorRole::FieldNpc)
        return nullptr;
    return bindings.attached_emi->actors->FieldClip(bindings.emi_path, actor.scene_record_id, actor.anim_script_id);
}

SpritePose BindFieldClip(ActorVisualSnapshot& actor, const assets::import::FieldSpriteClip& clip, u64 pose_tick,
                         ProjectedSceneFrame& out) {
    // The animation and mirrored origin share a canvas across all steps. Stack its frames vertically.
    const auto& frames = clip.animation.frames;
    constexpr u32 kTicksPerStep = static_cast<u32>(1.0 / (kFixedTickSecondsF64 * BattleClip::kDefaultFrameRateHz));
    // Script seeks address pairs of delay and frame bytes, including repeated frames.
    const usize step = actor.anim_pc / 2u;
    const auto& steps = clip.animation.steps;
    const u32 offset = step && step < steps.size() ? steps[step - 1u].end_tick : 0u;
    const auto* frame = clip.animation.Sample(offset + static_cast<u32>(pose_tick / kTicksPerStep));
    const f32 index = static_cast<f32>(frame - frames.data());
    const f32 count = static_cast<f32>(frames.size());
    const f32 width = static_cast<f32>(frame->width);
    const f32 height = static_cast<f32>(frame->height);
    // At the reference depth one sprite texel covers one pixel in the 240-line field view.
    constexpr f32 kHalfTexel = 0.5f * kSpriteTexelSize;
    actor.half_width = width * kHalfTexel * actor.pose_scale.x;
    actor.half_height = height * kHalfTexel * actor.pose_scale.y;
    constexpr u32 kActorShift = 32u;
    actor.texture_id =
        AttachedAssetCache::Key(kSpriteTextureDomain, clip.source, (u64{clip.actor_id} << kActorShift) | clip.slot);
    actor.palette_id = 0u;
    if (!std::ranges::contains(out.textures, actor.texture_id, &ProjectedTextureAtlas::texture_id)) {
        auto& tex = out.EmplaceTexture();
        tex.texture_id = actor.texture_id;
        tex.revision = clip.revision;
        tex.area_id = actor.area_id;
        tex.width = frame->width;
        tex.height = frame->height * static_cast<u32>(frames.size());
        constexpr u8 kSpriteBits = 8u;
        tex.tim_bpp = kSpriteBits;
        tex.source = AssetDescriptorSource::RetailEmiArchive;
        tex.source_emi_path.assign(clip.source.data(), clip.source.size());
        tex.shared_pixels = clip.pixels;
    }
    const f32 x = static_cast<f32>(clip.origin_x) / width;
    const sdk::Float2 pivot{actor.mirror_x ? 1.0f - x : x, static_cast<f32>(clip.origin_y) / height};
    return {clip.source, {0.0f, index / count}, {1.0f, (index + 1.0f) / count}, pivot};
}

void AppendBillboardAndMeta(const ActorVisualSnapshot& curr, sdk::Float3 pos, f32 ground_y, Vec3 camera_pos,
                            usize first_sprite, const modding::SpriteCompositionPlan& plan, bool inherit_shadow,
                            const SpritePose& pose, ProjectedSceneFrame& out) {
    ProjectedBillboardActor& bb = out.EmplaceBillboardActor();
    bb.entity_id = curr.entity_id;
    bb.role = curr.role;
    bb.position = pos;
    bb.ground_y = ground_y;
    bb.half_width = curr.half_width;
    bb.half_height = curr.half_height;
    constexpr f32 kBillboardBias = 0.25f;
    bb.billboard_normal =
        SceneProjector::ComputeBillboardLightingNormal(FromVec3(ToVec3(pos) - camera_pos), kBillboardBias);
    bb.texture_id = curr.texture_id;
    bb.sprite_key_hash = curr.sprite_key_hash;
    bb.panel_index = curr.panel_index;
    bb.first_sprite_index = first_sprite;
    bb.sprite_count = out.sprites.size() - first_sprite;
    bb.composition_layer_count = plan.transforms.size();
    bb.parent_suppressed = plan.suppress_parent;
    bb.inherit_shadow = inherit_shadow;
    bb.grounded = curr.grounded;
    bb.alpha_cutout_threshold = kAlphaCutoutDefault;
    bb.palette_id = curr.palette_id;
    bb.palette_row = curr.palette_row;
    bb.sprite_source_id.assign(pose.source.data(), pose.source.size());
    bb.uv_min = pose.uv_min;
    bb.uv_max = pose.uv_max;

    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    meta.draw_id = curr.entity_id;
    meta.render_class = static_cast<u8>(sdk::RenderClass::Actor);
    meta.flags = curr.grounded ? static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagGrounded)
                               : sdk::kDrawMetaFlagNoBloom;
    meta.support_y = ground_y;
    out.draw_metas.push_back(meta);
}

SpritePose BindActorPose(ActorVisualSnapshot& actor, const SceneProjectionInput& input,
                         const AreaAssetBindings& bindings, ProjectedSceneFrame& out) {
    const auto* clip = input.phase == sim_world::GamePhase::Battle
                           ? bindings.assets->BattlePose(actor, {input, out.arena ? &*out.arena : nullptr})
                           : FindActorClip(actor, input, bindings);
    if (!clip) {
        BindCatalogActorAtlas(actor, bindings.emi_path, out);
        return SpritePose{bindings.emi_path};
    }
    const bool party = actor.role == VisualActorRole::PartyMember;
    // Party sheets already include the directional reflection. Only scripted actors can add another.
    if (party && !actor.scripted_actor) actor.mirror_x = false;
    if (input.phase == sim_world::GamePhase::Battle) actor.mirror_x = party == (out.arena && out.arena->party_on_right);
    const u64 tick = actor.route_ticks ? *actor.route_ticks : out.tick;
    const bool walking = party && actor.walking && input.party_walk_ticks;
    return BindFieldClip(actor, *clip, walking ? *input.party_walk_ticks : tick, out);
}

SpritePose ResolveActorPose(ActorVisualSnapshot& actor, const SceneProjectionInput& input,
                            const AreaAssetBindings& bindings, ProjectedSceneFrame& out, bool use_comp) {
    if (use_comp && actor.role == VisualActorRole::PartyMember) {
        const auto& sprites = bindings.assets->sprites;
        if (const auto it = sprites.find(actor.character_id); it != sprites.end()) {
            actor.texture_id = it->second.texture_id;
            actor.palette_id = 0;
            AppendTextureIfMissing(out, it->second);
            return SpritePose{"assets/sprites"};
        }
    }
    return BindActorPose(actor, input, bindings, out);
}

void ProjectSingleActor(const ActorVisualSnapshot& curr_in, const ActorVisualSnapshot* prev,
                        const SceneProjectionInput& input, bool use_comp, f32 interp_t, Vec3 camera_pos,
                        Span<const modding::SpriteJointBox> present_joints, const AreaAssetBindings& bindings,
                        modding::SpriteCompositionPlan& plan, ProjectedSceneFrame& out) {
    ActorVisualSnapshot curr = curr_in;
    const auto pose = ResolveActorPose(curr, input, bindings, out, use_comp);
    auto pos = curr.position;
    auto ground_y = curr.ground_y;
    if (prev) {
        pos = FromVec3(::core::math::Lerp(ToVec3(prev->position), ToVec3(pos), interp_t));
        ground_y = prev->ground_y + (ground_y - prev->ground_y) * interp_t;
    }
    if (out.arena) {
        pos = out.arena->Place(pos, curr.slot);
        ground_y = pos.y;
    }

    // A party script with scaling disabled keeps one texel per virtual pixel even during a camera pan.
    if (curr.unscaled && out.camera.distance > 0.0f) {
        const auto forward = SafeNormalize(ToVec3(out.camera.target) - camera_pos, Vec3{});
        const f32 depth = ::core::math::Dot(ToVec3(pos) - camera_pos, forward);
        const f32 scale = std::max(depth, out.camera.near_plane) / kFieldRestDistance;
        curr.half_width *= scale;
        curr.half_height *= scale;
    }

    modding::SpriteCompositionInput cin{};
    plan.suppress_parent = false;
    plan.transforms.clear();
    if (use_comp && input.sprite_extensions != nullptr) {
        cin.area_id = curr.area_id;
        cin.parent_joint = modding::SpriteJointBox{curr.joint_u, curr.joint_v, curr.joint_size};
        cin.present_joints = present_joints;
        cin.parent_width = curr.half_width * 2.0f;
        cin.parent_height = curr.half_height * 2.0f;
        cin.parent_flip_x = curr.mirror_x;
        cin.anim_time_sec = input.anim_time_sec;
        cin.high_res = true;
        input.sprite_extensions->PlanComposition(cin, plan);
    }

    const usize first_sprite = out.sprites.size();
    const sdk::Float2 base_size{curr.half_width * 2.0f, curr.half_height * 2.0f};
    bool inherit_shadow = true;

    EmitCompositionLayers(curr, pos, base_size, cin, plan, true, inherit_shadow, out);
    if (!plan.suppress_parent) {
        out.sprites.push_back(
            MakeActorSpriteDraw(curr, pos, base_size, pose.uv_min, pose.uv_max, kActorLayer, curr.mirror_x, 1.0f));
        out.sprites.back().pivot = pose.pivot;
    }
    EmitCompositionLayers(curr, pos, base_size, cin, plan, false, inherit_shadow, out);
    AppendBillboardAndMeta(curr, pos, ground_y, camera_pos, first_sprite, plan, inherit_shadow, pose, out);
}

[[nodiscard]] const SceneActorStateSnapshot* ResolveActorSnapshot(const SceneProjectionInput& input,
                                                                  const ProjectedSceneFrame& out,
                                                                  SceneActorStateSnapshot& fallback) {
    if (input.curr_snapshot != nullptr && !input.curr_snapshot->actors.empty()) return input.curr_snapshot;
    if (input.field == nullptr) return input.curr_snapshot;
    SceneProjector::RefreshActors(
        ActorCaptureContext{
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
        },
        fallback);
    return &fallback;
}

const ActorVisualSnapshot* PreviousActor(const SceneActorStateSnapshot* snapshot, const ActorVisualSnapshot& actor) {
    if (!snapshot) return nullptr;
    const auto found = std::ranges::find(snapshot->actors, actor.entity_id, &ActorVisualSnapshot::entity_id);
    // A combatant keeps its entity across transformations. Its new body has no previous pose.
    if (found == snapshot->actors.end() || !found->visible || found->role != actor.role ||
        found->character_id != actor.character_id || found->is_dragon_form != actor.is_dragon_form ||
        (actor.is_dragon_form && found->dragon_form_id != actor.dragon_form_id))
        return nullptr;
    return &*found;
}

struct ActorProjectionScratch {
    modding::SpriteCompositionPlan& plan;
    SceneActorStateSnapshot& fallback_snap;
    const AreaAssetBindings& bindings;
};

void ProjectActorsWithComposition(const SceneProjectionInput& input, const EnhancementPolicy& policy, f32 interp_t,
                                  Vec3 camera_pos, ActorProjectionScratch scratch, ProjectedSceneFrame& out) {
    const SceneActorStateSnapshot* curr_snap = ResolveActorSnapshot(input, out, scratch.fallback_snap);
    if (curr_snap == nullptr) return;
    const bool use_comp = policy.sprite_composition && !policy.IsVanilla();

    CachedEmiAreaAsset::SetupSnapshot setup;
    if (scratch.bindings.attached_emi && !out.arena) scratch.bindings.attached_emi->CaptureSetupActors(input, setup);
    ::core::SmallVector<modding::SpriteJointBox, sim_field::kRetailActorLimit> present_joints;
    const auto collect = [&](const auto& actors) {
        for (const auto& a : actors) {
            if (a.visible) present_joints.push_back(modding::SpriteJointBox{a.joint_u, a.joint_v, a.joint_size});
        }
    };
    collect(curr_snap->actors);
    collect(setup);

    for (const auto& curr : curr_snap->actors) {
        if (!curr.visible) continue;
        const auto* prev = PreviousActor(input.prev_snapshot, curr);
        ProjectSingleActor(curr, prev, input, use_comp, interp_t, camera_pos, present_joints, scratch.bindings,
                           scratch.plan, out);
    }
    for (const auto& actor : setup) {
        ProjectSingleActor(actor, nullptr, input, use_comp, interp_t, camera_pos, present_joints, scratch.bindings,
                           scratch.plan, out);
    }
}

// Preserve draw identities independently of catalog row and party order.
struct SpriteBank {
    u64 entity;
    u64 texture;
    u64 palette;

    void Bind(ActorVisualSnapshot& actor, u64 slot = 0u, u64 image = 0u) const noexcept {
        actor.entity_id = entity + slot;
        actor.texture_id = texture + image;
        actor.palette_id = palette + image;
    }
};
constexpr SpriteBank kPartySprites{0x100u, 0x2000u, 0x2400u};
constexpr SpriteBank kFieldSprites{0x2000u, 0x3000u, 0x3400u};
constexpr SpriteBank kBattleSprites{0xB000u, 0x4000u, 0x4400u};
constexpr SpriteBank kEnemyPreviewSprites{0xB010u, 0x4800u, 0x4C00u};
constexpr SpriteBank kAnglerSprites{0xF001u, 0x5001u, 0x5401u};
constexpr SpriteBank kLureSprites{0xF002u, 0x5002u, 0x5402u};
constexpr SpriteBank kFishSprites{0xF100u, 0x5100u, 0x5500u};
constexpr SpriteBank kWorldLeaderSprites{0xA001u, 0x2000u, 0x2400u};
constexpr SpriteBank kVesselSprites{0xA002u, 0x6000u, 0x6400u};
constexpr SpriteBank kCamperSprites{0xCA10u, 0x2000u, 0x2400u};
constexpr SpriteBank kFairySprites{0xFA00u, 0x7000u, 0x7400u};

constexpr sdk::Float3 kCatalogStart{3.0f, 0.0f, 3.0f};
constexpr u32 kJointColumns = 8u;

void SetBattleExtent(ActorVisualSnapshot& actor, bool large) {
    constexpr sdk::Float2 kBossHalfExtent{0.95f, 1.65f};
    constexpr sdk::Float2 kNormalHalfExtent{0.45f, 0.95f};
    const auto size = large ? kBossHalfExtent : kNormalHalfExtent;
    actor.half_width = size.x;
    actor.half_height = size.y;
}

void AppendCatalogBattlePreview(const sim_party::PartySimulationState* party, const data::PrototypeCatalog* catalog,
                                SceneActorStateSnapshot& snap) {
    constexpr u32 kPreviewPartySize = 3u;
    constexpr f32 kPartySpacing = 1.6f;
    constexpr f32 kEnemySpacing = 1.8f;
    u32 party_idx = 0u;
    const auto push_party = [&](u32 cid) {
        ActorVisualSnapshot av{};
        av.slot = party_idx;
        av.character_id = cid;
        av.role = VisualActorRole::PartyMember;
        av.position = {BattleLane(true, party_idx).x, 0.0f,
                       static_cast<f32>(party_idx) * kPartySpacing - kPartySpacing};
        av.area_id = snap.area_id;
        kBattleSprites.Bind(av, party_idx, cid);
        av.sprite_key_hash = MakeActorSpriteKeyHash(av.area_id, cid, av.role);
        snap.actors.push_back(av);
        ++party_idx;
    };
    if (party != nullptr && !party->roster.empty()) {
        for (const auto& rec : party->roster) {
            if (party_idx >= kPreviewPartySize) break;
            push_party(rec.character_id);
        }
    } else if (catalog != nullptr) {
        for (const auto& ch : catalog->Characters().All()) {
            if (!ch.active || party_idx >= kPreviewPartySize) continue;
            push_party(ch.retail_index);
        }
    }
    if (catalog == nullptr) return;
    u32 enemy_idx = 0u;
    for (const auto& en : catalog->Enemies().All()) {
        if (!en.active || enemy_idx >= 2u) continue;
        ActorVisualSnapshot av{};
        av.slot = kPreviewPartySize + enemy_idx;
        av.character_id = en.retail_index;
        av.role = en.is_boss ? VisualActorRole::BattleBoss : VisualActorRole::BattleEnemy;
        av.position = {BattleLane(false, enemy_idx).x, 0.0f,
                       static_cast<f32>(enemy_idx) * kEnemySpacing - kEnemySpacing * 0.5f};
        SetBattleExtent(av, en.is_boss);
        av.area_id = snap.area_id;
        kEnemyPreviewSprites.Bind(av, enemy_idx, en.retail_index);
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
        ActorVisualSnapshot av{};
        av.slot = c.slot;
        av.character_id = c.character_id;
        av.role = c.is_boss ? VisualActorRole::BattleBoss : VisualActorRole::BattleEnemy;
        if (c.IsPlayer()) av.role = VisualActorRole::PartyMember;
        av.visible = c.IsAlive();
        av.is_dragon_form = c.IsDragonForm();
        av.dragon_form_id = c.dragon.form_id;
        av.position = BattleLane(c.IsPlayer(), c.slot);
        SetBattleExtent(av, large_silhouette);
        av.area_id = snap.area_id;
        kBattleSprites.Bind(av, c.slot, c.character_id);
        av.sprite_key_hash = MakeActorSpriteKeyHash(av.area_id, av.character_id, av.role);
        av.joint_u = static_cast<u16>((c.character_id % kJointColumns) * av.joint_size);
        snap.actors.push_back(av);
    }
}

void CaptureFishingActors(const sim_minigames::FishingState& fishing, SceneActorStateSnapshot& snap) {
    constexpr f32 kLureHeight = 0.05f;
    constexpr f32 kLureHalfExtent = 0.18f;
    constexpr f32 kDepthScale = kHeightUnitScale * 0.25f;
    constexpr sdk::Float2 kFishHalfExtent{0.35f, 0.22f};
    ActorVisualSnapshot angler{};
    angler.role = VisualActorRole::FishingActor;
    angler.area_id = snap.area_id;
    kAnglerSprites.Bind(angler);
    angler.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, 0u, VisualActorRole::FishingActor);
    snap.actors.push_back(angler);

    ActorVisualSnapshot lure{};
    lure.role = VisualActorRole::FishingLure;
    lure.position = {static_cast<f32>(fishing.lure.pos_x) * kFixedToFloat, kLureHeight,
                     static_cast<f32>(fishing.lure.pos_y) * kFixedToFloat};
    lure.half_width = kLureHalfExtent;
    lure.half_height = kLureHalfExtent;
    lure.area_id = snap.area_id;
    kLureSprites.Bind(lure);
    lure.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, 1u, VisualActorRole::FishingLure);
    snap.actors.push_back(lure);

    for (usize i = 0u; i < fishing.pond_fish.size(); ++i) {
        const auto& f = fishing.pond_fish[i];
        if (!f.active) continue;
        ActorVisualSnapshot fv{};
        fv.slot = static_cast<u32>(i);
        fv.character_id = f.species_index;
        fv.role = VisualActorRole::FishingFish;
        fv.position = {static_cast<f32>(f.pos_x) * kFixedToFloat, -static_cast<f32>(f.depth_z) * kDepthScale,
                       static_cast<f32>(f.pos_y) * kFixedToFloat};
        fv.ground_y = fv.position.y;
        fv.half_width = kFishHalfExtent.x;
        fv.half_height = kFishHalfExtent.y;
        fv.area_id = snap.area_id;
        kFishSprites.Bind(fv, static_cast<u64>(i), f.species_index);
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
    leader.slot = 0u;
    leader.character_id = leader_id;
    leader.role = VisualActorRole::PartyMember;
    leader.facing = world_nav != nullptr ? world_nav->facing : 0u;
    leader.position = {wx, 0.0f, wz};
    leader.area_id = area;
    kWorldLeaderSprites.Bind(leader, 0u, leader_id);
    leader.sprite_key_hash = MakeActorSpriteKeyHash(area, leader_id, leader.role);
    snap.actors.push_back(leader);

    if (world_nav != nullptr && (world_nav->travel_mode == sim_world::TravelMode::Boat ||
                                 world_nav->travel_mode == sim_world::TravelMode::BlackShip)) {
        ActorVisualSnapshot vessel{};
        vessel.slot = 1u;
        vessel.character_id = world_nav->travel_mode == sim_world::TravelMode::BlackShip ? 2u : 1u;
        vessel.role = VisualActorRole::FieldNpc;
        constexpr f32 kSternOffset = 0.35f;
        constexpr sdk::Float2 kVesselHalfExtent{0.85f, 0.65f};
        vessel.position = {wx, 0.0f, wz + kSternOffset};
        vessel.half_width = kVesselHalfExtent.x;
        vessel.half_height = kVesselHalfExtent.y;
        vessel.area_id = area;
        kVesselSprites.Bind(vessel, 0u, vessel.character_id);
        vessel.sprite_key_hash = MakeActorSpriteKeyHash(area, vessel.character_id, vessel.role);
        snap.actors.push_back(vessel);
    }
}

void CaptureCampActors(const sim_party::PartySimulationState* party, const data::PrototypeCatalog* catalog,
                       SceneActorStateSnapshot& snap) {
    if (snap.area_id == 0u) snap.area_id = kCampDefaultAreaId;
    constexpr u32 kCampSeats = 6u;
    constexpr sdk::Float3 kDefaultSeat{3.2f, 0.0f, 4.0f};
    const f32 radius = 2.0f;
    u32 count = 0u;
    if (party != nullptr && !party->roster.empty()) {
        for (const auto& rec : party->roster) {
            if (count >= kCampSeats) break;
            const f32 angle = (static_cast<f32>(count) / kCampSeats) * kPi * 1.4f - 0.7f * kPi;
            ActorVisualSnapshot av{};
            av.slot = count;
            av.character_id = rec.character_id;
            av.role = VisualActorRole::PartyMember;
            av.position = {kCampHearth.x + std::cos(angle) * radius, kCampHearth.y,
                           kCampHearth.z + std::sin(angle) * radius};
            av.area_id = snap.area_id;
            kCamperSprites.Bind(av, count, rec.character_id);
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
        av.character_id = cid;
        av.role = VisualActorRole::PartyMember;
        av.position = kDefaultSeat;
        av.area_id = snap.area_id;
        kCamperSprites.Bind(av, 0u, cid);
        av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, cid, av.role);
        snap.actors.push_back(av);
    }
}

void CaptureFairyVillageActors(const sim_minigames::FairyVillageState* fv, SceneActorStateSnapshot& snap) {
    if (snap.area_id == 0u) snap.area_id = kFairyDefaultAreaId;
    constexpr u32 kFairiesPerRow = 4u;
    constexpr f32 kFairySpacing = 1.4f;
    constexpr sdk::Float2 kFairyHalfExtent{0.30f, 0.55f};
    u32 emitted = 0u;
    if (fv != nullptr) {
        for (usize i = 0u; i < fv->fairies.size(); ++i) {
            const auto& f = fv->fairies[i];
            if (!f.active) continue;
            ActorVisualSnapshot av{};
            av.slot = static_cast<u32>(i);
            av.character_id = f.archetype_index;
            av.role = VisualActorRole::FieldNpc;
            const u32 row = emitted / kFairiesPerRow;
            const u32 column = emitted % kFairiesPerRow;
            av.position = {2.0f + static_cast<f32>(column) * kFairySpacing, 0.0f,
                           2.0f + static_cast<f32>(row) * kFairySpacing};
            av.half_width = kFairyHalfExtent.x;
            av.half_height = kFairyHalfExtent.y;
            av.area_id = snap.area_id;
            kFairySprites.Bind(av, static_cast<u64>(i), f.archetype_index);
            av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, f.archetype_index, av.role);
            snap.actors.push_back(av);
            ++emitted;
        }
    }
    if (emitted == 0u) {
        ActorVisualSnapshot starter{};
        starter.role = VisualActorRole::FieldNpc;
        starter.position = kCatalogStart;
        starter.half_width = kFairyHalfExtent.x;
        starter.half_height = kFairyHalfExtent.y;
        starter.area_id = snap.area_id;
        kFairySprites.Bind(starter);
        starter.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, 0u, starter.role);
        snap.actors.push_back(starter);
    }
}

void AppendFallbackFieldLeader(const sim_party::PartySimulationState* party, const data::PrototypeCatalog* catalog,
                               SceneActorStateSnapshot& snap) {
    if (!snap.actors.empty() || (party == nullptr && catalog == nullptr)) return;
    u32 cid = 0u;
    if (party != nullptr && !party->field_order.empty()) {
        cid = party->field_order.front();
    } else if (party != nullptr && !party->roster.empty()) {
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
    leader.character_id = cid;
    leader.role = VisualActorRole::PartyMember;
    leader.position = kCatalogStart;
    leader.area_id = snap.area_id;
    kPartySprites.Bind(leader, 0u, cid);
    leader.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, cid, leader.role);
    snap.actors.push_back(leader);
}

void CaptureScriptPose(const sim_field::FieldActorRecord& actor, ActorVisualSnapshot& pose) {
    constexpr u8 kCustomScale = 2u;
    if (actor.scale_flag == kCustomScale) {
        pose.pose_scale = {
            static_cast<f32>(actor.scale_x) * kFixedToFloat,
            static_cast<f32>(actor.scale_y) * kFixedToFloat,
        };
    }
    pose.scripted_actor = true;
    pose.unscaled = actor.is_party_actor && actor.scale_flag == 0u;
    pose.mirror_x = actor.mirror != 0u;
    pose.facing = static_cast<u8>(actor.direction % sim_field::kFacingCount);
    pose.anim_pc = actor.anim_pc;
    if (actor.route) pose.route_ticks = actor.route->pose_ticks;
    // A script may deliberately select slot zero while moving.
    if (actor.anim_script_id || (actor.interaction_flags & sim_field::kInteractionScriptRunning)) {
        pose.anim_script_id = actor.anim_script_id;
        return;
    }
    constexpr u8 kFirstBlockerRecord = 8u;
    if ((actor.option_flags & sim_field::kActorOptRouteLocked) || actor.record_type >= kFirstBlockerRecord) {
        pose.anim_script_id = actor.direction;
        return;
    }
    const bool stepping = actor.timer && (actor.flags & sim_field::kActorFlagStepMove);
    const bool walking = stepping || actor.direction >= sim_field::kFacingCount;
    if (actor.is_party_actor) {
        pose.anim_script_id = static_cast<u16>(pose.facing + (walking ? sim_field::kFacingCount : 0u));
        return;
    }
    // Area facing selectors share five views. Only the two oblique views have separate walk cycles.
    constexpr u8 kFront = sim_field::kFacingCount / 2u;
    constexpr u8 kWalk = kFront + 1u;
    const auto view = static_cast<u8>(std::abs(pose.facing - kFront));
    pose.mirror_x = pose.facing > kFront;
    pose.anim_script_id = walking && view % 2u ? static_cast<u16>(kWalk + view / 2u) : view;
}

void CaptureFieldMembers(const sim_field::FieldEngine& field, SceneActorStateSnapshot& snap) {
    for (const auto& pm : field.PartyMembers()) {
        if (pm.hidden || pm.offscreen) continue;
        const bool airborne = pm.motion_mode == sim_field::MemberMotionMode::Jumping ||
                              pm.motion_mode == sim_field::MemberMotionMode::Falling;
        ActorVisualSnapshot av{};
        av.slot = pm.slot;
        av.character_id = pm.character_id;
        av.role = VisualActorRole::PartyMember;
        av.facing = pm.facing;
        av.walking = pm.motion_mode == sim_field::MemberMotionMode::Walking;
        av.anim_script_id = static_cast<u16>(av.facing + (av.walking ? sim_field::kFacingCount : 0u));
        av.mirror_x = (pm.facing == static_cast<u8>(sim_field::Facing::Left) ||
                       pm.facing == static_cast<u8>(sim_field::Facing::UpLeft) ||
                       pm.facing == static_cast<u8>(sim_field::Facing::DownLeft));
        av.position = {static_cast<f32>(pm.x_fixed) * kFixedToFloat,
                       static_cast<f32>(pm.z_fixed) * kFixedToFloat * kFieldHeightScale,
                       static_cast<f32>(pm.y_fixed) * kFixedToFloat};
        // The map probe rounds down to the last half cell. Keep support at the feet through the final idle tick.
        av.ground_y =
            !airborne ? av.position.y
                      : static_cast<f32>(field.Map().SampleHeight(pm.x_fixed, pm.y_fixed, pm.height_offset_enabled)) *
                            kFieldHeightScale;
        av.grounded = !airborne;
        // Scroll coordinates are the destination, which can still be several frames ahead of the leader.
        if (pm.slot == 0u && av.walking && (field.GameFlags() & sim_field::kGameFlagScrollLock) == 0u &&
            !field.Camera().State().pan.active)
            snap.camera_target = av.position;
        av.area_id = snap.area_id;
        kPartySprites.Bind(av, pm.slot, pm.character_id);
        av.sprite_key_hash = MakeActorSpriteKeyHash(snap.area_id, pm.character_id, av.role);
        av.joint_u = static_cast<u16>((pm.character_id % kJointColumns) * av.joint_size);
        snap.actors.push_back(av);
    }
}

void CaptureFieldActors(const sim_field::FieldEngine& field, const sim_party::PartySimulationState* party,
                        const data::PrototypeCatalog* catalog, SceneActorStateSnapshot& snap) {
    CaptureFieldMembers(field, snap);
    for (const auto& act : field.Actors().Values()) {
        if (!act.InUse() || act.IsHidden()) continue;
        // Grounded routes already interpolate the grade. A fresh map probe snaps back to the last half cell.
        const bool on_grade = act.route && act.timer && !(act.interaction_flags & sim_field::kInteractionCursorMoving);
        const auto ground = on_grade ? act.PosZInt() : field.Map().SampleHeight(act.x_fixed, act.y_fixed, false);
        snap.actors.push_back(CaptureFieldActor(act, snap.area_id, ground));
    }
    if (field.PartyMembers().empty()) AppendFallbackFieldLeader(party, catalog, snap);
}

struct ProjectionCamera {
    Vec3 target{};
    Vec3 angles = ToVec3(SceneActorStateSnapshot::kDefaultAngles);
    f32 distance = SceneActorStateSnapshot::kDefaultDistance;
    f32 focal = SceneActorStateSnapshot::kDefaultFocalPixels;
};

ProjectionCamera SnapshotCamera(const SceneProjectionInput& input, bool can_interp, f32 interp_t) {
    if (!input.curr_snapshot) return {};
    const auto& curr = *input.curr_snapshot;
    ProjectionCamera camera{ToVec3(curr.camera_target), ToVec3(curr.camera_angles), curr.camera_distance,
                            curr.camera_focal_pixels};
    if (can_interp) {
        const auto& prev = *input.prev_snapshot;
        camera.target = ::core::math::Lerp(ToVec3(prev.camera_target), camera.target, interp_t);
        camera.angles = ::core::math::Lerp(ToVec3(prev.camera_angles), camera.angles, interp_t);
        camera.distance = prev.camera_distance + (curr.camera_distance - prev.camera_distance) * interp_t;
    }
    return camera;
}

ProjectionCamera ArenaCamera(const SceneProjectionInput& input, BattleArena& arena) {
    // Battle_Update draws the field through its area camera. The short catalog lens exposes
    // geometry outside the authored battle view and exaggerates depth between the two lanes.
    const auto target = ToVec3(input.preview_camera.reframe ? arena.origin : arena.camera_target);
    // Battle snapshots omit field simulation. Read the mounted field's heading directly.
    const auto angle = input.field ? input.field->Camera().State().angle : sim_field::CameraAngle3{};
    Vec3 angles = {-0.5f * kPi - angle.vx * kAngleUnitsToRad, angle.vy * kAngleUnitsToRad, angle.vz * kAngleUnitsToRad};
    if (input.preview_camera.reframe) {
        constexpr auto kParty = BattleLane(true, 0u);
        constexpr auto kEnemy = BattleLane(false, 1u);
        angles.z = std::atan2(kParty.z - kEnemy.z, kEnemy.x - kParty.x);
    } else if (arena.enemy_spawn) {
        const auto delta = ToVec3(*arena.enemy_spawn) - ToVec3(arena.origin);
        arena.party_on_right = delta.x * std::cos(angles.z) < delta.z * std::sin(angles.z);
    }
    return {target, angles, kFieldRestDistance, kFieldFocalPixels};
}

void PopulateCameraAndEnvironment(const SceneProjectionInput& input, const EnhancementPolicy& policy, bool can_interp,
                                  f32 interp_t, ProjectedSceneFrame& out, Vec3& out_cam_pos) {
    auto [cam_target, cam_angles, cam_dist, focal] =
        out.arena ? ArenaCamera(input, *out.arena) : SnapshotCamera(input, can_interp, interp_t);
    if (input.phase == sim_world::GamePhase::Field && input.preview_camera.focus)
        cam_target = ToVec3(*input.preview_camera.focus);
    out.camera.target = FromVec3(cam_target);
    out.camera.angles = FromVec3(cam_angles);
    out.camera.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    out.camera.distance = cam_dist;
    out.camera.focal_length = focal / (0.5f * sim_field::kCameraVirtualHeight);
    out.camera.near_plane = 0.5f;
    constexpr f32 kFarPlane = 120.0f;
    out.camera.far_plane = kFarPlane;
    out.camera.cut_epoch = out.cut_epoch;
    out.camera.allow_widescreen = out.widescreen_active;

    const bool vanilla = policy.IsVanilla();
    const f32 sun_angle = std::clamp(input.time_of_day, 0.0f, 1.0f) * kPi;
    // White-balanced neutral ambient/sun (<= 0.04 max channel deviation) and zero clear-weather fog.
    constexpr sdk::ColorRGBA kIndoorClear{0.04f, 0.04f, 0.05f, 1.0f};
    constexpr sdk::ColorRGBA kOutdoorClear{0.24f, 0.25f, 0.27f, 1.0f};
    constexpr sdk::ColorRGBA kIndoorAmbient{0.30f, 0.30f, 0.31f, 1.0f};
    constexpr sdk::ColorRGBA kOutdoorAmbient{0.42f, 0.42f, 0.43f, 1.0f};
    constexpr Vec3 kSunArc{0.72f, 0.85f, 0.38f};
    constexpr Vec3 kDefaultSunDirection{0.35f, 0.85f, 0.39f};
    constexpr sdk::ColorRGBA kSunTint{1.00f, 0.99f, 0.97f, 1.0f};
    out.environment.clear_color = input.interior ? kIndoorClear : kOutdoorClear;
    out.environment.ambient_color = input.interior ? kIndoorAmbient : kOutdoorAmbient;
    out.environment.sun_direction =
        FromVec3(SafeNormalize(Vec3{std::cos(sun_angle) * kSunArc.x, kSunArc.y, kSunArc.z}, kDefaultSunDirection));
    out.environment.sun_color = kSunTint;
    out.environment.weather_kind = 0u;
    out.environment.weather_intensity = 0.0f;
    out.environment.time_of_day = input.time_of_day;
    out.environment.tonemap = (!vanilla && policy.hd_lighting) ? static_cast<u8>(sdk::kTonemapPbrNeutral)
                                                               : static_cast<u8>(sdk::kTonemapOriginal);
    out.environment.interior = input.interior;
    out.environment.widescreen_mode = out.widescreen_active ? 1u : 0u;
    out.environment.presentation_phase = static_cast<u8>(input.PresentationPhase());
    out.environment.warp_epoch = out.cut_epoch;

    const f32 horizontal = std::cos(cam_angles.x) * cam_dist;
    out_cam_pos = {cam_target.x + std::sin(cam_angles.z) * horizontal, cam_target.y - std::sin(cam_angles.x) * cam_dist,
                   cam_target.z + std::cos(cam_angles.z) * horizontal};
}

void FrameArenaWings(ProjectedSceneFrame& out, Vec3& eye) {
    if (!out.arena || out.arena->wing_extent.y == 0.0f) return;
    const auto& arena = *out.arena;
    const auto target = ToVec3(out.camera.target);
    const auto forward = SafeNormalize(target - eye, {0, 0, -1});
    const auto right = SafeNormalize(::core::math::Cross(forward, {0, 1, 0}), {1, 0, 0});
    const auto up = ::core::math::Cross(right, forward);
    const auto offset = ToVec3(arena.Place(BattleLane(false, 1u), 1u)) - eye;
    const f32 half_height = ::core::math::Dot(offset, forward) / out.camera.focal_length;
    const f32 aspect = static_cast<f32>(out.viewport_width) / static_cast<f32>(out.viewport_height);
    const f32 side = arena.party_on_right ? -1.0f : 1.0f;
    // Leave one native cell of negative space outside the entire moving silhouette.
    constexpr f32 kMargin = 8.0f * kSpriteTexelSize;
    const f32 top = ::core::math::Dot(offset, up) + arena.wing_extent.y * kSpriteTexelSize + kMargin;
    const f32 outer = side * ::core::math::Dot(offset, right) + arena.wing_extent.x * kSpriteTexelSize + kMargin;
    const auto shift =
        up * std::max(0.0f, top - half_height) + right * (side * std::max(0.0f, outer - half_height * aspect));
    out.camera.target = FromVec3(target + shift);
    eye += shift;
}

[[nodiscard]] bool IsFieldPhase(sim_world::GamePhase phase) noexcept {
    using sim_world::GamePhase;
    return phase == GamePhase::Field || phase == GamePhase::Dialogue || phase == GamePhase::Shop ||
           phase == GamePhase::Cutscene;
}

void BindAreaAtlases(const AttachedAssetCache& cache, AreaAssetBindings& b, ProjectedSceneFrame& out) {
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
}

[[nodiscard]] StrView ResolveBindingEmiPath(const AreaAssetBindings& b, u32 area_id,
                                            std::array<char, kEmiPathBufSize>& buf) noexcept {
    if (b.attached_emi && !b.attached_emi->emi_path.empty()) return b.attached_emi->emi_path;
    if (b.area_proto && !b.area_proto->emi_path.empty()) return b.area_proto->emi_path;
    const int n = std::snprintf(buf.data(), buf.size(), "bin/world00/area%03u.emi", area_id);
    return {buf.data(), n > 0 ? static_cast<usize>(n) : 0u};
}

[[nodiscard]] AreaAssetBindings ResolveAreaBindings(const SceneProjectionInput& input, const AttachedAssetCache& cache,
                                                    ProjectedSceneFrame& out) {
    AreaAssetBindings b{};
    b.assets = &cache;
    b.area_proto = FindAreaPrototype(input.catalog, out.area_id, input.phase);
    if (const auto* area = cache.FindArea(out.area_id)) {
        if (input.phase == sim_world::GamePhase::Battle && out.environment.hd_lighting)
            out.arena = area->FindArena(input);
        if (!area->terrain || IsFieldPhase(input.phase) || out.arena) b.attached_emi = area;
    }
    b.emi_path = ResolveBindingEmiPath(b, out.area_id, b.emi_path_buf);
    constexpr u64 kAreaClutDomain = 0xA4EA'C107ull;
    constexpr u64 kAreaTextureDomain = 0xA4EA'7E10ull;
    b.clut_id = AttachedAssetCache::Key(kAreaClutDomain, b.emi_path, out.area_id);
    b.tex_id = AttachedAssetCache::Key(kAreaTextureDomain, b.emi_path, out.area_id);

    BindAreaAtlases(cache, b, out);
    if (b.attached_emi && b.attached_emi->terrain) return b;

    constexpr sdk::ColorRGBA kFishingTint{0.20f, 0.54f, 0.72f, 1.0f};
    constexpr sdk::ColorRGBA kCampTint{0.34f, 0.50f, 0.30f, 1.0f};
    constexpr sdk::ColorRGBA kFieldTint{0.46f, 0.56f, 0.38f, 1.0f};
    constexpr sdk::ColorRGBA kHighlight{0.78f, 0.74f, 0.66f, 1.0f};
    auto area_base = kFieldTint;
    if (input.phase == sim_world::GamePhase::Fishing) area_base = kFishingTint;
    if (input.phase == sim_world::GamePhase::Camp) area_base = kCampTint;
    AppendCatalogClutIfMissing(out, b.clut_id, out.area_id, b.emi_path, area_base, kHighlight);
    AppendCatalogIndexedTextureIfMissing(out, b.tex_id, b.clut_id, out.area_id, b.emi_path, kCatalogExtent,
                                         kCatalogExtent);
    return b;
}

void EmitSpecialProps(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                      const AreaAssetBindings& bindings, ProjectedSceneFrame& out) {
    const auto emit = [&](const auto& prop, sdk::Float3 half_size, SurfaceMaterialSpec mat) {
        mat.albedo_tex_id = prop.albedo_tex_id ? prop.albedo_tex_id : bindings.tex_id;
        if (policy.pbr_materials) mat.normal_tex_id = prop.normal_tex_id;
        EmitPrismMesh(out,
                      {
                          .draw_id = prop.entity_id,
                          .center = prop.position,
                          .half_ext = half_size,
                          .clut_id = bindings.clut_id,
                          .source_emi = bindings.emi_path,
                      },
                      mat);

        out.AppendPropLight(mat, {prop.position.x, prop.position.y + half_size.y, prop.position.z},
                            std::max(half_size.x, half_size.z));
    };
    for (const auto& prop : input.chrysm_props) {
        if (!prop.entity_id) continue;
        auto mat = SceneProjector::BuildChrysmMaterial(prop.broken_shard, policy);
        mat.emissive_intensity *= ChrysmPulse(input.anim_time_sec);
        emit(prop, prop.half_extents, mat);
    }
    for (const auto& prop : input.dragon_gene_props) {
        if (!prop.entity_id || prop.gene_id >= sim_rules::kDragonGeneCount) continue;
        emit(prop, {prop.radius, prop.radius, prop.radius},
             SceneProjector::BuildDragonGeneMaterial(prop.gene_id, prop.reactivity, policy));
    }
}

void EmitAreaTerrain(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                     const AreaAssetBindings& bindings, std::vector<sim_field::FieldTile>& tile_scratch,
                     ProjectedSceneFrame& out) {
    const auto* area = bindings.attached_emi;
    if (area && area->terrain) {
        area->EmitTerrain(input, policy, out);
        return;
    }
    const bool field = IsFieldPhase(input.phase);
    tile_scratch.clear();
    TileGrid grid{};
    if (field && input.field && !input.field->Map().Empty()) {
        grid = SampleMapTiles(input.field->Map(), tile_scratch);
    } else if (area && !area->tiles.empty()) {
        grid = {area->tiles, area->map_width, area->map_height, AssetDescriptorSource::RetailEmiArchive};
    } else {
        grid = SampleCatalogTiles(input.phase, bindings, tile_scratch);
        // The enhanced battle formation straddles the origin. Mounted geometry supplies its own coordinates.
        if (input.phase == sim_world::GamePhase::Battle && policy.hd_lighting) {
            constexpr f32 kHalfCell = kCellWorldSize * 0.5f;
            grid.origin = {
                -kHalfCell * static_cast<f32>(grid.width),
                -kHalfCell * static_cast<f32>(grid.height),
            };
        }
    }
    if (!grid.width || !grid.height || grid.tiles.size() / grid.width < grid.height) return;
    grid.tiles = grid.tiles.first(static_cast<usize>(grid.width) * grid.height);

    constexpr usize kPrismFaces = 5u;
    constexpr usize kIndicesPerQuad = 6u;
    const usize props = field ? input.chrysm_props.size() + input.dragon_gene_props.size()
                              : static_cast<usize>(input.phase == sim_world::GamePhase::Camp);
    const usize faces = grid.tiles.size() + props * kPrismFaces;
    out.vertices.reserve(out.vertices.size() + faces * kQuadSize);
    out.tangents.reserve(out.tangents.size() + faces * kQuadSize);
    out.indices.reserve(out.indices.size() + faces * kIndicesPerQuad);
    out.area_meshes.reserve(out.area_meshes.size() + kTileLayers.size() + props);

    // All variants with the same cell type share a material for this policy.
    TileMaterials materials{};
    for (usize i = 0u; i < materials.size(); ++i) {
        materials[i] = BuildTileMaterial(static_cast<u8>(i << kCellTypeShift), policy);
    }
    for (usize layer = 0u; layer < kTileLayers.size(); ++layer) {
        grid.AppendLayer(layer, bindings, materials, out);
    }
}

[[nodiscard]] u32 EmitAreaModels(const AttachedAssetCache& cache, const AreaAssetBindings& bindings,
                                 const EnhancementPolicy& policy, ProjectedSceneFrame& out) {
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
    out.emi_summary.emi_path.assign(bindings.emi_path.data(), bindings.emi_path.size());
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

const assets::import::FieldSpriteClip* AttachedAssetCache::BattlePose(const ActorVisualSnapshot& actor,
                                                                      BattleView view) const {
    const auto& input = view.input;
    if (actor.role == VisualActorRole::PartyMember)
        return actor.is_dragon_form ? nullptr : party.BattleReady(actor.character_id);
    if (actor.role != VisualActorRole::BattleEnemy && actor.role != VisualActorRole::BattleBoss) return nullptr;

    // Enemy slots refer to the current archive, independent of whether it also supplies a battle floor.
    const auto area = std::ranges::find(areas, actor.area_id, &CachedEmiAreaAsset::area_id);
    if (area == areas.end()) return nullptr;
    const auto* owner = input.battle ? input.battle->FindCombatant(actor.slot) : nullptr;
    const auto* enemy = owner && input.catalog ? input.catalog->Enemies().Find(owner->prototype_id) : nullptr;
    if (enemy && enemy->area_path != area->emi_path) return nullptr;
    const auto id = enemy ? enemy->retail_index : actor.character_id;
    return area->EnemyClip(
        id, {actor.anim_script_id, view.arena && view.arena->wing_extent.y > 0.0f && view.arena->enemy == id});
}

ActorVisualSnapshot CaptureFieldActor(const sim_field::FieldActorRecord& act, u32 area_id, i16 ground_height) {
    ActorVisualSnapshot av{};
    av.slot = act.slot_index;
    av.character_id = act.character_id;
    av.role = act.is_party_actor ? VisualActorRole::PartyMember : VisualActorRole::FieldNpc;
    av.scene_record_id = act.scene_record_id;
    CaptureScriptPose(act, av);
    av.position = adapter::FieldFixedToMeters(act.x_fixed, act.PosZInt(), act.y_fixed);
    av.ground_y = static_cast<f32>(ground_height) * adapter::kHeightUnitsToMeters;
    av.grounded = std::fabs(av.position.y - av.ground_y) <= kGroundContactTolerance;
    if (act.half_width > 0) av.half_width = static_cast<f32>(act.half_width) * kHeightUnitScale;
    if (act.half_height > 0) av.half_height = static_cast<f32>(act.half_height) * kHeightUnitScale;
    av.area_id = area_id;
    kFieldSprites.Bind(av, act.slot_index, act.scene_record_id);
    av.sprite_key_hash = MakeActorSpriteKeyHash(area_id, act.scene_record_id, av.role);
    av.joint_u = static_cast<u16>((act.scene_record_id % kJointColumns) * av.joint_size);
    av.joint_v = av.joint_size;
    return av;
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
    RefreshActors(ctx, snap);
    return snap;
}

void SceneProjector::RefreshActors(const ActorCaptureContext& ctx, SceneActorStateSnapshot& snap) {
    // Retain actor capacity. The session carries active effects across uninterrupted battle ticks.
    auto actors = std::move(snap.actors);
    actors.clear();
    snap = {.tick = ctx.tick, .cut_epoch = ctx.cut_epoch, .actors = std::move(actors)};
    if (ctx.field != nullptr) {
        snap.area_id = ctx.field->CurrentAreaId();
        const auto& cam = ctx.field->Camera().State();
        snap.camera_target = adapter::FieldFixedToMeters(cam.scroll_x_fixed, cam.height, cam.scroll_y_fixed);
        snap.camera_angles = adapter::GteAnglesToRadians(cam.angle.vx, cam.angle.vy, cam.angle.vz);
        if (IsFieldPhase(ctx.phase) && !ctx.field->Map().Empty()) {
            if (cam.moving && (ctx.field->GameFlags() & sim_field::kGameFlagScriptActive)) {
                // Scripted scroll stores the destination immediately. cam_x and cam_y track the moving focus.
                constexpr f32 kScrollScale = 1.0f / (2.0f * kFieldUnitsPerCell);
                snap.camera_target.x = kFieldUnitsPerCell - (static_cast<f32>(cam.cam_x) + 1.0f) * kScrollScale;
                snap.camera_target.z = kFieldUnitsPerCell - static_cast<f32>(cam.cam_y) * kScrollScale;
            }
            // Retail rotates the XY floor about X. The world camera measures elevation above XZ.
            snap.camera_angles.x = -0.5f * kPi - snap.camera_angles.x;
            snap.camera_distance = kFieldRestDistance + static_cast<f32>(cam.offset_z) / kFieldUnitsPerCell;
            snap.camera_focal_pixels = kFieldFocalPixels;
        } else {
            constexpr f32 kCatalogOffsetScale = 0.01f;
            snap.camera_distance += static_cast<f32>(cam.offset_z) * kCatalogOffsetScale;
        }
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
}

sdk::Float3 SceneProjector::ComputeBillboardLightingNormal(const sdk::Float3& camera_to_actor,
                                                           f32 vertical_bias) noexcept {
    const Vec3 toward_cam = SafeNormalize(Vec3{-camera_to_actor.x, 0.0f, -camera_to_actor.z}, Vec3{0.0f, 0.0f, 1.0f});
    const f32 vb = std::clamp(vertical_bias, -0.5f, 0.75f);
    constexpr Vec3 kFallbackNormal{0.0f, 0.25f, 0.968246f};
    return FromVec3(SafeNormalize(Vec3{toward_cam.x, vb, toward_cam.z}, kFallbackNormal));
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
    constexpr f32 kMinUvDeterminant = 1e-8f;
    if (std::fabs(det) > kMinUvDeterminant) {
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

void SceneProjector::ProjectInto(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                                 ProjectedSceneFrame& out) const {
    out.ClearForReuse();
    const bool vanilla = policy.IsVanilla();
    out.vanilla_bypass = vanilla;
    out.environment.hd_lighting = policy.hd_lighting && !vanilla;
    out.viewport_width = input.viewport_width > 0u ? input.viewport_width : sim_field::kCameraClassicWidth;
    out.viewport_height = input.viewport_height > 0u ? input.viewport_height : sim_field::kCameraVirtualHeight;
    out.widescreen_active = policy.widescreen && !vanilla &&
                            (static_cast<u64>(out.viewport_width) * sim_field::kCameraVirtualHeight >
                             static_cast<u64>(out.viewport_height) * sim_field::kCameraClassicWidth);
    out.target_refresh_hz = vanilla ? kSimulationHz : std::max(policy.target_refresh_hz, kSimulationHz);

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
    if (out.arena && !policy.sprite_composition) out.arena->wing_extent = {};
    Vec3 cam_pos{};
    PopulateCameraAndEnvironment(input, policy, can_interp, static_cast<f32>(out.interpolation_alpha), out, cam_pos);

    m_attached.presentation.ApplyLighting(out.area_id, out.environment);
    FrameArenaWings(out, cam_pos);
    EmitAreaTerrain(input, policy, bindings, m_tile_scratch, out);
    const u32 tmd_count = EmitAreaModels(m_attached, bindings, policy, out);
    if (IsFieldPhase(input.phase)) {
        EmitSpecialProps(input, policy, bindings, out);
        ApplyFieldMaterials(policy, out);
    }
    if (input.phase == sim_world::GamePhase::Camp) EmitCampHearthProps(bindings, policy, out);
    FinalizeMeshDraws(out);
    ProjectActorsWithComposition(input, policy, static_cast<f32>(out.interpolation_alpha), cam_pos,
                                 ActorProjectionScratch{m_composition_plan, m_actor_snapshot_scratch, bindings}, out);
    if (IsFieldPhase(input.phase)) OrderFieldDraws(out);
    if (input.phase == sim_world::GamePhase::Battle) EmitBattleImpacts(input, FromVec3(cam_pos), out);
    PopulateEmiSummary(bindings, tmd_count, out);
}

ProjectedSceneFrame SceneProjector::Project(const SceneProjectionInput& input, const EnhancementPolicy& policy) const {
    ProjectedSceneFrame out{};
    ProjectInto(input, policy, out);
    return out;
}

namespace {

[[nodiscard]] bool AppendDraws(const auto& draws, auto& destination) {
    const usize start = destination.size();
    destination.reserve(start + draws.size());
    for (const auto& draw : draws) {
        if (!destination.emplace_back().Assign(draw)) {
            destination.resize(start);
            return false;
        }
    }
    return true;
}

template <typename Source> void AppendChannel(auto& destination, Source&& source) {
    if (destination.empty()) {
        destination = std::forward<Source>(source);
    } else {
        destination.insert(destination.end(), source.begin(), source.end());
    }
}

template <typename Frame> void AppendSceneFrame(Frame&& frame, ::sim::RenderFrameOutput& out) {
    // All draw settings come from the same finalized descriptors as the host submission.
    const usize mesh_count = out.world_meshes.size();
    if (!AppendDraws(frame.meshes, out.world_meshes)) return;
    if (!AppendDraws(frame.sprites, out.world_sprites)) {
        out.world_meshes.resize(mesh_count);
        return;
    }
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
    for (auto& tex : frame.textures) {
        auto& st = out.textures.emplace_back();
        st.id = tex.texture_id;
        st.width = tex.width;
        st.height = tex.height;
        if (tex.shared_pixels)
            st.rgba8 = *tex.shared_pixels;
        else
            st.rgba8 = std::forward_like<Frame>(tex.pixels);
        st.revision = tex.revision;
        st.nearest = tex.nearest;
        st.format = tex.format;
    }

    out.palettes.reserve(out.palettes.size() + frame.clut_palettes.size());
    for (auto& clut : frame.clut_palettes) {
        out.palettes.emplace_back(clut.palette_id, std::forward_like<Frame>(clut.rgba8888));
    }

    AppendChannel(out.draw_meta, std::forward_like<Frame>(frame.draw_metas));
    AppendChannel(out.local_lights, std::forward_like<Frame>(frame.local_lights));
    AppendChannel(out.vfx_cues, std::forward_like<Frame>(frame.vfx_cues));
    out.location = std::forward_like<Frame>(frame.emi_summary.emi_path);
}

} // namespace

void SceneProjector::PopulateRenderFrameOutput(const ProjectedSceneFrame& frame, ::sim::RenderFrameOutput& out) {
    AppendSceneFrame(frame, out);
}

void SceneProjector::PopulateRenderFrameOutput(ProjectedSceneFrame&& frame, ::sim::RenderFrameOutput& out) {
    AppendSceneFrame(std::move(frame), out);
}

::sim::RenderFrameOutput SceneProjector::ProjectToRenderFrameOutput(const SceneProjectionInput& input,
                                                                    const EnhancementPolicy& policy) const {
    ::sim::RenderFrameOutput out{};
    PopulateRenderFrameOutput(Project(input, policy), out);
    return out;
}

bool SceneProjector::SubmitToRender(const sdk::HostServiceTable& services, const ProjectedSceneFrame& frame) noexcept {
    if (!sdk::SupportsRender(&services) || !SubmitAtlases(services, frame)) return false;
    const auto* r = services.render;
    void* host = services.host;
    bool ok = true;
    if (r->set_camera != nullptr) {
        ok = r->set_camera(host, &frame.camera);
    } else if (sdk::SupportsWorldCamera(&services)) {
        const sdk::WorldCamera world_cam = adapter::BuildWorldCamera(frame.camera);
        ok = sdk::SetWorldCamera(&services, world_cam);
    }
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
    // Both channels replace the previous frame, including after the last emitter expires.
    if (sdk::SupportsLocalLights(&services)) {
        ok = sdk::SubmitLocalLights(&services, frame.local_lights) && ok;
    }
    if (sdk::SupportsVfxCues(&services)) {
        ok = sdk::SubmitVfxCues(&services, frame.vfx_cues) && ok;
    }
    return ok;
}

} // namespace bof3::view
