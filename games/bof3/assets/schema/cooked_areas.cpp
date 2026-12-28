#include "cooked_codec_internal.hpp"

#include <array>

namespace bof3 {

using namespace ::core;
namespace {

using internal::CookedReader;

constexpr usize kMinFieldClauseWireBytes = 5u;
constexpr usize kMinMusicZoneWireBytes = 32u;
constexpr usize kMinMusicVariationWireBytes = 6u;
constexpr usize kMinTileAnimFrameWireBytes = 8u;
constexpr usize kMinCellPatchWireBytes = 48u;
constexpr usize kMinTileAnimWireBytes = 24u;
constexpr usize kMinAreaModelWireBytes = 8u;
constexpr usize kMinAreaModelQuadWireBytes = 96u;
constexpr usize kMinRenderImageWireBytes = 32u;
constexpr usize kMinMapQuadWireBytes = 56u;
constexpr usize kMinPlacementWireBytes = 64u;
constexpr usize kMinEnemyWireBytes = 64u;

void WritePlacement(std::vector<byte>& out, const Placement& p) {
    AppendLe<u64>(out, p.item_proto_id);
    internal::WriteOptUsize(out, p.message_index);
    AppendLe<u32>(out, static_cast<u32>(p.waypoints.size()));
    for (const Vec2& wp : p.waypoints) internal::WriteVec2(out, wp);
    AppendLe<u32>(out, static_cast<u32>(p.guard.clauses.size()));
    for (const FieldClause& cl : p.guard.clauses) {
        internal::WriteU16Vec(out, cl.keys);
        internal::WriteBool(out, cl.negate);
    }
    internal::WriteClip(out, p.motion);
    internal::WriteRenderImage(out, p.image);
    internal::WriteRenderImage(out, p.opened);
    AppendLe<u32>(out, p.id);
    AppendLe<u32>(out, p.sprite);
    AppendLe<u32>(out, p.value);
    internal::WriteF32(out, p.speed);
    internal::WriteF32(out, p.pause_seconds);
    internal::WriteVec2(out, p.position);
    internal::WriteVec2(out, p.destination);
    internal::WriteVec2(out, p.half_extent);
    internal::WriteBool(out, p.model_index.has_value());
    if (p.model_index) AppendLe<u32>(out, *p.model_index);
    AppendLe<u16>(out, p.talk_ref);
    internal::WriteU8Vec(out, p.script_program);
    internal::WriteU8(out, static_cast<u8>(p.kind));
    internal::WriteBool(out, p.facing_left);
    internal::WriteBool(out, p.route_loops);
    internal::WriteBool(out, p.return_to_previous);
    internal::WriteBool(out, p.blocks_walk);
    internal::WriteBool(out, p.paces);
    internal::WriteU8(out, p.direction);
}

bool ReadPlacementRoutes(CookedReader& r, Placement& p) {
    u32 nw = 0u;
    if (!internal::ReadU64(r, p.item_proto_id) || !internal::ReadOptUsize(r, p.message_index) ||
        !internal::ReadCount<Vec2>(r, nw, internal::kMaxReasonableCount, sizeof(f32) * 2u)) {
        return false;
    }
    p.waypoints.resize(nw);
    for (Vec2& wp : p.waypoints) {
        if (!internal::ReadVec2(r, wp)) return false;
    }
    u32 ng = 0u;
    if (!internal::ReadCount<FieldClause>(r, ng, internal::kMaxReasonableCount, kMinFieldClauseWireBytes)) {
        return false;
    }
    p.guard.clauses.resize(ng);
    for (FieldClause& cl : p.guard.clauses) {
        if (!internal::ReadU16Vec(r, cl.keys) || !internal::ReadBool(r, cl.negate)) return false;
    }
    return true;
}

bool ReadPlacementBody(CookedReader& r, Placement& p) {
    return internal::ReadClip(r, p.motion) && internal::ReadRenderImage(r, p.image) &&
           internal::ReadRenderImage(r, p.opened) && internal::ReadU32(r, p.id) && internal::ReadU32(r, p.sprite) &&
           internal::ReadU32(r, p.value) && internal::ReadF32(r, p.speed) && internal::ReadF32(r, p.pause_seconds) &&
           internal::ReadVec2(r, p.position) && internal::ReadVec2(r, p.destination) &&
           internal::ReadVec2(r, p.half_extent);
}

bool ReadPlacementFlags(CookedReader& r, Placement& p) {
    bool has_model = false;
    if (!internal::ReadBool(r, has_model)) return false;
    if (has_model) {
        u32 mid = 0u;
        if (!internal::ReadU32(r, mid)) return false;
        p.model_index = mid;
    } else {
        p.model_index.reset();
    }
    u8 kind_raw = 0u;
    if (!(internal::ReadU16(r, p.talk_ref) && internal::ReadU8Vec(r, p.script_program) &&
          internal::ReadU8(r, kind_raw) && internal::ReadBool(r, p.facing_left) &&
          internal::ReadBool(r, p.route_loops) && internal::ReadBool(r, p.return_to_previous) &&
          internal::ReadBool(r, p.blocks_walk) && internal::ReadBool(r, p.paces) && internal::ReadU8(r, p.direction))) {
        return false;
    }
    p.kind = static_cast<PlacementKind>(kind_raw);
    return true;
}

bool ReadPlacement(CookedReader& r, Placement& p) {
    return ReadPlacementRoutes(r, p) && ReadPlacementBody(r, p) && ReadPlacementFlags(r, p);
}

void WriteCornerArray(std::vector<byte>& out, const std::array<f32, kQuadCornerCount>& arr) {
    for (const f32 v : arr) internal::WriteF32(out, v);
}

bool ReadCornerArray(CookedReader& r, std::array<f32, kQuadCornerCount>& arr) noexcept {
    for (f32& v : arr) {
        if (!internal::ReadF32(r, v)) return false;
    }
    return true;
}

void WriteFieldMapGeometry(std::vector<byte>& out, const FieldMap& area) {
    AppendLe<u32>(out, static_cast<u32>(area.music_zones.size()));
    for (const MusicZone& z : area.music_zones) {
        internal::WriteVec2(out, z.start);
        internal::WriteVec2(out, z.end);
        AppendLe<u32>(out, z.room);
        AppendLe<u32>(out, z.music);
        AppendLe<u32>(out, static_cast<u32>(z.variations.size()));
        for (const auto& [flag, id] : z.variations) {
            AppendLe<u16>(out, flag);
            AppendLe<u32>(out, id);
        }
        AppendLe<u32>(out, z.encounter_rate);
    }
    AppendLe<u32>(out, static_cast<u32>(area.geometry.size()));
    for (const MapQuad& q : area.geometry) {
        for (const Vec3& v : q.vertices) internal::WriteVec3(out, v);
        AppendLe<u32>(out, q.texture);
        AppendLe<u16>(out, q.gate);
        internal::WriteBool(out, q.semi_transparent);
        internal::WriteU8(out, q.abr);
    }
    AppendLe<u32>(out, static_cast<u32>(area.cell_patches.size()));
    for (const CellPatch& cp : area.cell_patches) {
        internal::WriteU8(out, cp.x);
        internal::WriteU8(out, cp.y);
        AppendLe<u16>(out, cp.gate);
        AppendLe<u16>(out, cp.grid);
        internal::WriteU8(out, cp.code);
        AppendLe<u16>(out, static_cast<u16>(cp.flags));
        WriteCornerArray(out, cp.corners);
        internal::WriteBool(out, cp.has_corners);
        internal::WriteBool(out, cp.has_false_branch);
        AppendLe<u16>(out, cp.false_grid);
        internal::WriteU8(out, cp.false_code);
        AppendLe<u16>(out, static_cast<u16>(cp.false_flags));
        WriteCornerArray(out, cp.false_corners);
        internal::WriteBool(out, cp.false_has_corners);
    }
    AppendLe<u32>(out, static_cast<u32>(area.animations.size()));
    for (const TileAnimation& a : area.animations) {
        AppendLe<u32>(out, a.slot);
        AppendLe<u32>(out, a.period);
        AppendLe<u32>(out, static_cast<u32>(a.frames.size()));
        for (const auto& [end_step, slot] : a.frames) {
            AppendLe<u32>(out, end_step);
            AppendLe<u32>(out, slot);
        }
        internal::WriteU8(out, static_cast<u8>(a.gate_kind));
        AppendLe<u32>(out, a.gate_bank);
        AppendLe<u16>(out, a.gate_flag);
        internal::WriteBool(out, a.gate_negated);
        internal::WriteF32(out, a.frame_rate_hz);
    }
    internal::WriteU8Vec(out, area.tile_blend);
    AppendLe<u32>(out, static_cast<u32>(area.models.size()));
    for (const AreaModel& m : area.models) {
        AppendLe<u32>(out, static_cast<u32>(m.quads.size()));
        for (const AreaModelQuad& q : m.quads) {
            for (const Vec3& v : q.vertices) internal::WriteVec3(out, v);
            internal::WriteVec3(out, q.normal);
            for (const Vec2& uv : q.uv) internal::WriteVec2(out, uv);
            AppendLe<u32>(out, q.texture);
        }
        internal::WriteBool(out, m.semi_transparent);
        internal::WriteU8(out, m.abr);
        internal::WriteBool(out, m.lit);
        internal::WriteU8(out, m.sort_bias);
    }
    AppendLe<u32>(out, static_cast<u32>(area.model_textures.size()));
    for (const sim::RenderImage& img : area.model_textures) internal::WriteRenderImage(out, img);
}

bool ReadMusicZones(CookedReader& r, std::vector<MusicZone>& zones) {
    u32 n = 0u;
    if (!internal::ReadCount<MusicZone>(r, n, internal::kMaxReasonableCount, kMinMusicZoneWireBytes)) return false;
    zones.resize(n);
    for (MusicZone& z : zones) {
        u32 nv = 0u;
        if (!internal::ReadVec2(r, z.start) || !internal::ReadVec2(r, z.end) || !internal::ReadU32(r, z.room) ||
            !internal::ReadU32(r, z.music) ||
            !internal::ReadCount<std::pair<u16, u32>>(r, nv, internal::kMaxReasonableCount,
                                                      kMinMusicVariationWireBytes)) {
            return false;
        }
        z.variations.resize(nv);
        for (auto& [flag, id] : z.variations) {
            if (!internal::ReadU16(r, flag) || !internal::ReadU32(r, id)) return false;
        }
        if (!internal::ReadU32(r, z.encounter_rate)) return false;
    }
    return true;
}

bool ReadCellPatchEntry(CookedReader& r, CellPatch& cp) noexcept {
    u16 flags_raw = 0u;
    u16 false_flags_raw = 0u;
    if (!internal::ReadU8(r, cp.x) || !internal::ReadU8(r, cp.y) || !internal::ReadU16(r, cp.gate) ||
        !internal::ReadU16(r, cp.grid) || !internal::ReadU8(r, cp.code) || !internal::ReadU16(r, flags_raw) ||
        !ReadCornerArray(r, cp.corners) || !internal::ReadBool(r, cp.has_corners) ||
        !internal::ReadBool(r, cp.has_false_branch) || !internal::ReadU16(r, cp.false_grid) ||
        !internal::ReadU8(r, cp.false_code) || !internal::ReadU16(r, false_flags_raw) ||
        !ReadCornerArray(r, cp.false_corners) || !internal::ReadBool(r, cp.false_has_corners)) {
        return false;
    }
    cp.flags = static_cast<CellFlags>(flags_raw);
    cp.false_flags = static_cast<CellFlags>(false_flags_raw);
    return true;
}

bool ReadTileAnimEntry(CookedReader& r, TileAnimation& a) {
    u32 nf = 0u;
    u8 gk = 0u;
    if (!internal::ReadU32(r, a.slot) || !internal::ReadU32(r, a.period) ||
        !internal::ReadCount<std::pair<u32, u32>>(r, nf, internal::kMaxReasonableCount, kMinTileAnimFrameWireBytes)) {
        return false;
    }
    a.frames.resize(nf);
    for (auto& [end_step, slot] : a.frames) {
        if (!internal::ReadU32(r, end_step) || !internal::ReadU32(r, slot)) return false;
    }
    if (!internal::ReadU8(r, gk) || !internal::ReadU32(r, a.gate_bank) || !internal::ReadU16(r, a.gate_flag) ||
        !internal::ReadBool(r, a.gate_negated) || !internal::ReadF32(r, a.frame_rate_hz)) {
        return false;
    }
    a.gate_kind = static_cast<TileAnimGate>(gk);
    return true;
}

bool ReadMapPatchesAndAnims(CookedReader& r, FieldMap& area) {
    u32 np = 0u;
    if (!internal::ReadCount<CellPatch>(r, np, internal::kMaxReasonableCount, kMinCellPatchWireBytes)) return false;
    area.cell_patches.resize(np);
    for (CellPatch& cp : area.cell_patches) {
        if (!ReadCellPatchEntry(r, cp)) return false;
    }
    u32 na = 0u;
    if (!internal::ReadCount<TileAnimation>(r, na, internal::kMaxReasonableCount, kMinTileAnimWireBytes)) return false;
    area.animations.resize(na);
    for (TileAnimation& a : area.animations) {
        if (!ReadTileAnimEntry(r, a)) return false;
    }
    return true;
}

bool ReadAreaModelQuad(CookedReader& r, AreaModelQuad& q) noexcept {
    for (Vec3& v : q.vertices) {
        if (!internal::ReadVec3(r, v)) return false;
    }
    if (!internal::ReadVec3(r, q.normal)) return false;
    for (Vec2& uv : q.uv) {
        if (!internal::ReadVec2(r, uv)) return false;
    }
    return internal::ReadU32(r, q.texture);
}

bool ReadAreaModels(CookedReader& r, FieldMap& area) {
    u32 nm = 0u;
    if (!internal::ReadCount<AreaModel>(r, nm, internal::kMaxReasonableCount, kMinAreaModelWireBytes)) return false;
    area.models.resize(nm);
    for (AreaModel& m : area.models) {
        u32 nq = 0u;
        if (!internal::ReadCount<AreaModelQuad>(r, nq, internal::kMaxReasonableCount, kMinAreaModelQuadWireBytes)) {
            return false;
        }
        m.quads.resize(nq);
        for (AreaModelQuad& q : m.quads) {
            if (!ReadAreaModelQuad(r, q)) return false;
        }
        if (!internal::ReadBool(r, m.semi_transparent) || !internal::ReadU8(r, m.abr) ||
            !internal::ReadBool(r, m.lit) || !internal::ReadU8(r, m.sort_bias)) {
            return false;
        }
    }
    u32 nt = 0u;
    if (!internal::ReadCount<sim::RenderImage>(r, nt, internal::kMaxReasonableCount, kMinRenderImageWireBytes)) {
        return false;
    }
    area.model_textures.resize(nt);
    for (sim::RenderImage& img : area.model_textures) {
        if (!internal::ReadRenderImage(r, img)) return false;
    }
    return true;
}

bool ReadFieldMapGeometry(CookedReader& r, FieldMap& area) {
    if (!ReadMusicZones(r, area.music_zones)) return false;
    u32 ng = 0u;
    if (!internal::ReadCount<MapQuad>(r, ng, internal::kMaxReasonableCount, kMinMapQuadWireBytes)) return false;
    area.geometry.resize(ng);
    for (MapQuad& q : area.geometry) {
        for (Vec3& v : q.vertices) {
            if (!internal::ReadVec3(r, v)) return false;
        }
        if (!internal::ReadU32(r, q.texture) || !internal::ReadU16(r, q.gate) ||
            !internal::ReadBool(r, q.semi_transparent) || !internal::ReadU8(r, q.abr)) {
            return false;
        }
    }
    return ReadMapPatchesAndAnims(r, area) && internal::ReadU8Vec(r, area.tile_blend) && ReadAreaModels(r, area);
}

bool ReadFieldMapHeaderAndCells(CookedReader& r, FieldMap& area) {
    if (!(internal::ReadStr(r, area.area_id) && internal::ReadStr(r, area.display_name) &&
          internal::ReadU32(r, area.width) && internal::ReadU32(r, area.height) &&
          internal::ReadU32(r, area.decoded_cell_count) && internal::ReadU8Vec(r, area.tiles) &&
          internal::ReadU8Vec(r, area.cell_codes))) {
        return false;
    }
    const auto read_cf = [](CookedReader& reader, CellFlags& cf) noexcept {
        u16 raw = 0u;
        if (!internal::ReadU16(reader, raw)) return false;
        cf = static_cast<CellFlags>(raw);
        return true;
    };
    return internal::ReadVec(r, area.setup_lists, internal::ReadU8Vec, sizeof(u32)) &&
           internal::ReadVec(r, area.corner_heights, ReadCornerArray, sizeof(f32) * kQuadCornerCount) &&
           internal::ReadVec(r, area.lifted_corner_heights, ReadCornerArray, sizeof(f32) * kQuadCornerCount) &&
           internal::ReadVec(r, area.cell_flags, read_cf, sizeof(u16)) && internal::ReadU16Vec(r, area.grid) &&
           internal::ReadU32Vec(r, area.colors);
}

bool ReadFieldMapEntitiesAndEncounters(CookedReader& r, FieldMap& area) {
    return internal::ReadVec(r, area.placements, ReadPlacement, kMinPlacementWireBytes) &&
           internal::ReadStrVec(r, area.messages) &&
           internal::ReadVec(r, area.message_choices, internal::ReadStrVec, sizeof(u32)) &&
           internal::ReadVec(r, area.units, internal::ReadEnemy, kMinEnemyWireBytes) &&
           internal::ReadVec(r, area.formations, internal::ReadU32Vec, sizeof(u32)) &&
           internal::ReadVec(r, area.scripted_formations, internal::ReadU32Vec, sizeof(u32));
}

bool ReadFieldMapTail(CookedReader& r, FieldMap& area) {
    return internal::ReadU32Vec(r, area.formation_weights) && internal::ReadU32Vec(r, area.scripted_slots) &&
           internal::ReadBytes(r, area.atlas) && internal::ReadU32(r, area.atlas_width) &&
           internal::ReadU32(r, area.atlas_height) && internal::ReadVec4(r, area.clear_color) &&
           internal::ReadU32(r, area.initial_chapter) && internal::ReadU32(r, area.last_room) &&
           ReadFieldMapGeometry(r, area);
}

} // namespace

std::vector<byte> EncodeFieldMap(const FieldMap& area) {
    std::vector<byte> out;
    internal::WriteStr(out, area.area_id);
    internal::WriteStr(out, area.display_name);
    AppendLe<u32>(out, area.width);
    AppendLe<u32>(out, area.height);
    AppendLe<u32>(out, area.decoded_cell_count);
    internal::WriteU8Vec(out, area.tiles);
    internal::WriteU8Vec(out, area.cell_codes);
    AppendLe<u32>(out, static_cast<u32>(area.setup_lists.size()));
    for (const auto& prog : area.setup_lists) internal::WriteU8Vec(out, prog);
    AppendLe<u32>(out, static_cast<u32>(area.corner_heights.size()));
    for (const auto& ch : area.corner_heights) WriteCornerArray(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.lifted_corner_heights.size()));
    for (const auto& ch : area.lifted_corner_heights) WriteCornerArray(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.cell_flags.size()));
    for (const CellFlags cf : area.cell_flags) AppendLe<u16>(out, static_cast<u16>(cf));
    internal::WriteU16Vec(out, area.grid);
    internal::WriteU32Vec(out, area.colors);
    AppendLe<u32>(out, static_cast<u32>(area.placements.size()));
    for (const Placement& p : area.placements) WritePlacement(out, p);
    internal::WriteStrVec(out, area.messages);
    AppendLe<u32>(out, static_cast<u32>(area.message_choices.size()));
    for (const auto& ch : area.message_choices) internal::WriteStrVec(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.units.size()));
    for (const Enemy& e : area.units) internal::WriteEnemy(out, e);
    AppendLe<u32>(out, static_cast<u32>(area.formations.size()));
    for (const auto& f : area.formations) internal::WriteU32Vec(out, f);
    AppendLe<u32>(out, static_cast<u32>(area.scripted_formations.size()));
    for (const auto& f : area.scripted_formations) internal::WriteU32Vec(out, f);
    internal::WriteU32Vec(out, area.formation_weights);
    internal::WriteU32Vec(out, area.scripted_slots);
    internal::WriteBytes(out, area.atlas);
    AppendLe<u32>(out, area.atlas_width);
    AppendLe<u32>(out, area.atlas_height);
    internal::WriteVec4(out, area.clear_color);
    AppendLe<u32>(out, area.initial_chapter);
    AppendLe<u32>(out, area.last_room);
    WriteFieldMapGeometry(out, area);
    return out;
}

Expected<FieldMap, Str> DecodeFieldMap(ByteSpan bytes) {
    CookedReader r(bytes);
    FieldMap area{};
    if (!ReadFieldMapHeaderAndCells(r, area)) return std::unexpected(Str{"corrupt field map header"});
    if (!ReadFieldMapEntitiesAndEncounters(r, area)) {
        return std::unexpected(Str{"corrupt field entities or encounters"});
    }
    if (!ReadFieldMapTail(r, area)) return std::unexpected(Str{"corrupt field atlas or geometry"});
    return area;
}

} // namespace bof3
