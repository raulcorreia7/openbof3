#include <bof3/assets/import/field_tile_bake.hpp>
#include <bof3/view/field_fixtures.hpp>
#include <bof3/view/scene_projector.hpp>
#include <engine/core/hash.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <numbers>
#include <numeric>
#include <ranges>
#include <span>
#include <utility>

namespace bof3::view {

Vec3 FieldModelPose::Local(u32 index) const {
    if (!edits.empty()) {
        if (const auto it = edits.find(index); it != edits.end()) return it->second;
    }
    return shape->positions[index];
}

FieldTransform::FieldTransform(const FieldModelPose& pose) : origin(pose.position), scale(pose.scale) {
    constexpr auto kRadians = std::numbers::pi_v<f32> / 180.f;
    const auto angle = pose.yaw * kRadians;
    cosine = std::cos(angle);
    sine = std::sin(angle);
}

sdk::Float3 FieldTransform::World(Vec3 point) const {
    const auto v = point * scale;
    return {origin.x + cosine * v.x - sine * v.z, origin.y + v.y, origin.z + sine * v.x + cosine * v.z};
}

Vec3 FieldTransform::Local(Vec3 point) const {
    const auto p = point - Vec3{origin.x, origin.y, origin.z};
    return Vec3{cosine * p.x + sine * p.z, p.y, cosine * p.z - sine * p.x} / scale;
}

[[nodiscard]] SurfaceMaterialSpec BuildTileMaterial(u8 cell_code, const EnhancementPolicy& policy) noexcept {
    constexpr sdk::ColorRGBA kWater{0.20f, 0.56f, 0.72f, 1.0f};
    constexpr sdk::ColorRGBA kStone{0.58f, 0.54f, 0.48f, 1.0f};
    constexpr sdk::ColorRGBA kGrass{0.46f, 0.56f, 0.38f, 1.0f};
    constexpr f32 kWaterRoughness = 0.16f;
    constexpr f32 kWaterMatte = 0.75f;
    constexpr f32 kWaterSheen = 0.30f;
    constexpr f32 kWaterIor = 1.33f;
    constexpr f32 kStoneRoughness = 0.64f;
    constexpr f32 kStoneMatte = 0.80f;
    constexpr f32 kGrassRoughness = 0.76f;
    constexpr f32 kGrassMatte = 0.85f;
    SurfaceMaterialSpec mat{};
    const u8 high = static_cast<u8>(cell_code & kCellCodeTypeMask);
    const bool pbr = policy.pbr_materials && !policy.IsVanilla();

    if (high == static_cast<u8>(sim_field::CellType::Hazard)) {
        mat.kind = SurfaceMaterialKind::Water;
        mat.srgb_albedo = kWater;
        mat.roughness = pbr ? kWaterRoughness : kWaterMatte;
        mat.fresnel_sheen = pbr ? kWaterSheen : 0.0f;
        mat.ior = kWaterIor;
        mat.render_class = static_cast<u8>(sdk::RenderClass::Water);
        mat.draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
    } else if (high == static_cast<u8>(sim_field::CellType::Solid) ||
               high == static_cast<u8>(sim_field::CellType::Prop) ||
               high == static_cast<u8>(sim_field::CellType::Counter)) {
        mat.kind = SurfaceMaterialKind::RaisedProp;
        mat.srgb_albedo = kStone;
        mat.roughness = pbr ? kStoneRoughness : kStoneMatte;
        mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
        mat.draw_meta_flags = static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagOccluder);
    } else {
        mat.kind = SurfaceMaterialKind::Terrain;
        mat.srgb_albedo = kGrass;
        mat.roughness = pbr ? kGrassRoughness : kGrassMatte;
        mat.render_class = static_cast<u8>(sdk::RenderClass::Terrain);
        mat.draw_meta_flags = static_cast<u8>(sdk::kDrawMetaFlagNoBloom | sdk::kDrawMetaFlagGrounded);
    }

    mat.linear_albedo = SceneProjector::SrgbToLinear(mat.srgb_albedo);
    mat.metalness = 0.0f;
    mat.ao = 1.0f;
    return mat;
}

void ProjectedAreaMesh::ExpandBounds(const std::array<sdk::Float3, kQuadSize>& quad) noexcept {
    for (const sdk::Float3& p : quad) {
        aabb_min.x = std::min(aabb_min.x, p.x);
        aabb_min.y = std::min(aabb_min.y, p.y);
        aabb_min.z = std::min(aabb_min.z, p.z);
        aabb_max.x = std::max(aabb_max.x, p.x);
        aabb_max.y = std::max(aabb_max.y, p.y);
        aabb_max.z = std::max(aabb_max.z, p.z);
    }
}

namespace {
namespace field_bake = assets::import::field_bake;

struct FieldConditions {
    const sim_world::WorldFlagStore* flags = nullptr;
    u8 mode = 0u;
    u8 record = 0u;
    u8 cell = 0u;
    bool scripted = false;
    bool looking = false;
    bool front = true;

    FieldConditions(const SceneProjectionInput& input, const FieldMap& zones, const Opt<BattleArena>& arena = {}) {
        looking = input.phase == sim_world::GamePhase::Shop;
        if (!input.field) return;
        const auto& field = *input.field;
        flags = &field.Flags();
        const auto& scene = field.Sequencer().State();
        mode = scene.mode;
        record = scene.scenario_id;
        scripted = scene.ScriptActive() || field.Sequencer().CutsceneActive();
        // Script test 8 uses Area_GetZoneType at the party position, independent of collision flags.
        if (arena) {
            const auto& origin = arena->origin;
            if (const auto* zone = zones.Zone({static_cast<i32>(origin.x), static_cast<i32>(origin.z)}))
                cell = static_cast<u8>(zone->room);
        } else if (const auto* leader = field.Leader()) {
            if (const auto* zone = zones.Zone({leader->CellX(), leader->CellY()})) cell = static_cast<u8>(zone->room);
        }
        const auto& camera = field.Camera().State();
        looking = looking || camera.orbit_angle != sim_field::CameraAngle3{};
        front = (static_cast<u32>(camera.angle.vz - sim_field::kCameraAngle45) &
                 static_cast<u32>(sim_field::kCameraAngleMask)) <= sim_field::kCameraAngleCircle / 2;
    }

    [[nodiscard]] bool Matches(const TileAnimation& gate) const {
        const auto value = static_cast<u8>(gate.gate_flag);
        switch (gate.gate_kind) {
        case TileAnimGate::Always:
            return true;
        case TileAnimGate::Disabled:
            return false;
        case TileAnimGate::LocalFlag:
            return (flags && flags->TestScenarioFlag(static_cast<u8>(gate.gate_bank),
                                                     value & FieldStory::kLocalFlagBitMask)) != gate.gate_negated;
        case TileAnimGate::SceneScript:
            return scripted != gate.gate_negated;
        case TileAnimGate::SceneMode:
            return mode == value;
        case TileAnimGate::CellType:
            return cell != value;
        case TileAnimGate::LookOrShop:
            return looking != gate.gate_negated;
        case TileAnimGate::CameraYaw:
            return front != gate.gate_negated;
        case TileAnimGate::SceneRecord:
            return record == value;
        }
        return false;
    }

    [[nodiscard]] bool Matches(u16 raw) const {
        if (raw == kDefaultMapGate) return true;
        TileAnimation gate{};
        field_bake::ApplyAnimGate(gate, raw);
        return Matches(gate);
    }
};

// Opaque floors and occluders precede the four semi-transparent ABR modes.
constexpr std::array kBlends{
    sdk::kBlendAlpha,    sdk::kBlendAlpha,       sdk::kBlendAlpha,
    sdk::kBlendAdditive, sdk::kBlendSubtractive, sdk::kBlendQuarterAdditive,
    sdk::kBlendAdditive, // Authored crystal panels keep ABR1 but own separate material metadata.
    sdk::kBlendAlpha,    sdk::kBlendAlpha,       sdk::kBlendQuarterAdditive, // Sea, wake and current.
};
constexpr usize kCrystalBatch = 6u;
constexpr usize kSeaBatch = kCrystalBatch + 1u;
constexpr u8 kWakeBatch = kSeaBatch + 1u;
constexpr u8 kCurrentBatch = kWakeBatch + 1u;
constexpr usize kWallBatch = 1u;
constexpr usize kSemiBatch = 2u;
constexpr usize kQuarterAdditiveBatch = kSemiBatch + 3u;
constexpr usize kIndicesPerQuad = 6u;
constexpr sdk::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};
using TerrainBatches = std::array<ProjectedAreaMesh, kBlends.size()>;

struct TerrainFaces {
    std::vector<MapQuad> quads;
    usize floors = 0u;

    [[nodiscard]] usize BatchFor(usize index, Span<const u8> blends, bool modern) const noexcept {
        const auto texture = quads[index].texture;
        if (texture == 0u) return kBlends.size();
        const auto batch = blends[texture];
        if (batch == kSeaBatch && index >= floors) return kWallBatch;
        if (!modern && batch >= kSeaBatch) {
            if (batch == kSeaBatch) return 0u;
            return batch == kWakeBatch ? kSemiBatch : kQuarterAdditiveBatch;
        }
        if (batch || index < floors) return batch;
        // Supplemental geometry includes stair treads and bridge decks. The
        // original list order identifies neither a wall nor a support surface.
        if (modern) {
            const auto& v = quads[index].vertices;
            const auto n = ::core::math::Cross(v[1] - v[0], v[2] - v[0]);
            if (std::abs(n.y) > kProjectionHeightScale * std::hypot(n.x, n.z)) return 0u;
        }
        return kWallBatch;
    }
};

[[nodiscard]] MapQuad FloorQuad(const FieldMap& map, usize index) {
    const auto x = static_cast<f32>(index % map.width);
    const usize row = index / map.width;
    const auto z = static_cast<f32>(row);
    const auto& h = map.corner_heights[index];
    return {
        {Vec3{x, h[0], z}, Vec3{x + 1, h[1], z}, Vec3{x, h[2], z + 1}, Vec3{x + 1, h.back(), z + 1}},
        map.grid[index],
    };
}

// Both the surface and its light use the center of the first tile as the field origin.
[[nodiscard]] Vec3 FieldPoint(Vec3 p) noexcept {
    return {p.x - 0.5f, kProjectionHeightScale * p.y, p.z - 0.5f};
}

struct MountedFixture {
    sdk::LocalLight light;
    u16 gate;
};

// Four-bit textures use a strip of CLUT row 483, eight-bit textures use the entire row.
using visuals::FixtureCell;
using visuals::FixtureMount;
constexpr u32 kPaletteBase = 483u << 6u;

const FixtureCell* MatchFixture(Span<const FixtureCell> cells, u32 page, bool semi, field_bake::PanelFace bounds) {
    for (const auto& cell : cells) {
        if (page == cell.page && kPaletteBase + bounds.clut == cell.clut && semi == cell.semi &&
            visuals::FixtureMatchesBounds(cell, bounds.left, bounds.top, bounds.right, bounds.bottom))
            return &cell;
    }
    return nullptr;
}

const FixtureCell* BindTile(usize area, Span<const FixtureCell> cells, const field_bake::TileSource& source,
                            u8& batch) {
    // Area_ApplyTileToQuad selects the bank at (320 + 128 * bank, 256).
    constexpr u32 kTileSemiFlag = 0x8000u;
    const u32 d = source.descriptor;
    const u32 bank = (d >> 28u) & 3u;
    const u32 palette = (d >> 24u) & 15u;
    const bool indexed4 = (d >> 31u) != 0;
    const u32 page = (indexed4 ? 0x15u : 0x95u) + 2u * bank + (((d >> 12u) & 3u) << 5u);
    const auto clut = static_cast<u16>(indexed4 ? palette : palette << 6u);
    const auto [left, right] = std::ranges::minmax(source.uv, {}, &assets::formats::MapUv::u);
    const auto [top, bottom] = std::ranges::minmax(source.uv, {}, &assets::formats::MapUv::v);
    const bool semi = (d & kTileSemiFlag) != 0u;
    if (visuals::FieldWater(area, static_cast<u16>(page), static_cast<u16>(kPaletteBase + clut), semi, left.u, top.v)) {
        if (!semi)
            batch = kSeaBatch;
        else
            batch = batch == kSemiBatch ? kWakeBatch : kCurrentBatch;
        return nullptr;
    }
    return MatchFixture(cells, page, semi, {clut, left.u, top.v, right.u, bottom.v});
}

[[nodiscard]] Vec3 MountPoint(const MapQuad& face, const field_bake::TileSource& source,
                              const visuals::FixtureCell& cell) {
    // Texel applies the same UV flips and quarter turn as the baked albedo.
    constexpr u32 kEdge = field_bake::kTileSize - 1u;
    const auto top = std::ranges::min(source.uv, {}, &assets::formats::MapUv::v).v;
    const float down = visuals::FixtureMountV(cell);
    Vec3 point{};
    for (usize i = 0; i < face.vertices.size(); ++i) {
        const auto uv =
            field_bake::Texel(source.uv, source.descriptor >> 16u, (i & 1u) ? kEdge : 0u, (i & 2u) ? kEdge : 0u);
        point += face.vertices[i] * (0.5f * (uv.v == top ? 1.0f - down : down));
    }
    return FieldPoint(point);
}

void BindFixture(std::vector<MountedFixture>& mounts, const FixtureCell& cell, const MapQuad& face,
                 const field_bake::TileSource& source) {
    if (cell.mount == FixtureMount::CrystalCore) {
        // Only the bottom-left cell covers the two crossed planes, not the surrounding facets.
        constexpr u32 kEdge = field_bake::kTileSize - 1u;
        const auto [left, right] = std::ranges::minmax(source.uv, {}, &assets::formats::MapUv::u);
        const auto [top, bottom] = std::ranges::minmax(source.uv, {}, &assets::formats::MapUv::v);
        if (left.u != cell.left || right.u != cell.left + kEdge || top.v + kEdge != cell.bottom ||
            bottom.v != cell.bottom)
            return;
    } else if (!visuals::HasWick(cell.mount)) {
        return;
    }
    const auto p = MountPoint(face, source, cell);
    // The two intersecting core panels of a Plant crystal have exactly the same center.
    if (std::ranges::any_of(mounts, [&](const MountedFixture& m) {
            return m.gate == face.gate && m.light.x == p.x && m.light.y == p.y && m.light.z == p.z;
        }))
        return;
    auto light = visuals::FixtureProfile(cell.lamp);
    if (cell.mount == FixtureMount::CrystalCore) {
        // The crossed core occupies a physical volume. Its light must reach past the glass.
        f32 extent = 0.0f;
        for (const auto& v : face.vertices) {
            const auto corner = FieldPoint(v);
            extent = std::max({extent, std::abs(corner.x - p.x), std::abs(corner.z - p.z)});
        }
        light.radius = PropLightRadius(extent);
    } else {
        constexpr f32 kSpan = kFieldRestDistance * sim_field::kCameraVirtualHeight / kFieldFocalPixels;
        light.radius *= kSpan;
    }
    light.x = p.x;
    light.y = p.y;
    light.z = p.z;
    mounts.push_back({light, face.gate});
}

struct TerrainProjection {
    u32 atlas_height{};
    QuadShading shading{};
    bool water{};
    bool operator==(const TerrainProjection&) const = default;

    [[nodiscard]] static TerrainProjection ForPolicy(u32 height, const EnhancementPolicy& policy) {
        return {height, policy.hd_lighting && policy.pbr_materials ? QuadShading::Terrain : QuadShading::Flat,
                !policy.IsVanilla()};
    }
};

void AppendFieldQuad(ProjectedMeshBuffers& out, ProjectedAreaMesh& mesh, const MapQuad& face,
                     TerrainProjection projection) {
    // The party stands at integer cell centers on the TR to BL diagonal. Atlas order is TL, TR, BL, BR.
    const auto corner = [&](usize i) -> sdk::Float3 {
        const auto v = FieldPoint(face.vertices[i]);
        return {v.x, v.y, v.z};
    };
    const std::array quad{corner(2u), corner(kQuadCornerCount - 1u), corner(1u), corner(0u)};
    constexpr auto kSize = field_bake::kTileSize;
    const auto x = (face.texture % field_bake::kAtlasColumns) * kSize;
    const auto y = (face.texture / field_bake::kAtlasColumns) * kSize;
    constexpr auto kWidth = static_cast<f32>(field_bake::kAtlasColumns * kSize);
    const auto height = static_cast<f32>(projection.atlas_height);
    const f32 u0 = (static_cast<f32>(x) + 0.5f) / kWidth;
    const f32 v0 = (static_cast<f32>(y) + 0.5f) / height;
    const f32 u1 = (static_cast<f32>(x + kSize) - 0.5f) / kWidth;
    const f32 v1 = (static_cast<f32>(y + kSize) - 0.5f) / height;
    if (out.vertices.size() == mesh.vertex_offset) mesh.aabb_min = mesh.aabb_max = quad.front();
    mesh.ExpandBounds(quad);
    out.AppendQuadWithTbn(mesh.vertex_offset, quad, {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}}, kWhite,
                          mesh.semi_transparent ? QuadShading::Flat : projection.shading);
}

[[nodiscard]] TerrainBatches BuildBatches(const TerrainFaces& faces, Span<const u8> blends,
                                          TerrainProjection projection,
                                          const std::shared_ptr<ProjectedMeshBuffers>& buffers) {
    TerrainBatches batches{};
    const usize count = faces.quads.size();
    if (!count) return batches;
    auto& out = *buffers;
    // A folded field tile has separate diagonal vertices for its two face normals.
    const usize vertices = count * (projection.shading == QuadShading::Terrain ? kIndicesPerQuad : kQuadCornerCount);
    out.vertices.reserve(vertices);
    out.tangents.reserve(vertices);
    out.indices.reserve(count * kIndicesPerQuad);
    const usize batch_count = projection.water ? batches.size() : kSeaBatch;
    for (usize batch = 0u; batch < batch_count; ++batch) {
        auto& mesh = batches[batch];
        mesh.semi_transparent = batch >= kSemiBatch && batch != kSeaBatch;
        mesh.vertex_offset = out.vertices.size();
        mesh.index_offset = out.indices.size();
        for (usize i = 0u; i < count; ++i) {
            if (faces.BatchFor(i, blends, projection.water) == batch)
                AppendFieldQuad(out, mesh, faces.quads[i], projection);
        }
        mesh.vertex_count = out.vertices.size() - mesh.vertex_offset;
        mesh.index_count = out.indices.size() - mesh.index_offset;
        if (mesh.vertex_count) mesh.fixed_geometry = buffers;
        if (batch == kCrystalBatch) mesh.material.kind = SurfaceMaterialKind::ChrysmCrystal;
        if (batch >= kSeaBatch) mesh.material.kind = SurfaceMaterialKind::Water;
        mesh.is_occluder = batch == kWallBatch;
        mesh.casts_shadow = mesh.is_occluder;
        mesh.blend = kBlends[batch];
    }
    return batches;
}

void ApplyPatch(MapQuad& face, const CellPatch& patch, bool active) {
    if (!active && !patch.has_false_branch) return;
    face.texture = active ? patch.grid : patch.false_grid;
    if (!(active ? patch.has_corners : patch.false_has_corners)) return;
    const auto& heights = active ? patch.corners : patch.false_corners;
    for (usize i = 0; i < heights.size(); ++i) face.vertices[i].y = heights[i];
}

// A projected frame can outlive its field. Return capacity only after the last draw releases its snapshot.
struct TerrainBufferSpare {
    std::mutex mutex;
    ProjectedMeshBuffers storage;

    void Exchange(ProjectedMeshBuffers& frame) {
        std::scoped_lock lock(mutex);
        std::swap(storage, frame);
    }
};

struct TerrainBufferLease {
    std::shared_ptr<TerrainBufferSpare> spare;
    ProjectedMeshBuffers geometry;

    explicit TerrainBufferLease(std::shared_ptr<TerrainBufferSpare> owner) : spare(std::move(owner)) {
        spare->Exchange(geometry);
    }
    ~TerrainBufferLease() {
        geometry.vertices.clear();
        geometry.tangents.clear();
        geometry.indices.clear();
        spare->Exchange(geometry);
    }
    TerrainBufferLease(const TerrainBufferLease&) = delete;
    TerrainBufferLease& operator=(const TerrainBufferLease&) = delete;
};

SurfaceMaterialSpec FieldMaterial(const ProjectedAreaMesh& mesh, const EnhancementPolicy& policy, f64 time) {
    if (mesh.material.kind == SurfaceMaterialKind::ChrysmCrystal && policy.pbr_materials) {
        // ABR1 already shades the original palette. Keep its texture and vertex tint.
        auto mat = SceneProjector::BuildChrysmMaterial(false, policy);
        mat.emissive_intensity *= ChrysmPulse(time);
        return mat;
    }
    const bool water = mesh.material.kind == SurfaceMaterialKind::Water;
    auto type = mesh.is_occluder ? sim_field::CellType::Prop : sim_field::CellType::Open;
    if (water) type = sim_field::CellType::Hazard;
    auto mat = BuildTileMaterial(static_cast<u8>(type), policy);
    if (!policy.IsVanilla() && !water && !mesh.is_occluder && !mesh.semi_transparent)
        mat.draw_meta_flags |= contract::kDrawMetaFlagShadowReceiver;
    mat.srgb_albedo = kWhite;
    mat.linear_albedo = {1.0f, 1.0f, 1.0f};
    return mat;
}

struct MountedModel {
    ProjectedAreaMesh mesh;
    FieldGuard guard;
    usize texture = 0u;
    bool crystal_body = false;
};

// The setup VM also supports writes. Evaluate its predicates on a snapshot to keep projection read-only.
sim_field::ScriptRuntimeContext ModelContext(const SceneProjectionInput& input, const FieldConditions& conditions,
                                             sim_world::WorldFlagStore& flags) {
    if (!input.field) return {};
    const auto& field = *input.field;
    flags = field.Flags();
    const auto& scene = field.Sequencer().State();
    const auto* leader = field.Leader();
    return {
        .flags = &flags,
        .party = input.party,
        .area_id = field.CurrentAreaId(),
        .cell_type = conditions.cell,
        .scenario_id = conditions.record,
        .scenario_step = static_cast<u8>(scene.step),
        .scenario_flags = scene.flags,
        .script_scenario_id = conditions.record,
        .leader_character_id = leader ? static_cast<u8>(leader->character_id) : u8{0},
    };
}

bool ModelVisible(const FieldGuard& guard, const sim_field::ScriptRuntimeContext& context) {
    const auto test = [&](u16 key) {
        if (key & FieldStory::kLocalFlagBit) {
            const auto bank =
                static_cast<u8>((key & FieldStory::kLocalFlagBankMask) >> FieldStory::kLocalFlagBankShift);
            return context.flags && context.flags->TestScenarioFlag(bank, key & FieldStory::kLocalFlagBitMask);
        }
        return sim_field::AreaSetupVm::EvaluateTest(static_cast<u8>(key >> FieldStory::kGroupShift),
                                                    static_cast<u8>(key), context);
    };
    return std::ranges::all_of(guard.clauses, [&](const FieldClause& clause) {
        return std::ranges::any_of(clause.keys, test) != clause.negate;
    });
}

struct PanelPose {
    f32 height{};
    sdk::ColorRGBA tint = kWhite;
};

// Route panels can set tint and snap to an absolute height before the field becomes visible.
// Only bake immediate setup commands. Timed moves and scenario branches belong to the simulation.
PanelPose InitialPanelPose(const Placement& placement, f32 ground) {
    constexpr u8 kSetTint = 0xeau;
    constexpr u8 kMoveZ = 0xf4u;
    constexpr f32 kNeutral = 128.0f;
    constexpr f32 kHeightUnits = 256.0f;
    const auto& program = placement.script_program;
    PanelPose pose{ground};
    if (program.empty()) return pose;
    sim_field::FieldActorRecord actor{};
    actor.SetPosZInt(static_cast<i16>(ground * kHeightUnits));
    sim_field::ScriptRuntimeContext context{};
    while (actor.script_cursor < program.size()) {
        const auto op = program[actor.script_cursor];
        if (op != kSetTint && op != kMoveZ) break;
        if (sim_field::ActorScriptVm::OpcodeLength(op) > program.size() - actor.script_cursor) break;
        (void)sim_field::ActorScriptVm::Step(actor, program, context);
        if (op == kSetTint) {
            pose.tint = {
                static_cast<u8>(actor.tint_r) / kNeutral,
                static_cast<u8>(actor.tint_g) / kNeutral,
                static_cast<u8>(actor.tint_b) / kNeutral,
                1.0f,
            };
        } else {
            if (actor.timer != 1u) break;
            actor.SetPosZInt(static_cast<i16>(actor.PosZInt() + actor.vel_z));
            pose.height = static_cast<f32>(actor.PosZInt()) / kHeightUnits;
        }
    }
    return pose;
}

// A placement can use several palettes, and a palette can also contain unrelated artwork.
// Split only at a change of material, retaining the native order within each texture draw.
struct PanelBatch {
    std::shared_ptr<ProjectedMeshBuffers> buffers;
    std::vector<MountedModel>& mounts;
    Span<const FixtureCell> cells;
    usize texture;

    ProjectedAreaMesh* SharedFoliage() const {
        if (mounts.empty() || mounts.back().texture != texture || !mounts.back().guard.clauses.empty() ||
            mounts.back().mesh.panel_flags)
            return nullptr;
        return &mounts.back().mesh;
    }

    ProjectedAreaMesh& Begin(const AreaModel& model, const Placement& placement, const field_bake::PanelSource* panel,
                             const PanelPose& pose, FixtureMount type) const {
        auto& mount = mounts.emplace_back();
        mount.texture = texture;
        mount.guard = placement.guard;
        auto& mesh = mount.mesh;
        mesh.vertex_offset = buffers->vertices.size();
        mesh.index_offset = buffers->indices.size();
        mesh.fixed_geometry = buffers;
        mesh.is_occluder = true;
        mesh.casts_shadow = !model.semi_transparent;
        mesh.sort_bias = model.sort_bias;
        mesh.semi_transparent = model.semi_transparent;
        mesh.blend = model.semi_transparent ? kBlends[kSemiBatch + model.abr] : sdk::kBlendAlpha;
        if (panel) {
            mesh.panel_range = panel->range;
            mesh.panel_flags = panel->flags;
            mesh.panel_anchor = {placement.position.x, pose.height, placement.position.y};
            mesh.panel_index = placement.value;
        }
        if (type == FixtureMount::CrystalBody || type == FixtureMount::CrystalFacet) {
            mesh.material.kind = SurfaceMaterialKind::ChrysmCrystal;
        }
        return mesh;
    }

    FixtureMount Classify(const AreaModel& model, const field_bake::PanelSource* panel, usize face) const {
        if (!panel || cells.empty() || face >= panel->faces.size()) return FixtureMount::Surface;
        // PanelPiece uses four-bit bank 3 at (704, 256).
        const auto& source = panel->faces[face];
        const u32 page = 0x1bu | (u32{model.abr} << 5u);
        const auto* cell = MatchFixture(cells, page, model.semi_transparent, source);
        return cell ? cell->mount : FixtureMount::Surface;
    }
};

StrView FixtureName(FixtureMount type) {
    static constexpr auto kNames = std::to_array<StrView>(
        {{}, "Hearth", "Campfire", "Candle", "Sconce", "Chrysm crystal", "Chrysm crystal", "Chrysm crystal"});
    static_assert(kNames.size() == std::to_underlying(FixtureMount::CrystalFacet) + 1u);
    const auto index = std::to_underlying(type);
    return index < kNames.size() ? kNames[index] : StrView{};
}

constexpr std::array<usize, kQuadCornerCount> kModelOrder{2u, 3u, 1u, 0u};

// Weld only identical source positions. Face UVs, hard normals and separate
// placements remain independent even when an edit moves two points together.
std::shared_ptr<const FieldModelShape> ModelShape(const AreaModel& model) {
    auto shape = std::make_shared<FieldModelShape>();
    shape->lit = model.lit;
    std::map<std::array<f32, Vec3::length()>, u32> ids;
    for (const auto& face : model.quads) {
        auto& quad = shape->quads.emplace_back();
        for (usize i = 0; i < quad.size(); ++i) {
            const auto v = face.vertices[kModelOrder[i]];
            const auto [it, inserted] = ids.emplace(std::array{v.x, v.y, v.z}, static_cast<u32>(ids.size()));
            if (inserted) shape->positions.push_back(v);
            quad[i] = it->second;
        }
    }
    return shape;
}

void AppendPanelFace(ProjectedMeshBuffers& out, ProjectedAreaMesh& mesh, const FieldModelPose& pose,
                     const FieldTransform& transform, u32 index, const std::array<sdk::Float2, kQuadSize>& uv) {
    out.model_faces.push_back({pose.id, index});
    std::array<sdk::Float3, kQuadSize> quad{};
    const auto& corners = pose.shape->quads[index];
    for (usize i = 0; i < quad.size(); ++i) quad[i] = transform.World(pose.Local(corners[i]));
    if (out.vertices.size() == mesh.vertex_offset) mesh.aabb_min = mesh.aabb_max = quad.front();
    mesh.ExpandBounds(quad);
    out.AppendQuadWithTbn(mesh.vertex_offset, quad, uv, pose.tint);
    mesh.vertex_count = out.vertices.size() - mesh.vertex_offset;
    mesh.index_count = out.indices.size() - mesh.index_offset;
    // Unlit panels and paired foliage use a neutral tint on both sides.
    if (!pose.shape->lit) {
        for (auto& v : std::span(out.vertices).last(kQuadCornerCount)) v.normal = {0.0f, 1.0f, 0.0f};
    }
}

void AppendModel(const PanelBatch& batch, const FieldMap& map, const Placement& placement, FieldModelPose& transform,
                 u32 texture, const field_bake::PanelSource* panel) {
    auto& out = *batch.buffers;
    const auto& model = map.models[*placement.model_index];
    const auto& image = map.model_textures[texture];
    const PanelPose pose{transform.position.y, transform.tint};
    ProjectedAreaMesh* current = nullptr;
    FixtureMount previous = FixtureMount::Surface;
    if (!panel && placement.guard.clauses.empty()) current = batch.SharedFoliage();
    const FieldTransform to_world(transform);
    for (usize index = 0; index < model.quads.size(); ++index) {
        const auto& face = model.quads[index];
        if (face.texture != texture) continue;
        const auto type = batch.Classify(model, panel, index);
        if (const auto name = FixtureName(type); !name.empty()) transform.name = name;
        if (!current || previous != type) {
            current = &batch.Begin(model, placement, panel, pose, type);
            previous = type;
        }
        auto& mesh = *current;
        std::array<sdk::Float2, kQuadSize> uv{};
        for (usize i = 0; i < uv.size(); ++i) {
            const auto t = face.uv[kModelOrder[i]];
            uv[i] = {t.x / static_cast<f32>(image.width), t.y / static_cast<f32>(image.height)};
        }
        AppendPanelFace(out, mesh, transform, to_world, static_cast<u32>(index), uv);
        // Mixed artwork may contain several separate runs. Only a complete body can own a light.
        batch.mounts.back().crystal_body =
            type == FixtureMount::CrystalBody && mesh.vertex_count == model.quads.size() * kQuadCornerCount;
    }
}

void BakeModels(CachedEmiAreaAsset& asset, FieldMap& map, std::vector<MountedModel>& mounts,
                Span<const field_bake::PanelSource> panels, const FieldPreviewEdits& edits) {
    if (map.model_textures.empty() || asset.textures.empty()) return;
    asset.placements.clear();
    asset.model_overrides.clear();
    std::vector<std::shared_ptr<const FieldModelShape>> shapes(map.models.size());
    for (u32 id = 0; id < map.placements.size(); ++id) {
        auto& placement = map.placements[id];
        if (!placement.model_index || map.models[*placement.model_index].quads.empty()) continue;
        const auto pos = placement.position;
        const auto pose = InitialPanelPose(
            placement, kProjectionHeightScale * SampleTerrainHeight(map.width, map.height, map.corner_heights, pos));
        // SYS_InitScratchpad uses g_ActorFacingAngles with facing five at zero and eighth-turn increments.
        constexpr auto kIdentity = static_cast<f32>(sim_field::Facing::Down);
        constexpr f32 kTurnDegrees = 45.f;
        const auto yaw = (static_cast<f32>(placement.direction) - kIdentity) * kTurnDegrees;
        auto& transform = asset.placements.emplace_back(FieldModelPose{id,
                                                                       *placement.model_index,
                                                                       {pos.x, pose.height, pos.y},
                                                                       yaw,
                                                                       1.f,
                                                                       placement.script_program.size(),
                                                                       placement.guard.clauses.size(),
                                                                       pose.tint});
        if (transform.model >= panels.size())
            transform.name = "Foliage";
        else if (placement.kind == PlacementKind::Actor)
            transform.name = "Talking panel";
        else
            transform.name = transform.script_bytes ? "Scripted panel" : "Scenery";
        const auto edit = std::ranges::find(edits.models, id, &FieldModelPose::id);
        if (edit != edits.models.end()) {
            transform = *edit;
            placement.position = {edit->position.x, edit->position.z};
        }
        auto& shape = shapes[transform.model];
        if (!shape) shape = ModelShape(map.models[transform.model]);
        transform.shape = shape;
    }
    auto buffers = std::make_shared<ProjectedMeshBuffers>();
    for (u32 i = 0; i < map.model_textures.size(); ++i) {
        auto& image = map.model_textures[i];
        if (image.rgba.empty()) continue;
        const auto texture = asset.textures.size();
        const PanelBatch batch{buffers, mounts, visuals::FixtureCells(visuals::FieldAtlas(asset.area_id)), texture};
        for (auto& transform : asset.placements) {
            const auto& placement = map.placements[transform.id];
            const auto idx = transform.model;
            if (!std::ranges::contains(map.models[idx].quads, i, &AreaModelQuad::texture)) continue;
            AppendModel(batch, map, placement, transform, i, idx < panels.size() ? &panels[idx] : nullptr);
        }
        if (mounts.empty() || mounts.back().texture != texture) continue;
        auto& atlas = asset.textures.emplace_back();
        atlas.texture_id = ::core::Fnv1a64MixU64(asset.textures.front().texture_id, texture);
        atlas.revision = ::core::Fnv1a64(ByteSpan{image.rgba});
        atlas.clut_palette_id = asset.textures.front().clut_palette_id;
        atlas.area_id = asset.area_id;
        atlas.width = image.width;
        atlas.height = image.height;
        atlas.source = AssetDescriptorSource::RetailEmiArchive;
        atlas.source_emi_path = asset.emi_path;
        atlas.shared_pixels = std::make_shared<const std::vector<::core::byte>>(std::move(image.rgba));
    }
}

struct ResolvedTerrain {
    std::shared_ptr<const TerrainBatches> fixed;
    TerrainBatches dynamic;
};

struct TerrainCache {
    std::mutex mutex;
    TerrainProjection projection{};
    std::shared_ptr<const TerrainBatches> fixed;
    std::vector<u32> slots;
    TerrainFaces resolved;
    std::vector<MapQuad> previous;
    std::shared_ptr<TerrainBufferSpare> spare;
    TerrainBatches batches{};

    void SetProjection(const TerrainFaces& faces, Span<const u8> blends, TerrainProjection next) {
        if (fixed && projection == next) return;
        // Fixed meshes need no spare capacity for later folds. Animated meshes retain their reusable buffers.
        auto buffers = std::make_shared<ProjectedMeshBuffers>();
        auto meshes = BuildBatches(faces, blends, next, buffers);
        buffers->vertices.shrink_to_fit();
        buffers->tangents.shrink_to_fit();
        fixed = std::make_shared<const TerrainBatches>(std::move(meshes));
        projection = next;
        // A live lighting policy change also invalidates the animated geometry at a paused tick.
        previous.clear();
    }

    void ResolveSlots(Span<const TileAnimation> animations, usize count, const FieldConditions& conditions, f64 time) {
        if (animations.empty()) return;
        slots.resize(count);
        std::ranges::iota(slots, 0u);
        for (const auto& anim : animations) {
            if (!anim.period || !conditions.Matches(anim)) continue;
            const f64 phase = std::floor(std::fmod(time * anim.frame_rate_hz, anim.period));
            for (const auto& [last, slot] : anim.frames) {
                if (phase > last) continue;
                slots[anim.slot] = slot;
                break;
            }
        }
    }

    // Compare the fully resolved faces so paused scripts, camera gates and non-monotonic seeks stay independent.
    [[nodiscard]] TerrainBatches Project(Span<const u8> blends) {
        const auto before = std::as_bytes(std::span{previous});
        const auto after = std::as_bytes(std::span{resolved.quads});
        if (before.size() != after.size() || std::memcmp(before.data(), after.data(), after.size()) != 0) {
            if (!spare) spare = std::make_shared<TerrainBufferSpare>();
            auto lease = std::make_shared<TerrainBufferLease>(spare);
            batches = BuildBatches(resolved, blends, projection, {lease, &lease->geometry});
            previous.swap(resolved.quads);
        }
        return batches;
    }
};

} // namespace

struct CachedFieldTerrain {
    sdk::ColorRGBA clear_color{};
    std::vector<u8> visible;
    std::vector<u8> blends;
    std::vector<TileAnimation> animations;
    std::vector<std::pair<usize, CellPatch>> patches;
    TerrainFaces changing;
    TerrainFaces fixed;
    std::vector<MountedFixture> fixtures;

    FieldMap zones;
    std::vector<MountedModel> models;
    bool has_water = false;
    mutable TerrainCache cache;

    void BindTiles(usize area, Span<const MapQuad> geometry, Span<const field_bake::TileSource> tiles) {
        const auto cells = visuals::FixtureCells(visuals::FieldAtlas(area));
        for (auto& blend : blends) blend = (blend & 1u) ? static_cast<u8>(kSemiBatch + (blend >> 1u)) : 0u;
        // Animation resolves a new atlas slot, so classify every source, including secondary frames.
        std::vector<const FixtureCell*> bindings(cells.empty() ? 0u : tiles.size());
        for (usize i = 1; i < std::min(tiles.size(), blends.size()); ++i) {
            const auto* cell = BindTile(area, cells, tiles[i], blends[i]);
            if (blends[i] >= kSeaBatch) has_water = true;
            if (!cell) continue;
            bindings[i] = cell;
            if (cell->mount == FixtureMount::CrystalCore) blends[i] = kCrystalBatch;
        }
        if (cells.empty()) return;
        for (const auto& face : geometry) {
            if (face.texture < bindings.size() && bindings[face.texture]) {
                BindFixture(fixtures, *bindings[face.texture], face, tiles[face.texture]);
            }
        }
    }

    void EmitEnvironment(const FieldConditions& conditions, ProjectedSceneFrame& out) const {
        out.environment.clear_color = clear_color;
        if (!out.environment.hd_lighting) return;
        for (const auto& mount : fixtures) {
            if (conditions.Matches(mount.gate)) out.local_lights.push_back(mount.light);
        }
    }

    [[nodiscard]] ResolvedTerrain ResolveBatches(const SceneProjectionInput& input, const FieldConditions& conditions,
                                                 TerrainProjection projection) const {
        std::scoped_lock lock(cache.mutex);
        projection.water &= has_water;
        cache.SetProjection(fixed, blends, projection);
        if (changing.quads.empty()) return {cache.fixed, {}};
        auto& faces = cache.resolved;
        faces = changing;
        for (const auto& [index, patch] : patches) {
            ApplyPatch(faces.quads[index], patch, conditions.Matches(patch.gate));
        }
        cache.ResolveSlots(animations, blends.size(), conditions, input.anim_time_sec);
        const auto& slots = cache.slots;
        for (auto& face : faces.quads) {
            if (!conditions.Matches(face.gate)) face.texture = 0u;
            // A VRAM copy can itself select a slot with an animated palette.
            if (face.texture && !slots.empty()) face.texture = slots[slots[face.texture]];
        }
        return {cache.fixed, cache.Project(blends)};
    }
};

void CachedEmiAreaAsset::BakeTerrain(FieldMap&& map, const field_bake::FieldSources& sources,
                                     const FieldPreviewEdits& edits) {
    auto field = std::make_shared<CachedFieldTerrain>();
    field->clear_color = {map.clear_color.r, map.clear_color.g, map.clear_color.b, map.clear_color.a};
    field->blends = std::move(map.tile_blend);
    field->animations = std::move(map.animations);
    field->BindTiles(area_id, map.geometry, sources.tiles);
    std::vector<u8> animated(field->blends.size());
    for (const auto& anim : field->animations) animated[anim.slot] = 1u;

    // Every patch on a cell must update the same quad, in script order.
    std::vector<usize> patched(map.grid.size());
    for (const auto& patch : map.cell_patches) patched[usize{patch.y} * map.width + patch.x] = 1u;
    auto& fixed = field->fixed;
    constexpr u32 kRgbMask = 0x00ffffffu;
    field->visible.reserve(map.colors.size());
    for (usize i = 0; i < map.grid.size(); ++i) {
        field->visible.push_back((map.colors[i] & kRgbMask) != 0u);
        if (patched[i] || animated[map.grid[i]]) {
            patched[i] = field->changing.quads.size();
            field->changing.quads.push_back(FloorQuad(map, i));
        } else if (map.grid[i]) {
            fixed.quads.push_back(FloorQuad(map, i));
        }
    }
    for (const auto& patch : map.cell_patches) {
        field->patches.emplace_back(patched[usize{patch.y} * map.width + patch.x], patch);
    }
    fixed.floors = fixed.quads.size();
    field->changing.floors = field->changing.quads.size();
    for (const auto& face : map.geometry) {
        const bool dynamic = face.gate != kDefaultMapGate || animated[face.texture];
        (dynamic ? field->changing : fixed).quads.push_back(face);
    }
    fixed.quads.shrink_to_fit();
    field->zones.music_zones = std::move(map.music_zones);
    BakeModels(*this, map, field->models, sources.panels, edits);
    terrain = std::move(field);
}

namespace {

// Actor_ProjectVisible and Area_AddGridActor share a diagonal grid row. The tile origin cancels in comparisons.
struct FieldOrder {
    i32 row;
    u8 elevation;
    f32 diagonal;
    f32 height;
    bool sprite;
    usize index;
    auto operator<=>(const FieldOrder&) const = default;
};

FieldOrder GridOrder(sdk::Float3 pos, usize index, bool sprite, u8 bias = 0u) {
    constexpr f32 kHeightBuckets = 8.0f;
    constexpr u8 kSign = 0x80u;
    const auto row = static_cast<i32>(std::ceil(pos.x) + std::ceil(pos.z)) + std::bit_cast<::core::i8>(bias);
    const auto z = static_cast<i32>(std::floor(pos.y * kHeightBuckets));
    return {row, static_cast<u8>(static_cast<u32>(z) ^ kSign), pos.x + pos.z, pos.y, sprite, index};
}

bool IsPanel(const ProjectedAreaMesh& mesh) {
    return mesh.semi_transparent && mesh.panel_flags;
}

bool SharesPanelOrder(const ProjectedBillboardActor& actor, const ProjectedAreaMesh& panel) {
    // Actor_ReadValue follows an explicit mount first. Free actors use Area_FindOverlappingActor.
    if (actor.panel_index) return *actor.panel_index == panel.panel_index;
    constexpr u8 kIndependent = 0x10u;
    constexpr f32 kHeightRange = 768.0f / 256.0f;
    const auto p = panel.panel_anchor;
    const f32 range = 0.5f * std::bit_cast<::core::i8>(panel.panel_range);
    return !(panel.panel_flags & kIndependent) && std::abs(actor.position.x - p.x) <= range &&
           std::abs(actor.position.z - p.z) <= range && std::abs(actor.position.y - p.y) <= kHeightRange;
}

void SetActorLayer(ProjectedSceneFrame& frame, const ProjectedBillboardActor& actor, u32 layer) {
    for (auto& draw : std::span(frame.sprites).subspan(actor.first_sprite_index, actor.sprite_count))
        draw.layer = layer + draw.layer - kActorLayer;
}

} // namespace

void OrderFieldDraws(ProjectedSceneFrame& frame) {
    // World layers end at nine. Reserve one layer on either side of an actor for sprite extensions.
    constexpr u32 kDefaultLayer = 5u;
    if (!std::ranges::any_of(frame.area_meshes, IsPanel)) {
        for (const auto& actor : frame.billboard_actors) SetActorLayer(frame, actor, kDefaultLayer);
        return;
    }
    ::core::SmallVector<FieldOrder, sim_field::kRetailActorLimit> order;
    for (usize i = 0; i < frame.area_meshes.size(); ++i) {
        const auto& mesh = frame.area_meshes[i];
        if (IsPanel(mesh)) order.push_back(GridOrder(mesh.panel_anchor, i, false, mesh.sort_bias));
    }
    for (usize i = 0; i < frame.billboard_actors.size(); ++i) {
        const auto& actor = frame.billboard_actors[i];
        auto key = GridOrder(actor.position, i, true);
        for (const auto& panel : frame.area_meshes) {
            if (!IsPanel(panel) || !SharesPanelOrder(actor, panel)) continue;
            const auto parent = GridOrder(panel.panel_anchor, i, false, panel.sort_bias);
            key.row = parent.row;
            key.elevation = parent.elevation;
            break;
        }
        order.push_back(key);
    }
    std::ranges::sort(order);
    constexpr u32 kLastLayer = 8u;
    u32 layer = 2u;
    bool sprites = order.front().sprite;
    for (const auto& key : order) {
        if (key.sprite != sprites && layer < kLastLayer) ++layer;
        sprites = key.sprite;
        if (sprites)
            SetActorLayer(frame, frame.billboard_actors[key.index], layer);
        else
            frame.meshes[key.index].layer = layer;
    }
}

// Keep the immutable bake for snapshots and other frames. A single placement
// can span several textures, and one foliage draw can contain several placements.
bool SceneProjector::UpdateFieldModel(u32 area_id, const FieldModelPose& pose) {
    auto* area = m_attached.FindArea(area_id);
    if (!area || !area->terrain) return false;
    auto placement = [&](u32 id) { return std::ranges::lower_bound(area->placements, id, {}, &FieldModelPose::id); };
    auto target = placement(pose.id);
    if (target == area->placements.end() || target->id != pose.id || target->shape != pose.shape) return false;
    const auto& models = area->terrain->models;
    std::vector<std::pair<usize, ProjectedAreaMesh>> pending;
    for (usize i = 0; i < models.size(); ++i) {
        const auto& base = models[i].mesh;
        const auto& source = *base.fixed_geometry;
        const auto faces =
            std::span(source.model_faces).subspan(base.vertex_offset / kQuadSize, base.vertex_count / kQuadSize);
        if (!std::ranges::contains(faces, pose.id, &ProjectedMeshBuffers::ModelFace::owner)) continue;
        auto& mesh = pending.emplace_back(i, base).second;
        auto data = std::make_shared<ProjectedMeshBuffers>();
        data->vertices.reserve(base.vertex_count);
        data->indices.reserve(base.index_count);
        data->tangents.reserve(base.vertex_count);
        data->model_faces.reserve(faces.size());
        mesh.vertex_offset = mesh.index_offset = 0u;
        mesh.fixed_geometry = data;
        if (mesh.panel_flags || models[i].crystal_body) mesh.panel_anchor = pose.position;
        for (const auto& face : faces) {
            const auto& owner = face.owner == pose.id ? pose : *placement(face.owner);
            std::array<sdk::Float2, kQuadSize> uv{};
            const auto offset = base.vertex_offset + data->vertices.size();
            for (usize v = 0; v < uv.size(); ++v) uv[v] = source.vertices[offset + v].uv;
            AppendPanelFace(*data, mesh, owner, FieldTransform(owner), face.quad, uv);
        }
    }
    if (pending.empty()) return false;
    if (area->model_overrides.empty()) area->model_overrides.resize(models.size());
    *target = pose;
    for (auto& [i, mesh] : pending) area->model_overrides[i] = std::move(mesh);
    return true;
}

void CachedEmiAreaAsset::EmitTerrain(const SceneProjectionInput& input, const EnhancementPolicy& policy,
                                     ProjectedSceneFrame& out) const {
    const FieldConditions conditions(input, terrain->zones, out.arena);
    terrain->EmitEnvironment(conditions, out);
    const auto projection = TerrainProjection::ForPolicy(textures.front().height, policy);
    const auto [fixed, dynamic] = terrain->ResolveBatches(input, conditions, projection);
    const auto append = [&](const ProjectedAreaMesh& source, usize batch, usize texture = 0u) {
        if (!source.vertex_count) return;
        auto& mesh = out.area_meshes.emplace_back(source);
        constexpr u64 kTerrainDrawBase = 0x1000u;
        constexpr u64 kDrawsPerArea = 16u;
        constexpr u64 kModelDrawBase = 1ull << 40u;
        constexpr u64 kModelAreaStride = 1ull << 24u;
        mesh.draw_id = texture ? kModelDrawBase + area_id * kModelAreaStride + batch
                               : kTerrainDrawBase + area_id * kDrawsPerArea + batch;
        mesh.material = FieldMaterial(source, policy, input.anim_time_sec);
        mesh.material.albedo_tex_id = textures[texture].texture_id;
        mesh.clut_palette_id = textures[texture].clut_palette_id;
        mesh.source_emi_path = emi_path;
        mesh.asset_source = AssetDescriptorSource::RetailEmiArchive;
    };
    sim_world::WorldFlagStore flags{};
    const auto context = ModelContext(input, conditions, flags);
    const auto models = [&](bool semi) {
        for (usize j = 0; j < terrain->models.size(); ++j) {
            const auto& m = terrain->models[j];
            if (m.mesh.semi_transparent != semi || !ModelVisible(m.guard, context)) continue;
            const auto& mesh = !model_overrides.empty() && model_overrides[j] ? *model_overrides[j] : m.mesh;
            append(mesh, j, m.texture);
            if (m.crystal_body) {
                auto center = mesh.panel_anchor;
                center.y = std::midpoint(mesh.aabb_min.y, mesh.aabb_max.y);
                const f32 width = std::max(mesh.aabb_max.x - mesh.aabb_min.x, mesh.aabb_max.z - mesh.aabb_min.z);
                out.AppendPropLight(out.area_meshes.back().material, center, 0.5f * width);
            }
        }
    };
    for (usize i = 0; i < dynamic.size(); ++i) {
        if (i == kSemiBatch) models(false);
        // Preserve the original six fixed and six animated draw IDs and the crystal pair.
        if (i >= kSeaBatch) {
            constexpr u64 kWaterDrawBase = 1ull << 32u;
            const auto offset = kWaterDrawBase + 2u * (i - kSeaBatch);
            append((*fixed)[i], offset);
            append(dynamic[i], offset + 1u);
            continue;
        }
        append((*fixed)[i], i == kCrystalBatch ? 2u * kCrystalBatch : i);
        append(dynamic[i], i == kCrystalBatch ? 2u * kCrystalBatch + 1u : i + kCrystalBatch);
    }
    models(true);
}

namespace {

// Actor_RunAttach resolves a party panel before rotating the signed route point in the panel's local frame.
// Targets selected from the live entity pool require runtime state and have no static fallback.
Opt<u32> AttachToPanel(sim_field::FieldActorRecord& actor, assets::import::FieldRoutePoint point,
                       Span<const CachedEmiAreaAsset::SetupActor> setup, const sim_field::ScriptRuntimeContext& context,
                       const sim_field::FieldMapGrid& map) {
    constexpr u8 kEntityTarget = 0x80u;
    constexpr u8 kSlotMask = 0x3fu;
    const auto selector = static_cast<u8>(actor.args[0]);
    if (selector & kEntityTarget) return {};
    const auto panels = setup | std::views::reverse;
    const auto panel = std::ranges::find_if(panels, [&](const auto& entry) {
        return entry.actor.record_type == CachedEmiAreaAsset::kPartyPanel &&
               entry.actor.slot_index == (selector & kSlotMask) && ModelVisible(entry.guard, context);
    });
    if (panel == panels.end() || panel->actor.IsHidden()) return {};
    const auto& parent = panel->actor;
    constexpr i32 kMatrixUnit = 4096;
    constexpr i32 kUnitsPerCell = 128;
    constexpr i32 kFixedPerUnit = sim_field::kCoordOne / kUnitsPerCell;
    constexpr f32 kTurn = std::numbers::pi_v<f32> / 4.0f;
    const auto angle = static_cast<f32>(parent.direction - std::to_underlying(sim_field::Facing::Down)) * kTurn;
    const auto c = static_cast<i32>(std::lround(std::cos(angle) * kMatrixUnit));
    const auto s = static_cast<i32>(std::lround(std::sin(angle) * kMatrixUnit));
    // Geometry transformation floors each rotated coordinate before conversion to fixed-point cells.
    const auto delta = [](i32 value) {
        return static_cast<i32>(std::floor(static_cast<f64>(value) / kMatrixUnit)) * kFixedPerUnit;
    };
    actor.x_fixed = parent.x_fixed + delta(c * point.x - s * point.y);
    actor.y_fixed = parent.y_fixed + delta(s * point.x + c * point.y);
    const i32 height = map.SampleHeight(parent.x_fixed, parent.y_fixed, false) - 2 * point.z;
    if (!std::in_range<i16>(height)) return {};
    actor.SetPosZInt(static_cast<i16>(height));
    return parent.scene_record_id;
}

Opt<ActorVisualSnapshot> SetupPose(const CachedEmiAreaAsset& area, const CachedEmiAreaAsset::SetupActor& entry,
                                   u32 slot, const sim_field::ScriptRuntimeContext& context,
                                   const sim_field::FieldMapGrid& map) {
    auto actor = entry.actor;
    actor.slot_index = slot;
    Opt<u32> panel;
    if (actor.mode == CachedEmiAreaAsset::kAttachMode) {
        if (!entry.offset) return {};
        panel = AttachToPanel(actor, *entry.offset, area.setup, context, map);
        if (!panel) return {};
    }
    if (actor.x_fixed < 0 || actor.y_fixed < 0 || (!actor.x_fixed && !actor.y_fixed) ||
        !map.InBounds(actor.x_fixed / sim_field::kCoordOne, actor.y_fixed / sim_field::kCoordOne))
        return {};
    const auto ground = map.SampleHeight(actor.x_fixed, actor.y_fixed, false);
    if (!panel) actor.SetPosZInt(ground);
    auto pose = CaptureFieldActor(actor, area.area_id, ground);
    pose.panel_index = panel;
    if (!area.actors->FieldClip(area.emi_path, actor.scene_record_id, pose.anim_script_id)) return {};
    return pose;
}

} // namespace

std::vector<sim_field::FieldActorRecord> CachedEmiAreaAsset::EntryRoutes(const SceneProjectionInput& input) const {
    std::vector<sim_field::FieldActorRecord> result;
    if (setup.empty() || !input.field || !terrain) return result;
    sim_world::WorldFlagStore flags{};
    const auto context = ModelContext(input, FieldConditions(input, terrain->zones), flags);
    const auto& map = input.field->Map();
    for (usize index = 0u; index < setup.size(); ++index) {
        const auto& entry = setup[index];
        auto actor = entry.actor;
        if (entry.route.empty() || !ModelVisible(entry.guard, context) ||
            actor.move_mode >= sim_field::kRouteSpeedScaleCount || !sim_field::kRouteSpeedScale[actor.move_mode])
            continue;
        constexpr u8 kWaitVariable = 0xa1u;
        const bool waiting = actor.script_cursor && actor.script_cursor < entry.route.size() &&
                             entry.route[actor.script_cursor] == kWaitVariable;
        if (!waiting && !sim_field::ActorScriptVm::IsRouteWalk(entry.route.front())) continue;
        if (!SetupPose(*this, entry, 0u, context, map)) continue;
        actor.SetPosZInt(map.SampleHeight(actor.x_fixed, actor.y_fixed, false));
        actor.route = sim_field::FieldRoutePlayback{.setup_index = static_cast<u32>(index)};
        result.push_back(actor);
    }
    return result;
}

void CachedEmiAreaAsset::CaptureSetupActors(const SceneProjectionInput& input, SetupSnapshot& out) const {
    if (setup.empty() || !input.field || input.field->CurrentAreaId() != area_id) return;
    const auto& field = *input.field;
    // A fully populated simulation supersedes setup. Direct route playback owns only its original rows.
    const auto live = field.Actors().Values();
    if (std::ranges::any_of(live, [](const auto& a) { return !a.is_party_actor && !a.route; })) return;
    const auto& map = field.Map();
    sim_world::WorldFlagStore flags{};
    const auto context = ModelContext(input, FieldConditions(input, terrain->zones), flags);
    u32 slot = 0u;
    for (const auto& entry : setup) {
        if (entry.actor.record_type == kPartyPanel || !ModelVisible(entry.guard, context)) continue;
        // Hidden entities still occupy slots. Party panel definitions use their own indexed pool.
        const u32 index = slot++;
        constexpr u8 kFirstPartyRecord = 6u;
        if (entry.actor.record_type >= kFirstPartyRecord || entry.actor.IsHidden()) continue;
        if (std::ranges::any_of(live, [&](const auto& a) {
                return a.route && a.route->setup_index < setup.size() && &setup[a.route->setup_index] == &entry;
            }))
            continue;
        auto pose = SetupPose(*this, entry, index, context, map);
        if (!pose) continue;
        out.push_back(*pose);
    }
}

namespace {

// Two cells keep adjacent sprites apart in the diagonal field view and limit movement off narrow paths.
constexpr i32 kPreviewRadius = 2;

bool OccupiedPreviewCell(const CachedEmiAreaAsset& area, sim_field::ScriptRuntimeContext& context, i32 x, i32 y) {
    // Setup guards use the room at the candidate position, before the party enters the map.
    const auto* zone = area.terrain->zones.Zone({x, y});
    context.cell_type = zone ? static_cast<u8>(zone->room) : 0u;
    return std::ranges::any_of(area.setup, [&](const auto& entry) {
        const auto& actor = entry.actor;
        if (actor.IsHidden() || actor.mode == CachedEmiAreaAsset::kAttachMode) return false;
        constexpr i32 kCell = sim_field::kCoordOne;
        constexpr i32 kReach = kPreviewRadius * kCell;
        return std::abs(actor.x_fixed - x * kCell) <= kReach && std::abs(actor.y_fixed - y * kCell) <= kReach &&
               ModelVisible(entry.guard, context);
    });
}

} // namespace

sim_field::Offset2I32 SceneProjector::FindClearPreviewCell(const sim_field::FieldMapGrid& map,
                                                           sim_field::ScriptRuntimeContext context,
                                                           sim_field::Offset2I32 origin) const {
    const auto* area = AttachedArea(context.area_id);
    if (!area || !area->terrain) return origin;
    const auto clear = [&](i32 x, i32 y) {
        constexpr i32 kCell = sim_field::kCoordOne;
        return map.InBounds(x, y) && !map.IsCellBlocked(x, y) &&
               HasVisibleFieldTile(context.area_id, static_cast<u32>(x), static_cast<u32>(y)) &&
               !map.TestPlacementCellsBlocked(x * kCell, y * kCell, false);
    };
    const auto squared = [](i32 x, i32 y) { return x * x + y * y; };
    sim_field::Offset2I32 focus{map.Width() / 2, map.Height() / 2};
    i32 radius = kPreviewRadius;
    // A blocked camera anchor has no usable fallback. Search the whole field for its nearest clear footprint.
    if (map.IsCellBlocked(origin.x, origin.y)) {
        focus = origin;
        radius = map.Width() + map.Height();
    }
    auto best = origin;
    i32 nearest = std::numeric_limits<i32>::max();
    for (i32 y = std::max(0, origin.y - radius); y <= std::min(map.Height() - 1, origin.y + radius); ++y) {
        for (i32 x = std::max(0, origin.x - radius); x <= std::min(map.Width() - 1, origin.x + radius); ++x) {
            if (squared(x - origin.x, y - origin.y) > radius * radius) continue;
            const i32 distance = squared(x - focus.x, y - focus.y);
            if (distance >= nearest || !clear(x, y)) continue;
            const auto open = [&](auto step) { return clear(x + step.x, y + step.y); };
            if (!std::ranges::all_of(sim_field::kFacingCellSteps, open) || OccupiedPreviewCell(*area, context, x, y))
                continue;
            nearest = distance;
            best = {x, y};
        }
    }
    return best;
}

bool SceneProjector::HasVisibleFieldTile(u32 area_id, u32 x, u32 y) const noexcept {
    const auto* area = AttachedArea(area_id);
    if (!area || !area->terrain || x >= area->map_width || y >= area->map_height) return false;
    return area->terrain->visible[usize{y} * area->map_width + x] != 0u;
}

} // namespace bof3::view
