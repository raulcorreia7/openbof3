#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/field_routes.hpp>
#include <bof3/assets/import/field_tile_bake.hpp>
#include <bof3/data/boss_arenas.hpp>
#include <bof3/sim/battle/boss_ai_runner.hpp>
#include <bof3/view/scene_projector.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

namespace bof3::view {

u64 AttachedAssetCache::Key(u64 domain, StrView source, u64 index) noexcept {
    u64 h = ::core::kFnv1a64OffsetBasis ^ domain;
    h *= ::core::kFnv1a64Prime;
    if (!source.empty()) {
        h ^= ::core::Fnv1a64Str(source);
        h *= ::core::kFnv1a64Prime;
    }
    h ^= index;
    h *= ::core::kFnv1a64Prime;
    return h == 0u ? 1u : h;
}

namespace {
namespace field_bake = assets::import::field_bake;

inline constexpr u32 kTmdMagic = 0x00000041u;
inline constexpr u64 kEmiPaletteDomain = 0xE1C1u;
inline constexpr u64 kEmiTextureDomain = 0xE151u;
inline constexpr u32 kTimMagic = 0x00000010u;
inline constexpr u32 kMaxTmdObjects = 256u;
inline constexpr u32 kMaxTmdVertices = 65536u;
inline constexpr u32 kMaxTmdPrims = 65536u;
constexpr usize kTimMinBytes = 20u;
constexpr usize kRawTextureMinBytes = 8u;
constexpr usize kTmdHeaderBytes = 12u;
constexpr usize kTmdObjectBytes = 28u;
constexpr usize kTmdVectorBytes = 8u;
constexpr u64 kTmdObjectDomain = 0x70D0u;
constexpr u64 kTimPaletteDomain = 0x714Cu;
constexpr u64 kEmbeddedTimDomain = 0xE171u;
constexpr u64 kEmbeddedClutDomain = 0xE172u;

[[nodiscard]] u32 PsxBgr555ToRgba8888(u16 bgr555) noexcept {
    if (bgr555 == 0u) return 0u;
    constexpr u32 kMask = 31u;
    constexpr u32 kGreenShift = 5u;
    constexpr u32 kBlueShift = 10u;
    constexpr u32 kOpaque = 0xFF000000u;
    constexpr u32 kByteBits = 8u;
    const auto channel = [word = u32{bgr555}](u32 shift) {
        return ((word >> shift) & kMask) * std::numeric_limits<u8>::max() / kMask;
    };
    return channel(0) | (channel(kGreenShift) << kByteBits) | (channel(kBlueShift) << (2 * kByteBits)) | kOpaque;
}

void DecodeIndexed4(const assets::formats::WordGrid& image, ProjectedTextureAtlas& tex) {
    constexpr u32 kIndexBits = 4;
    constexpr u32 kPixelsPerWord = 16 / kIndexBits;
    constexpr u32 kMask = (1u << kIndexBits) - 1u;
    tex.tim_bpp = kIndexBits;
    tex.format = sdk::kTextureFormatR8Indexed16;
    tex.width = u32{image.width} * kPixelsPerWord;
    tex.height = image.height;
    tex.pixels.reserve(image.words.size() * kPixelsPerWord);
    for (u16 word : image.words) {
        for (u32 shift = 0u; shift < kIndexBits * kPixelsPerWord; shift += kIndexBits)
            tex.pixels.push_back(static_cast<byte>((u32{word} >> shift) & kMask));
    }
}

[[nodiscard]] bool DecodeTimPayload(u64 texture_id, u64 palette_id, u32 area_id, StrView source_path,
                                    Span<const ::core::byte> tim_bytes, ProjectedTextureAtlas& out_tex,
                                    Opt<ProjectedClutAtlas>& out_clut) {
    constexpr u8 kIndexed8 = 8;
    constexpr u8 kDirect24 = 24;
    constexpr u8 kDirect15 = 15;
    if (tim_bytes.size() < kTimMinBytes) return false;
    try {
        const auto tim = bof3::assets::formats::DecodeTim(tim_bytes);
        if (tim.clut) {
            ProjectedClutAtlas clut{};
            clut.palette_id =
                palette_id != 0u ? palette_id : AttachedAssetCache::Key(kTimPaletteDomain, source_path, texture_id);
            clut.area_id = area_id;
            clut.colors_per_row = tim.clut->width;
            clut.row_count = tim.clut->height;
            clut.source = AssetDescriptorSource::RetailTimBinary;
            clut.source_emi_path = Str{source_path};
            clut.rgba8888.reserve(tim.clut->words.size());
            for (u16 word : tim.clut->words) clut.rgba8888.push_back(PsxBgr555ToRgba8888(word));
            out_clut = std::move(clut);
        }

        out_tex = ProjectedTextureAtlas{};
        out_tex.texture_id = texture_id;
        out_tex.revision = ::core::Fnv1a64(tim_bytes);
        out_tex.clut_palette_id = out_clut.has_value() ? out_clut->palette_id : palette_id;
        out_tex.area_id = area_id;
        out_tex.nearest = true;
        out_tex.source = AssetDescriptorSource::RetailTimBinary;
        out_tex.source_emi_path = Str{source_path};

        out_tex.height = tim.image.height;
        if (tim.mode == bof3::assets::formats::TimMode::Indexed4) {
            DecodeIndexed4(tim.image, out_tex);
        } else if (tim.mode == bof3::assets::formats::TimMode::Indexed8) {
            out_tex.tim_bpp = kIndexed8;
            out_tex.format = sdk::kTextureFormatR8Indexed;
            out_tex.width = static_cast<u32>(tim.image.width) * 2u;
            out_tex.pixels.reserve(tim.image.words.size() * 2u);
            for (u16 word : tim.image.words) {
                out_tex.pixels.push_back(static_cast<byte>(static_cast<u8>(word)));
                out_tex.pixels.push_back(static_cast<byte>(u32{word} >> kIndexed8));
            }
        } else if (tim.mode == bof3::assets::formats::TimMode::Direct24) {
            out_tex.tim_bpp = kDirect24;
            out_tex.format = sdk::kTextureFormatRGBA8;
            out_tex.width = Direct24Width(tim.image);
            out_tex.pixels.resize(usize{out_tex.width} * out_tex.height * sizeof(u32));
            return DecodeDirect24Rgba(tim.image, out_tex.pixels);
        } else {
            out_tex.tim_bpp = kDirect15;
            out_tex.format = sdk::kTextureFormatRGBA8;
            out_tex.width = tim.image.width;
            out_tex.pixels.resize(tim.image.words.size() * sizeof(u32));
            for (usize i = 0u; i < tim.image.words.size(); ++i) {
                const u32 px = PsxBgr555ToRgba8888(tim.image.words[i]);
                std::memcpy(out_tex.pixels.data() + i * sizeof(px), &px, sizeof(px));
            }
        }
        return !out_tex.pixels.empty();
    } catch (const std::exception&) {
        return false;
    }
}

[[nodiscard]] sdk::Float3 TmdNormal(Vec3 v) noexcept {
    constexpr f32 kMinLengthSq = 1e-10f;
    const auto n = ::core::math::SafeNormalize(v, Vec3{0, 1, 0}, kMinLengthSq);
    return {n.x, n.y, n.z};
}

void AppendTmdPolygon(Span<const sdk::Float3> verts, Span<const sdk::Float3> norms, Span<const ::core::byte> prim_body,
                      u8 mode, CachedTmdMesh& mesh) {
    constexpr u8 kTypeMask = 0xE0u;
    constexpr u8 kPolygon = 0x20u;
    constexpr usize kMinBodyBytes = 8u;
    constexpr sdk::ColorRGBA kNeutral{0.72f, 0.72f, 0.72f, 1.0f};
    if ((mode & kTypeMask) != kPolygon || prim_body.size() < kMinBodyBytes) return;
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

    const auto point = [&](usize i) { return Vec3{pos[i].x, pos[i].y, pos[i].z}; };
    const auto n_out =
        !norms.empty() ? norms.front() : TmdNormal(::core::math::Cross(point(1) - point(0), point(2) - point(0)));
    const std::array<sdk::Float2, 4u> uvs{{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};
    PbrVertexTangent tbn{};
    SceneProjector::ComputeOrthonormalTbn(pos[0u], pos[1u], pos[2u], uvs[0u], uvs[1u], uvs[2u], n_out, tbn);

    const u32 base_v = static_cast<u32>(mesh.vertices.size());
    for (u32 k = 0u; k < vcount; ++k) {
        mesh.vertices.push_back(sdk::MeshVertex{
            .position = pos[k],
            .uv = uvs[k],
            .color = kNeutral,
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
        mesh.indices.push_back(base_v + kQuadSize - 1u);
    }
}

[[nodiscard]] bool DecodeTmdObject(u32 area_id, StrView source_path, Span<const ::core::byte> bytes, usize base,
                                   u32 obj_idx, std::vector<CachedTmdMesh>& out_meshes) {
    const usize entry_off = kTmdHeaderBytes + static_cast<usize>(obj_idx) * kTmdObjectBytes;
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
    if (v_start + static_cast<usize>(n_vert) * kTmdVectorBytes > bytes.size() || p_start >= bytes.size()) return false;
    if (n_norm > 0u && n_start + static_cast<usize>(n_norm) * kTmdVectorBytes > bytes.size()) return false;

    const f32 unit_scale = std::ldexp(1.0f / 256.0f, std::clamp(scale, -8, 8));
    std::vector<sdk::Float3> verts(n_vert);
    for (u32 i = 0u; i < n_vert; ++i) {
        const usize off = v_start + static_cast<usize>(i) * kTmdVectorBytes;
        const i16 vx = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 0u));
        const i16 vy = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 2u));
        const i16 vz = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 4u));
        verts[i] = {
            static_cast<f32>(vx) * unit_scale,
            -static_cast<f32>(vy) * unit_scale,
            static_cast<f32>(vz) * unit_scale,
        };
    }

    std::vector<sdk::Float3> norms(n_norm);
    for (u32 i = 0u; i < n_norm; ++i) {
        const usize off = n_start + static_cast<usize>(i) * kTmdVectorBytes;
        const i16 nx = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 0u));
        const i16 ny = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 2u));
        const i16 nz = static_cast<i16>(::core::LoadLe<u16>(bytes.data() + off + 4u));
        constexpr f32 kNormalUnit = 4096.0f;
        norms[i] = TmdNormal({static_cast<f32>(nx) / kNormalUnit, -static_cast<f32>(ny) / kNormalUnit,
                              static_cast<f32>(nz) / kNormalUnit});
    }

    CachedTmdMesh mesh{};
    mesh.area_id = area_id;
    mesh.mesh_id = AttachedAssetCache::Key(kTmdObjectDomain, source_path, obj_idx);
    mesh.source_path = Str{source_path};
    constexpr f32 kLimit = std::numeric_limits<f32>::max();
    mesh.aabb_min = {kLimit, kLimit, kLimit};
    mesh.aabb_max = {-kLimit, -kLimit, -kLimit};

    usize cursor = p_start;
    for (u32 p = 0u; p < n_prim; ++p) {
        if (cursor + sizeof(u32) > bytes.size()) return false;
        const u8 ilen = static_cast<u8>(bytes[cursor + 1u]);
        const u8 mode = static_cast<u8>(bytes[cursor + 3u]);
        cursor += sizeof(u32);
        const usize body_bytes = static_cast<usize>(ilen) * sizeof(u32);
        if (cursor + body_bytes > bytes.size()) return false;
        AppendTmdPolygon(verts, norms, bytes.subspan(cursor, body_bytes), mode, mesh);
        cursor += body_bytes;
    }
    if (!mesh.vertices.empty()) out_meshes.push_back(std::move(mesh));
    return true;
}

[[nodiscard]] bool ParsePsxTmdPayload(u32 area_id, StrView source_path, Span<const ::core::byte> bytes,
                                      std::vector<CachedTmdMesh>& out_meshes) {
    if (bytes.size() < kTmdHeaderBytes) return false;
    const u32 id = ::core::LoadLe<u32>(bytes.data());
    const u32 flags = ::core::LoadLe<u32>(bytes.data() + 4u);
    const u32 nobj = ::core::LoadLe<u32>(bytes.data() + 8u);
    if (id != kTmdMagic || nobj == 0u || nobj > kMaxTmdObjects) return false;
    if (kTmdHeaderBytes + static_cast<usize>(nobj) * kTmdObjectBytes > bytes.size()) return false;
    const usize base = (flags & 1u) != 0u ? 0u : kTmdHeaderBytes;

    for (u32 obj = 0u; obj < nobj; ++obj) {
        if (!DecodeTmdObject(area_id, source_path, bytes, base, obj, out_meshes)) return false;
    }
    return !out_meshes.empty();
}

void AppendEmiPalette(CachedEmiAreaAsset& asset, u32 address, Span<const u16> colors, u16 row_width) {
    auto& clut = asset.cluts.emplace_back();
    clut.palette_id = AttachedAssetCache::Key(kEmiPaletteDomain, asset.emi_path, address);
    clut.area_id = asset.area_id;
    clut.colors_per_row = row_width;
    clut.row_count = static_cast<u16>(std::max<usize>(1u, colors.size() / row_width));
    clut.source = AssetDescriptorSource::RetailEmiArchive;
    clut.source_emi_path = asset.emi_path;
    clut.rgba8888.reserve(colors.size());
    for (u16 color : colors) clut.rgba8888.push_back(PsxBgr555ToRgba8888(color));
}

void StartSetupRoute(sim_field::FieldActorRecord& actor, Span<const u8> route) {
    // Run only an immediate animation selection. Later movement and event waits require the live simulation.
    constexpr u8 kRouteMode = 4u;
    constexpr u8 kRunScript = 0x0eu;
    constexpr u8 kStartPc = 1u << 1u;
    constexpr usize kFlags = 3u;
    if (actor.mode != kRouteMode && actor.mode != CachedEmiAreaAsset::kAttachMode) return;
    if (route.size() <= kFlags || route.front() != kRunScript) return;
    const usize length = sim_field::ActorScriptVm::OpcodeLength(kRunScript) + ((route[kFlags] & kStartPc) ? 1u : 0u);
    if (route.size() < length) return;
    sim_field::ScriptRuntimeContext context{};
    (void)sim_field::ActorScriptVm::Step(actor, route.first(length), context);
}

constexpr u8 kBattleEntry = 7u;

void IngestFieldActors(const assets::formats::EmiArchive& archive, ByteSpan executable, CachedEmiAreaAsset& asset) {
    if (!asset.actors) return;
    // Decode each guarded spawn once with a private pool. Blocker writes must never reach the live field map.
    sim_field::ActorPool pool;
    sim_field::ScriptRuntimeContext context{.actors = &pool};
    for (auto& row : assets::import::FieldSetupRows(archive, executable, asset.area_id)) {
        pool.Clear();
        if (sim_field::AreaSetupVm::ExecuteStream(row.record, context).actors_spawned != 1u) continue;
        auto actor = pool.Values().front();
        constexpr usize kPartySlot = 11u;
        constexpr usize kBattleSlot = 16u;
        if (actor.record_type == CachedEmiAreaAsset::kPartyPanel) actor.slot_index = row.record[kPartySlot];
        if (actor.record_type == kBattleEntry && row.record.size() > kBattleSlot)
            actor.slot_index = row.record[kBattleSlot];
        constexpr u8 kMirror = 1u << 4u;
        if (actor.option_flags & sim_field::kActorOptRouteLocked) actor.mirror = (actor.option_flags & kMirror) != 0u;
        StartSetupRoute(actor, row.route);
        auto& entry = asset.setup.emplace_back(actor, std::move(row.guard), row.offset);
        // Only free-paced route actors can advance without a party step signal.
        constexpr u8 kRouteMode = 4u;
        if (actor.mode == kRouteMode && actor.step == 0u && !actor.IsHidden())
            entry.route.assign(row.route.begin(), row.route.end());
    }
}

// Preview lanes fall between the simulation's half-cell samples. Ground the feet on
// the same TR to BL triangles as AppendFieldQuad.
[[nodiscard]] Opt<f32> ArenaGround(const FieldMap& map, f32 x, f32 z) {
    const f32 u = x + 0.5f;
    const f32 v = z + 0.5f;
    if (u < 0 || v < 0 || u >= static_cast<f32>(map.width) || v >= static_cast<f32>(map.height)) return {};
    const auto col = static_cast<u32>(u);
    const auto row = static_cast<u32>(v);
    const usize index = usize{row} * map.width + col;
    constexpr u32 kRgbMask = 0x00ffffffu;
    if (!map.grid[index] || !(map.colors[index] & kRgbMask)) return {};
    if (std::ranges::any_of(map.cell_patches, [&](const auto& p) { return p.x == col && p.y == row; })) return {};
    const auto [tl, tr, bl, br] = map.corner_heights[index];
    const auto [low, high] = std::ranges::minmax(map.corner_heights[index]);
    if ((high - low) * kProjectionHeightScale >= sim_field::kSteepSlopeThreshold * kFieldHeightScale) return {};
    const f32 dx = u - static_cast<f32>(col);
    const f32 dz = v - static_cast<f32>(row);
    const f32 y =
        dx + dz <= 1.0f ? tl + dx * (tr - tl) + dz * (bl - tl) : br + (1.0f - dx) * (bl - br) + (1.0f - dz) * (tr - br);
    return y * kProjectionHeightScale;
}

// Game_PlaceParty applies g_PartyAnchorOffsets[0] when entering a field through the sandbox.
constexpr f32 kEntryOffsetZ = -0.5f;

[[nodiscard]] Opt<sdk::Float3> BattleSpawn(const FieldMap& map, const CachedEmiAreaAsset& asset, usize index,
                                           const data::BossHomeArea& home, data::BossStage stage) {
    // Actor_SpawnBattleEntry uses the formation slot, not the local enemy index.
    for (const auto& entry : asset.setup) {
        const auto& actor = entry.actor;
        if (actor.record_type != kBattleEntry || actor.slot_index != index) continue;
        const auto dx = actor.x_fixed / sim_field::kCoordOne - (home.x + stage.dx);
        const auto dz = actor.y_fixed / sim_field::kCoordOne - (home.z - 1 + stage.dz);
        const bool offstage = std::abs(dx) + std::abs(dz) > data::BossStage::kMaxRadius;
        const auto axis = [offstage](i32 fixed, f32 leader, i32 step) {
            if (!offstage) return static_cast<f32>(fixed) / sim_field::kCoordOne;
            // Each stage advances two cells along a cardinal axis.
            const i32 direction = step / 2;
            return leader + static_cast<f32>(direction * data::BossStage::kAnchorDistance);
        };
        const f32 x = axis(actor.x_fixed, home.x, stage.dx);
        const f32 z = axis(actor.y_fixed, home.z + kEntryOffsetZ, stage.dz);
        if (const auto ground = ArenaGround(map, x, z)) return sdk::Float3{x, *ground, z};
    }
    return {};
}

[[nodiscard]] Opt<BattleArena> PreviewArena(const FieldMap& map, const data::BossHomeArea& home) {
    const f32 x = static_cast<f32>(home.encounter_x_fixed) / sim_field::kCoordOne;
    const f32 z = static_cast<f32>(home.encounter_y_fixed) / sim_field::kCoordOne;
    constexpr auto kParty = BattleLane(true, 0u);
    constexpr auto kFoe = BattleLane(false, 1u);
    const auto center = ArenaGround(map, x, z);
    const auto left = ArenaGround(map, x + kParty.x, z + kParty.z);
    const auto right = ArenaGround(map, x + kFoe.x, z + kFoe.z);
    if (!center || !left || !right) return {};
    const auto [low, high] = std::minmax({*center, *left, *right});
    if (high - low >= sim_field::kSteepSlopeThreshold * kFieldHeightScale) return {};
    const bool scripted = !home.preserve_camera && home.camera_x_fixed && home.camera_y_fixed;
    const f32 target_x = scripted ? static_cast<f32>(home.camera_x_fixed) / sim_field::kCoordOne : home.x;
    const f32 target_z =
        scripted ? static_cast<f32>(home.camera_y_fixed) / sim_field::kCoordOne : home.z + kEntryOffsetZ;
    const sdk::Float3 target{target_x, ArenaGround(map, target_x, target_z).value_or(*center), target_z};
    return BattleArena{home.encounter_id, 0u, {x, *center, z}, *left, *right, target};
}

// Read the envelope once for the full idle and attack cycle so the
// camera stays still across wing beats, lunges and script changes.
sdk::Float2 WingExtent(const CachedEmiAreaAsset& area, usize slot) {
    const auto& binding = area.enemies.at(slot);
    if (!area.actors || !binding || binding->actor != assets::import::AreaSprites::kGuardianActor) return {};
    sdk::Float2 extent{};
    const auto include = [&](u16 action) {
        if (const auto* clip = area.actors->BattleSprite(area.emi_path, binding->actor, action)) {
            extent.x = std::max(extent.x, static_cast<f32>(clip->origin_x));
            extent.y = std::max(extent.y, static_cast<f32>(clip->origin_y));
        }
    };
    include(binding->ready);
    if (binding->can_attack) include(assets::import::EnemySpriteBinding::kAttack);
    return extent;
}

void IngestBattleAssets(const assets::formats::EmiArchive& archive, ::core::ByteSpan executable, const FieldMap& map,
                        CachedEmiAreaAsset& asset) {
    const auto bytes = FindEntry(archive, assets::formats::kUsaAddresses.encounters);
    if (bytes.empty()) return;
    try {
        const auto block = assets::formats::ParseEncounters(bytes);
        if (asset.actors)
            asset.enemies = assets::import::ResolveEnemySprites(block, archive, executable, asset.area_id);
        for (const auto& home : data::kBossHomeAreas) {
            if (home.area_id != asset.area_id) continue;
            auto arena = PreviewArena(map, home);
            if (!arena) continue;
            // Sample 9 is a scripted spell arena outside the boss roster (s_BattleEncounters[47]).
            constexpr u16 kSampleNine = 47u;
            constexpr u8 kSampleGroup = 7u;
            constexpr u8 kSampleDirection = 2u;
            const auto* boss = sim_battle::FindAuthenticBoss(home.encounter_id);
            if (!boss && home.encounter_id != kSampleNine) continue;
            const auto group = boss ? boss->enemy_group : kSampleGroup;
            const auto stage = data::kBossStages[boss ? boss->scroll_dir : kSampleDirection];
            if (group >= block.encounters.size()) continue;
            const auto& formation = block.encounters[group].enemies;
            for (usize index = 0u; index < formation.size(); ++index) {
                const auto slot = formation[index];
                if (slot >= block.enemies.size() || !block.enemies[slot].hp) continue;
                arena->enemy = block.enemies[slot].id;
                arena->enemy_spawn = BattleSpawn(map, asset, index, home, stage);
                arena->wing_extent = WingExtent(asset, slot);
                asset.arenas.push_back(*arena);
            }
        }
    } catch (const std::runtime_error&) {
        // A malformed optional formation must not hide a playable field.
        return;
    }
}

void IngestFieldTerrain(const assets::formats::EmiArchive& archive, ByteSpan executable, CachedEmiAreaAsset& asset,
                        const FieldPreviewEdits& edits) {
    FieldMap map{};
    field_bake::FieldSources sources;
    const auto upload = field_bake::DecodeTerrain(archive, executable, map, &sources.tiles);
    asset.travel = assets::import::DecodeTravel(archive, executable, asset.area_id, map);
    field_bake::DecodeFieldModels(archive, executable, asset.area_id, upload, map, sources.panels);
    for (const auto& cell : edits.heights) {
        if (cell.x >= map.width || cell.z >= map.height) throw std::runtime_error("field cell outside area");
        auto& heights = map.corner_heights.at(cell.z * map.width + cell.x);
        for (usize i = 0u; i < heights.size(); ++i)
            heights[i] = cell.corners[i] * kFieldCornerStep / kProjectionHeightScale;
        for (auto& patch : map.cell_patches) {
            if (patch.x != cell.x || patch.y != cell.z) continue;
            if (patch.has_corners) patch.corners = heights;
            if (patch.false_has_corners) patch.false_corners = heights;
        }
    }
    asset.map_width = map.width;
    asset.map_height = map.height;
    asset.tile_count = static_cast<u32>(map.grid.size());
    asset.cell_count = map.decoded_cell_count;

    AppendEmiPalette(asset, field_bake::kFieldPalette, upload.palette, field_bake::internal::kPaletteRowColors);
    auto& atlas = asset.textures.emplace_back();
    atlas.texture_id = AttachedAssetCache::Key(kEmiTextureDomain, asset.emi_path, field_bake::kFieldUpload);
    atlas.revision = ::core::Fnv1a64(ByteSpan{map.atlas});
    atlas.clut_palette_id = asset.cluts.front().palette_id;
    atlas.area_id = asset.area_id;
    atlas.width = map.atlas_width;
    atlas.height = map.atlas_height;
    atlas.tim_bpp = 0u;
    atlas.source = AssetDescriptorSource::RetailEmiArchive;
    atlas.source_emi_path = asset.emi_path;
    atlas.shared_pixels = std::make_shared<const std::vector<byte>>(std::move(map.atlas));
    IngestFieldActors(archive, executable, asset);
    IngestBattleAssets(archive, executable, map, asset);
    asset.BakeTerrain(std::move(map), sources, edits);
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
        return; // Optional entry. Keep the remaining archive attachments.
    }
}

void IngestEmiPaletteEntry(const assets::formats::EmiEntry& entry, CachedEmiAreaAsset& asset) {
    try {
        const auto pal = assets::formats::ParsePalette(entry.ram_ptr, entry.payload);
        if (!pal.colors.empty())
            AppendEmiPalette(asset, entry.ram_ptr, pal.colors, field_bake::internal::kPaletteStripColors);
    } catch (const std::exception&) {
        return; // Optional entry. Keep the remaining archive attachments.
    }
}

void IngestEmiRawTextureEntry(const bof3::assets::formats::EmiEntry& entry, usize idx, CachedEmiAreaAsset& asset) {
    try {
        const auto tex_data = bof3::assets::formats::ParseTexture(entry.ram_ptr, entry.payload);
        ProjectedTextureAtlas tex{};
        tex.texture_id =
            AttachedAssetCache::Key(kEmiTextureDomain, asset.emi_path, entry.ram_ptr + static_cast<u32>(idx));
        tex.revision = ::core::Fnv1a64(::core::ByteSpan{entry.payload});
        tex.clut_palette_id = asset.cluts.empty() ? 0u : asset.cluts.front().palette_id;
        tex.area_id = asset.area_id;
        DecodeIndexed4(tex_data.image, tex);
        tex.nearest = true;
        tex.source = AssetDescriptorSource::RetailEmiArchive;
        tex.source_emi_path = asset.emi_path;
        if (tex.width > 0u && tex.height > 0u && !tex.pixels.empty()) asset.textures.push_back(std::move(tex));
    } catch (const std::exception&) {
        return; // Optional entry. Keep the remaining archive attachments.
    }
}

void IngestEmiMedia(const assets::formats::EmiEntry& entry, usize idx, CachedEmiAreaAsset& asset) {
    if (entry.payload.size() >= kTimMinBytes && ::core::LoadLe<u32>(entry.payload.data()) == kTimMagic) {
        ProjectedTextureAtlas tex{};
        Opt<ProjectedClutAtlas> clut{};
        if (DecodeTimPayload(AttachedAssetCache::Key(kEmbeddedTimDomain, asset.emi_path, idx),
                             AttachedAssetCache::Key(kEmbeddedClutDomain, asset.emi_path, idx), asset.area_id,
                             asset.emi_path, entry.payload, tex, clut)) {
            tex.source = AssetDescriptorSource::RetailEmiArchive;
            asset.textures.push_back(std::move(tex));
            if (clut.has_value()) {
                clut->source = AssetDescriptorSource::RetailEmiArchive;
                asset.cluts.push_back(std::move(*clut));
            }
        }
    } else if (entry.payload.size() >= kTmdHeaderBytes && ::core::LoadLe<u32>(entry.payload.data()) == kTmdMagic) {
        // Each embedded TMD restarts its object numbering at zero.
        (void)ParsePsxTmdPayload(asset.area_id, std::format("{}#{}", asset.emi_path, idx), entry.payload,
                                 asset.tmd_meshes);
    } else if (entry.file_type == 1u && entry.payload.size() >= kRawTextureMinBytes) {
        IngestEmiRawTextureEntry(entry, idx, asset);
    }
}

void IngestEmiEntry(const bof3::assets::formats::EmiEntry& entry, usize idx, CachedEmiAreaAsset& asset) {
    if (entry.payload.empty() || entry.ram_ptr == field_bake::kFieldUpload) return;
    const auto& addrs = bof3::assets::formats::kUsaAddresses;
    if (entry.file_type == 0u && entry.ram_ptr == addrs.map) {
        if (!asset.terrain) IngestEmiMapEntry(entry, asset);
    } else if (entry.file_type == 0u && entry.ram_ptr >= addrs.palettes.begin &&
               entry.ram_ptr <= addrs.palettes.last_start) {
        if (!asset.terrain || entry.ram_ptr != field_bake::kFieldPalette) IngestEmiPaletteEntry(entry, asset);
    } else {
        IngestEmiMedia(entry, idx, asset);
    }
}

// Only the two modern preview lanes have verified support. Keep other formations in local space.
[[nodiscard]] const data::EnemyPrototype* PreviewEnemy(const SceneProjectionInput& input, u32 area_id) noexcept {
    if (!input.catalog || !input.battle || !input.curr_snapshot) return nullptr;
    const auto& battle = *input.battle;
    if (battle.area_id != area_id || battle.combatants.size() != 2u || input.curr_snapshot->actors.size() != 2u)
        return nullptr;
    const auto& party = battle.combatants.front();
    const auto& foe = battle.combatants.back();
    if (!party.IsPlayer() || party.slot != 0u || foe.IsPlayer() || foe.slot != 1u) return nullptr;
    return input.catalog->Enemies().Find(foe.prototype_id);
}

} // namespace

const assets::import::FieldSpriteClip* CachedEmiAreaAsset::EnemyClip(u32 enemy_id, EnemyPose pose) const {
    if (!actors) return nullptr;
    for (const auto& binding : enemies) {
        if (!binding || binding->enemy != enemy_id) continue;
        const auto resolve = [&](u16 slot) {
            return pose.complete_wings ? actors->BattleSprite(emi_path, binding->actor, slot)
                                       : actors->FieldClip(emi_path, binding->actor, slot);
        };
        if (pose.slot == assets::import::EnemySpriteBinding::kAttack && binding->can_attack) {
            if (const auto* attack = resolve(pose.slot)) return attack;
        }
        return resolve(binding->ready);
    }
    return nullptr;
}

Opt<BattleArena> CachedEmiAreaAsset::FindArena(const SceneProjectionInput& input) const noexcept {
    if (arenas.empty()) return {};
    const auto* unit = PreviewEnemy(input, area_id);
    if (!unit || unit->area_path != emi_path) return {};
    const auto encounter = input.battle->encounter_id;
    Opt<BattleArena> match;
    for (const auto& arena : arenas) {
        if (arena.enemy != unit->retail_index || (encounter && arena.encounter != encounter)) continue;
        if (match && match->encounter != arena.encounter) return {};
        match = arena;
        if (input.preview_camera.reframe) match->enemy_spawn.reset();
    }
    return match;
}

const CachedEmiAreaAsset* SceneProjector::AttachedArea(u32 area_id) const noexcept {
    return m_attached.FindArea(area_id);
}

Opt<assets::import::ScrollRamp> SceneProjector::EntryScroll(u32 area_id) const noexcept {
    if (const auto* area = AttachedArea(area_id)) return area->scroll;
    return std::nullopt;
}

Opt<sim_field::FieldActorRecord> SceneProjector::OpeningActor(::core::ByteSpan route, u32 character,
                                                              sim_field::Facing facing) const {
    // The opening preview stops at the first event wait. Accept only the immediate position, pose and height.
    constexpr u8 kSetPosition = 0x0du;
    constexpr u8 kRunScript = 0x0eu;
    constexpr u8 kMoveZ = 0xf4u;
    constexpr u8 kWaitVariable = 0xa1u;
    constexpr usize kPose = 5u;
    constexpr usize kHeight = 9u;
    constexpr usize kWait = 13u;
    if (route.size() <= kWait || route.front() != byte{kSetPosition} || route[kPose] != byte{kRunScript} ||
        route[kHeight - 1u] != byte{} || route[kHeight] != byte{kMoveZ} || route[kWait] != byte{kWaitVariable})
        return std::nullopt;
    sim_field::FieldActorRecord actor{};
    actor.is_party_actor = true;
    actor.character_id = character;
    actor.direction = std::to_underlying(facing);
    sim_field::ScriptRuntimeContext ctx{};
    std::array<u8, kWait> setup{};
    std::memcpy(setup.data(), route.data(), setup.size());
    (void)sim_field::ActorScriptVm::Step(actor, setup, ctx);
    if (actor.script_cursor != kWait || actor.timer != 1u || !m_attached.party.Find(character, actor.anim_script_id))
        return std::nullopt;
    actor.SetPosZInt(static_cast<i16>(actor.vel_z));
    actor.vel_z = 0;
    actor.timer = 0u;
    actor.interaction_flags &= static_cast<u8>(~sim_field::kInteractionCursorMoving);
    return actor;
}

bool SceneProjector::AttachAreaEmiBytes(u32 area_id, StrView emi_path, ::core::ByteSpan emi_bytes) {
    return AttachFieldArea(area_id, {emi_path, emi_bytes, {}});
}

bool SceneProjector::AttachFieldArea(u32 area_id, FieldAreaSource source, const FieldPreviewEdits& edits) {
    const auto& [emi_path, emi_bytes, executable] = source;
    if (emi_bytes.size() < bof3::assets::formats::kEmiHeaderSize) return false;
    try {
        const auto emi = bof3::assets::formats::ParseEmi(emi_bytes);
        CachedEmiAreaAsset asset{};
        asset.area_id = area_id;
        if (!executable.empty() && std::in_range<u16>(area_id))
            asset.scroll = assets::import::CameraScrollRamp(emi_bytes, executable, static_cast<u16>(area_id), 0u);
        asset.actors = assets::import::AreaSprites::TryLoad(emi);
        asset.emi_path = Str{emi_path};
        if (!executable.empty() || !FindEntry(emi, field_bake::kFieldUpload, field_bake::kFieldTextureType).empty()) {
            IngestFieldTerrain(emi, executable, asset, edits);
        }
        for (usize idx = 0u; idx < emi.entries.size(); ++idx) {
            IngestEmiEntry(emi.entries[idx], idx, asset);
        }
        if (asset.tiles.empty() && asset.cluts.empty() && asset.textures.empty() && asset.tmd_meshes.empty()) {
            return false;
        }
        if (auto* existing = m_attached.FindArea(area_id))
            *existing = std::move(asset);
        else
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
    return AttachedArea(area_id) != nullptr;
}

namespace {
template <typename T, typename ResetFn>
T& AcquireRecycled(std::vector<T>& active, std::vector<T>& pool, ResetFn&& reset) {
    if (pool.empty()) return active.emplace_back();
    auto& dst = active.emplace_back(std::move(pool.back()));
    pool.pop_back();
    reset(dst);
    return dst;
}
} // namespace

ProjectedAreaMesh& ProjectedSceneFrame::EmplaceAreaMesh() {
    return AcquireRecycled(area_meshes, m_recycled_area_meshes, [](ProjectedAreaMesh& dst) {
        auto path = std::move(dst.source_emi_path);
        path.clear();
        dst = {};
        dst.source_emi_path = std::move(path);
    });
}

ProjectedBillboardActor& ProjectedSceneFrame::EmplaceBillboardActor() {
    return AcquireRecycled(billboard_actors, m_recycled_billboards, [](ProjectedBillboardActor& dst) {
        auto src = std::move(dst.sprite_source_id);
        src.clear();
        dst = {};
        dst.sprite_source_id = std::move(src);
    });
}

ProjectedTextureAtlas& ProjectedSceneFrame::EmplaceTexture() {
    return AcquireRecycled(textures, m_recycled_textures, [](ProjectedTextureAtlas& dst) {
        auto path = std::move(dst.source_emi_path);
        auto px = std::move(dst.pixels);
        path.clear();
        px.clear();
        dst = {};
        dst.source_emi_path = std::move(path);
        dst.pixels = std::move(px);
    });
}

ProjectedClutAtlas& ProjectedSceneFrame::EmplaceClut() {
    return AcquireRecycled(clut_palettes, m_recycled_cluts, [](ProjectedClutAtlas& dst) {
        auto path = std::move(dst.source_emi_path);
        auto entries = std::move(dst.rgba8888);
        path.clear();
        entries.clear();
        dst = {};
        dst.source_emi_path = std::move(path);
        dst.rgba8888 = std::move(entries);
    });
}

void ProjectedSceneFrame::ClearForReuse() noexcept {
    vertices.clear();
    tangents.clear();
    indices.clear();
    model_faces.clear();
    tick = 0u;
    cut_epoch = 0u;
    area_id = 0u;
    viewport_width = sim_field::kCameraClassicWidth;
    viewport_height = sim_field::kCameraVirtualHeight;
    target_refresh_hz = kSimulationHz;
    interpolation_alpha = 1.0;
    subtick_interpolated = false;
    widescreen_active = false;
    vanilla_bypass = false;
    camera = {};
    arena.reset();
    environment = {};
    {
        auto path = std::move(emi_summary.emi_path);
        path.clear();
        emi_summary = {};
        emi_summary.emi_path = std::move(path);
    }
    meshes.clear();
    for (auto& m : area_meshes) {
        m.fixed_geometry.reset();
        m_recycled_area_meshes.push_back(std::move(m));
    }
    area_meshes.clear();
    sprites.clear();
    draw_metas.clear();
    local_lights.clear();
    vfx_cues.clear();
    for (auto& b : billboard_actors) m_recycled_billboards.push_back(std::move(b));
    billboard_actors.clear();
    for (auto& t : textures) {
        t.shared_pixels.reset();
        m_recycled_textures.push_back(std::move(t));
    }
    textures.clear();
    for (auto& c : clut_palettes) m_recycled_cluts.push_back(std::move(c));
    clut_palettes.clear();
}

} // namespace bof3::view
