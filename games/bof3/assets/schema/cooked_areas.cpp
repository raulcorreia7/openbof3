#include "cooked_codec_internal.hpp"

#include <array>

namespace bof3 {

using namespace ::core;
namespace {

void WritePlacement(std::vector<byte>& out, const Placement& p) {
    AppendLe<u64>(out, p.item_proto_id);
    detail::WriteOptUsize(out, p.message_index);
    AppendLe<u32>(out, static_cast<u32>(p.waypoints.size()));
    for (const Vec2& wp : p.waypoints) detail::WriteVec2(out, wp);
    AppendLe<u32>(out, static_cast<u32>(p.guard.clauses.size()));
    for (const FieldClause& cl : p.guard.clauses) {
        detail::WriteU16Vec(out, cl.keys);
        detail::WriteBool(out, cl.negate);
    }
    detail::WriteClip(out, p.motion);
    detail::WriteRenderImage(out, p.image);
    detail::WriteRenderImage(out, p.opened);
    AppendLe<u32>(out, p.id);
    AppendLe<u32>(out, p.sprite);
    AppendLe<u32>(out, p.value);
    detail::WriteF32(out, p.speed);
    detail::WriteF32(out, p.pause_seconds);
    detail::WriteVec2(out, p.position);
    detail::WriteVec2(out, p.destination);
    detail::WriteVec2(out, p.half_extent);
    detail::WriteBool(out, p.model_index.has_value());
    if (p.model_index) AppendLe<u32>(out, *p.model_index);
    AppendLe<u16>(out, p.talk_ref);
    detail::WriteU8Vec(out, p.script_program);
    detail::WriteU8(out, static_cast<u8>(p.kind));
    detail::WriteBool(out, p.facing_left);
    detail::WriteBool(out, p.route_loops);
    detail::WriteBool(out, p.return_to_previous);
    detail::WriteBool(out, p.blocks_walk);
    detail::WriteBool(out, p.paces);
    detail::WriteU8(out, p.direction);
}

bool ReadPlacementRoutes(ByteReader& r, Placement& p) {
    u32 nw = 0u;
    if (!detail::ReadU64(r, p.item_proto_id) || !detail::ReadOptUsize(r, p.message_index) ||
        !detail::ReadCount<u32>(r, nw)) {
        return false;
    }
    p.waypoints.resize(nw);
    for (Vec2& wp : p.waypoints) {
        if (!detail::ReadVec2(r, wp)) return false;
    }
    u32 ng = 0u;
    if (!detail::ReadCount<u32>(r, ng)) return false;
    p.guard.clauses.resize(ng);
    for (FieldClause& cl : p.guard.clauses) {
        if (!detail::ReadU16Vec(r, cl.keys) || !detail::ReadBool(r, cl.negate)) return false;
    }
    return true;
}

bool ReadPlacementBody(ByteReader& r, Placement& p) {
    return detail::ReadClip(r, p.motion) && detail::ReadRenderImage(r, p.image) &&
           detail::ReadRenderImage(r, p.opened) && detail::ReadU32(r, p.id) && detail::ReadU32(r, p.sprite) &&
           detail::ReadU32(r, p.value) && detail::ReadF32(r, p.speed) && detail::ReadF32(r, p.pause_seconds) &&
           detail::ReadVec2(r, p.position) && detail::ReadVec2(r, p.destination) && detail::ReadVec2(r, p.half_extent);
}

bool ReadPlacementFlags(ByteReader& r, Placement& p) {
    bool has_model = false;
    if (!detail::ReadBool(r, has_model)) return false;
    if (has_model) {
        u32 mid = 0u;
        if (!detail::ReadU32(r, mid)) return false;
        p.model_index = mid;
    } else {
        p.model_index.reset();
    }
    u8 kind_raw = 0u;
    if (!(detail::ReadU16(r, p.talk_ref) && detail::ReadU8Vec(r, p.script_program) && detail::ReadU8(r, kind_raw) &&
          detail::ReadBool(r, p.facing_left) && detail::ReadBool(r, p.route_loops) &&
          detail::ReadBool(r, p.return_to_previous) && detail::ReadBool(r, p.blocks_walk) &&
          detail::ReadBool(r, p.paces) && detail::ReadU8(r, p.direction))) {
        return false;
    }
    p.kind = static_cast<PlacementKind>(kind_raw);
    return true;
}

bool ReadPlacement(ByteReader& r, Placement& p) {
    return ReadPlacementRoutes(r, p) && ReadPlacementBody(r, p) && ReadPlacementFlags(r, p);
}

void WriteCornerArray(std::vector<byte>& out, const std::array<f32, kQuadCornerCount>& arr) {
    for (const f32 v : arr) detail::WriteF32(out, v);
}

bool ReadCornerArray(ByteReader& r, std::array<f32, kQuadCornerCount>& arr) noexcept {
    for (f32& v : arr) {
        if (!detail::ReadF32(r, v)) return false;
    }
    return true;
}

void WriteFieldMapGeometry(std::vector<byte>& out, const FieldMap& area) {
    AppendLe<u32>(out, static_cast<u32>(area.music_zones.size()));
    for (const MusicZone& z : area.music_zones) {
        detail::WriteVec2(out, z.start);
        detail::WriteVec2(out, z.end);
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
        for (const Vec3& v : q.vertices) detail::WriteVec3(out, v);
        AppendLe<u32>(out, q.texture);
        AppendLe<u16>(out, q.gate);
        detail::WriteBool(out, q.semi_transparent);
        detail::WriteU8(out, q.abr);
    }
    AppendLe<u32>(out, static_cast<u32>(area.cell_patches.size()));
    for (const CellPatch& cp : area.cell_patches) {
        detail::WriteU8(out, cp.x);
        detail::WriteU8(out, cp.y);
        AppendLe<u16>(out, cp.gate);
        AppendLe<u16>(out, cp.grid);
        detail::WriteU8(out, cp.code);
        AppendLe<u16>(out, static_cast<u16>(cp.flags));
        WriteCornerArray(out, cp.corners);
        detail::WriteBool(out, cp.has_corners);
        detail::WriteBool(out, cp.has_false_branch);
        AppendLe<u16>(out, cp.false_grid);
        detail::WriteU8(out, cp.false_code);
        AppendLe<u16>(out, static_cast<u16>(cp.false_flags));
        WriteCornerArray(out, cp.false_corners);
        detail::WriteBool(out, cp.false_has_corners);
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
        detail::WriteU8(out, static_cast<u8>(a.gate_kind));
        AppendLe<u32>(out, a.gate_bank);
        AppendLe<u16>(out, a.gate_flag);
        detail::WriteBool(out, a.gate_negated);
        detail::WriteF32(out, a.frame_rate_hz);
    }
    detail::WriteU8Vec(out, area.tile_blend);
    AppendLe<u32>(out, static_cast<u32>(area.models.size()));
    for (const AreaModel& m : area.models) {
        AppendLe<u32>(out, static_cast<u32>(m.quads.size()));
        for (const AreaModelQuad& q : m.quads) {
            for (const Vec3& v : q.vertices) detail::WriteVec3(out, v);
            detail::WriteVec3(out, q.normal);
            for (const Vec2& uv : q.uv) detail::WriteVec2(out, uv);
            AppendLe<u32>(out, q.texture);
        }
        detail::WriteBool(out, m.semi_transparent);
        detail::WriteU8(out, m.abr);
        detail::WriteBool(out, m.lit);
        detail::WriteU8(out, m.sort_bias);
    }
    AppendLe<u32>(out, static_cast<u32>(area.model_textures.size()));
    for (const sim::RenderImage& img : area.model_textures) detail::WriteRenderImage(out, img);
}

bool ReadMusicZones(ByteReader& r, std::vector<MusicZone>& zones) {
    u32 n = 0u;
    if (!detail::ReadCount<u32>(r, n)) return false;
    zones.resize(n);
    for (MusicZone& z : zones) {
        u32 nv = 0u;
        if (!detail::ReadVec2(r, z.start) || !detail::ReadVec2(r, z.end) || !detail::ReadU32(r, z.room) ||
            !detail::ReadU32(r, z.music) || !detail::ReadCount<u32>(r, nv)) {
            return false;
        }
        z.variations.resize(nv);
        for (auto& [flag, id] : z.variations) {
            if (!detail::ReadU16(r, flag) || !detail::ReadU32(r, id)) return false;
        }
        if (!detail::ReadU32(r, z.encounter_rate)) return false;
    }
    return true;
}

bool ReadCellPatchEntry(ByteReader& r, CellPatch& cp) noexcept {
    u16 flags_raw = 0u;
    u16 false_flags_raw = 0u;
    if (!detail::ReadU8(r, cp.x) || !detail::ReadU8(r, cp.y) || !detail::ReadU16(r, cp.gate) ||
        !detail::ReadU16(r, cp.grid) || !detail::ReadU8(r, cp.code) || !detail::ReadU16(r, flags_raw) ||
        !ReadCornerArray(r, cp.corners) || !detail::ReadBool(r, cp.has_corners) ||
        !detail::ReadBool(r, cp.has_false_branch) || !detail::ReadU16(r, cp.false_grid) ||
        !detail::ReadU8(r, cp.false_code) || !detail::ReadU16(r, false_flags_raw) ||
        !ReadCornerArray(r, cp.false_corners) || !detail::ReadBool(r, cp.false_has_corners)) {
        return false;
    }
    cp.flags = static_cast<CellFlags>(flags_raw);
    cp.false_flags = static_cast<CellFlags>(false_flags_raw);
    return true;
}

bool ReadTileAnimEntry(ByteReader& r, TileAnimation& a) {
    u32 nf = 0u;
    u8 gk = 0u;
    if (!detail::ReadU32(r, a.slot) || !detail::ReadU32(r, a.period) || !detail::ReadCount<u32>(r, nf)) return false;
    a.frames.resize(nf);
    for (auto& [end_step, slot] : a.frames) {
        if (!detail::ReadU32(r, end_step) || !detail::ReadU32(r, slot)) return false;
    }
    if (!detail::ReadU8(r, gk) || !detail::ReadU32(r, a.gate_bank) || !detail::ReadU16(r, a.gate_flag) ||
        !detail::ReadBool(r, a.gate_negated) || !detail::ReadF32(r, a.frame_rate_hz)) {
        return false;
    }
    a.gate_kind = static_cast<TileAnimGate>(gk);
    return true;
}

bool ReadMapPatchesAndAnims(ByteReader& r, FieldMap& area) {
    u32 np = 0u;
    if (!detail::ReadCount<u32>(r, np)) return false;
    area.cell_patches.resize(np);
    for (CellPatch& cp : area.cell_patches) {
        if (!ReadCellPatchEntry(r, cp)) return false;
    }
    u32 na = 0u;
    if (!detail::ReadCount<u32>(r, na)) return false;
    area.animations.resize(na);
    for (TileAnimation& a : area.animations) {
        if (!ReadTileAnimEntry(r, a)) return false;
    }
    return true;
}

bool ReadAreaModelQuad(ByteReader& r, AreaModelQuad& q) noexcept {
    for (Vec3& v : q.vertices) {
        if (!detail::ReadVec3(r, v)) return false;
    }
    if (!detail::ReadVec3(r, q.normal)) return false;
    for (Vec2& uv : q.uv) {
        if (!detail::ReadVec2(r, uv)) return false;
    }
    return detail::ReadU32(r, q.texture);
}

bool ReadAreaModels(ByteReader& r, FieldMap& area) {
    u32 nm = 0u;
    if (!detail::ReadCount<u32>(r, nm)) return false;
    area.models.resize(nm);
    for (AreaModel& m : area.models) {
        u32 nq = 0u;
        if (!detail::ReadCount<u32>(r, nq)) return false;
        m.quads.resize(nq);
        for (AreaModelQuad& q : m.quads) {
            if (!ReadAreaModelQuad(r, q)) return false;
        }
        if (!detail::ReadBool(r, m.semi_transparent) || !detail::ReadU8(r, m.abr) || !detail::ReadBool(r, m.lit) ||
            !detail::ReadU8(r, m.sort_bias)) {
            return false;
        }
    }
    u32 nt = 0u;
    if (!detail::ReadCount<u32>(r, nt)) return false;
    area.model_textures.resize(nt);
    for (sim::RenderImage& img : area.model_textures) {
        if (!detail::ReadRenderImage(r, img)) return false;
    }
    return true;
}

bool ReadFieldMapGeometry(ByteReader& r, FieldMap& area) {
    if (!ReadMusicZones(r, area.music_zones)) return false;
    u32 ng = 0u;
    if (!detail::ReadCount<u32>(r, ng)) return false;
    area.geometry.resize(ng);
    for (MapQuad& q : area.geometry) {
        for (Vec3& v : q.vertices) {
            if (!detail::ReadVec3(r, v)) return false;
        }
        if (!detail::ReadU32(r, q.texture) || !detail::ReadU16(r, q.gate) || !detail::ReadBool(r, q.semi_transparent) ||
            !detail::ReadU8(r, q.abr)) {
            return false;
        }
    }
    return ReadMapPatchesAndAnims(r, area) && detail::ReadU8Vec(r, area.tile_blend) && ReadAreaModels(r, area);
}

bool ReadFieldMapHeaderAndCells(ByteReader& r, FieldMap& area) {
    if (!(detail::ReadStr(r, area.area_id) && detail::ReadStr(r, area.display_name) && detail::ReadU32(r, area.width) &&
          detail::ReadU32(r, area.height) && detail::ReadU32(r, area.decoded_cell_count) &&
          detail::ReadU8Vec(r, area.tiles) && detail::ReadU8Vec(r, area.cell_codes))) {
        return false;
    }
    const auto read_cf = [](ByteReader& reader, CellFlags& cf) noexcept {
        u16 raw = 0u;
        if (!detail::ReadU16(reader, raw)) return false;
        cf = static_cast<CellFlags>(raw);
        return true;
    };
    return detail::ReadVec(r, area.setup_lists, detail::ReadU8Vec) &&
           detail::ReadVec(r, area.corner_heights, ReadCornerArray) &&
           detail::ReadVec(r, area.lifted_corner_heights, ReadCornerArray) &&
           detail::ReadVec(r, area.cell_flags, read_cf) && detail::ReadU16Vec(r, area.grid) &&
           detail::ReadU32Vec(r, area.colors);
}

bool ReadFieldMapEntitiesAndEncounters(ByteReader& r, FieldMap& area) {
    return detail::ReadVec(r, area.placements, ReadPlacement) && detail::ReadStrVec(r, area.messages) &&
           detail::ReadVec(r, area.message_choices, detail::ReadStrVec) &&
           detail::ReadVec(r, area.units, detail::ReadEnemy) &&
           detail::ReadVec(r, area.formations, detail::ReadU32Vec) &&
           detail::ReadVec(r, area.scripted_formations, detail::ReadU32Vec);
}

bool ReadFieldMapTail(ByteReader& r, FieldMap& area) {
    return detail::ReadU32Vec(r, area.formation_weights) && detail::ReadU32Vec(r, area.scripted_slots) &&
           detail::ReadBytes(r, area.atlas) && detail::ReadU32(r, area.atlas_width) &&
           detail::ReadU32(r, area.atlas_height) && detail::ReadVec4(r, area.clear_color) &&
           detail::ReadU32(r, area.initial_chapter) && detail::ReadU32(r, area.last_room) &&
           ReadFieldMapGeometry(r, area);
}

} // namespace

std::vector<byte> EncodeFieldMap(const FieldMap& area) {
    std::vector<byte> out;
    detail::WriteStr(out, area.area_id);
    detail::WriteStr(out, area.display_name);
    AppendLe<u32>(out, area.width);
    AppendLe<u32>(out, area.height);
    AppendLe<u32>(out, area.decoded_cell_count);
    detail::WriteU8Vec(out, area.tiles);
    detail::WriteU8Vec(out, area.cell_codes);
    AppendLe<u32>(out, static_cast<u32>(area.setup_lists.size()));
    for (const auto& prog : area.setup_lists) detail::WriteU8Vec(out, prog);
    AppendLe<u32>(out, static_cast<u32>(area.corner_heights.size()));
    for (const auto& ch : area.corner_heights) WriteCornerArray(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.lifted_corner_heights.size()));
    for (const auto& ch : area.lifted_corner_heights) WriteCornerArray(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.cell_flags.size()));
    for (const CellFlags cf : area.cell_flags) AppendLe<u16>(out, static_cast<u16>(cf));
    detail::WriteU16Vec(out, area.grid);
    detail::WriteU32Vec(out, area.colors);
    AppendLe<u32>(out, static_cast<u32>(area.placements.size()));
    for (const Placement& p : area.placements) WritePlacement(out, p);
    detail::WriteStrVec(out, area.messages);
    AppendLe<u32>(out, static_cast<u32>(area.message_choices.size()));
    for (const auto& ch : area.message_choices) detail::WriteStrVec(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.units.size()));
    for (const Enemy& e : area.units) detail::WriteEnemy(out, e);
    AppendLe<u32>(out, static_cast<u32>(area.formations.size()));
    for (const auto& f : area.formations) detail::WriteU32Vec(out, f);
    AppendLe<u32>(out, static_cast<u32>(area.scripted_formations.size()));
    for (const auto& f : area.scripted_formations) detail::WriteU32Vec(out, f);
    detail::WriteU32Vec(out, area.formation_weights);
    detail::WriteU32Vec(out, area.scripted_slots);
    detail::WriteBytes(out, area.atlas);
    AppendLe<u32>(out, area.atlas_width);
    AppendLe<u32>(out, area.atlas_height);
    detail::WriteVec4(out, area.clear_color);
    AppendLe<u32>(out, area.initial_chapter);
    AppendLe<u32>(out, area.last_room);
    WriteFieldMapGeometry(out, area);
    return out;
}

Expected<FieldMap, Str> DecodeFieldMap(ByteSpan bytes) {
    ByteReader r(bytes);
    FieldMap area{};
    if (!ReadFieldMapHeaderAndCells(r, area)) return std::unexpected(Str{"corrupt field map header"});
    if (!ReadFieldMapEntitiesAndEncounters(r, area)) {
        return std::unexpected(Str{"corrupt field entities or encounters"});
    }
    if (!ReadFieldMapTail(r, area)) return std::unexpected(Str{"corrupt field atlas or geometry"});
    return area;
}

} // namespace bof3
