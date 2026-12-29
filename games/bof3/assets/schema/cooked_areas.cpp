#include "cooked_codec_internal.hpp"

#include <array>

namespace bof3 {

using namespace ::core;
namespace {

using internal::CookedReader;
using internal::CookedWriter;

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

template <class Ar, class PlacementT> void VisitPlacement(Ar& ar, PlacementT& p) {
    ar(p.item_proto_id, p.message_index);
    ar.Vec(p.waypoints, [](Ar& a, auto& wp) { a(wp); }, sizeof(f32) * 2u);
    ar.Vec(p.guard.clauses, [](Ar& a, auto& cl) { a(cl.keys, cl.negate); }, kMinFieldClauseWireBytes);
    internal::ArchiveClip(ar, p.motion);
    internal::ArchiveRenderImage(ar, p.image);
    internal::ArchiveRenderImage(ar, p.opened);
    ar(p.id, p.sprite, p.value, p.speed, p.pause_seconds, p.position, p.destination, p.half_extent, p.model_index,
       p.talk_ref, p.script_program, p.kind, p.facing_left, p.route_loops, p.return_to_previous, p.blocks_walk, p.paces,
       p.direction);
}

template <class Ar, class MusicZoneT> void VisitMusicZone(Ar& ar, MusicZoneT& z) {
    ar(z.start, z.end, z.room, z.music);
    ar.Vec(z.variations, [](Ar& a, auto& v) { a(v.first, v.second); }, kMinMusicVariationWireBytes);
    ar(z.encounter_rate);
}

template <class Ar, class MapQuadT> void VisitMapQuad(Ar& ar, MapQuadT& q) {
    for (auto& v : q.vertices) ar(v);
    ar(q.texture, q.gate, q.semi_transparent, q.abr);
}

template <class Ar, class CellPatchT> void VisitCellPatch(Ar& ar, CellPatchT& cp) {
    ar(cp.x, cp.y, cp.gate, cp.grid, cp.code, cp.flags, cp.corners, cp.has_corners, cp.has_false_branch, cp.false_grid,
       cp.false_code, cp.false_flags, cp.false_corners, cp.false_has_corners);
}

template <class Ar, class TileAnimT> void VisitTileAnim(Ar& ar, TileAnimT& a) {
    ar(a.slot, a.period);
    ar.Vec(a.frames, [](Ar& fa, auto& f) { fa(f.first, f.second); }, kMinTileAnimFrameWireBytes);
    ar(a.gate_kind, a.gate_bank, a.gate_flag, a.gate_negated, a.frame_rate_hz);
}

template <class Ar, class AreaModelQuadT> void VisitAreaModelQuad(Ar& ar, AreaModelQuadT& q) {
    for (auto& v : q.vertices) ar(v);
    ar(q.normal);
    for (auto& uv : q.uv) ar(uv);
    ar(q.texture);
}

template <class Ar, class AreaModelT> void VisitAreaModel(Ar& ar, AreaModelT& m) {
    ar.Vec(m.quads, [](Ar& a, auto& q) { VisitAreaModelQuad(a, q); }, kMinAreaModelQuadWireBytes);
    ar(m.semi_transparent, m.abr, m.lit, m.sort_bias);
}

template <class Ar, class FieldMapT> void VisitFieldMapHeaderAndCells(Ar& ar, FieldMapT& area) {
    ar(area.area_id, area.display_name, area.width, area.height, area.decoded_cell_count, area.tiles, area.cell_codes);
    ar.Vec(area.setup_lists, [](Ar& a, auto& prog) { a(prog); }, sizeof(u32));
    ar.Vec(area.corner_heights, [](Ar& a, auto& ch) { a(ch); }, sizeof(f32) * kQuadCornerCount);
    ar.Vec(area.lifted_corner_heights, [](Ar& a, auto& ch) { a(ch); }, sizeof(f32) * kQuadCornerCount);
    ar.Vec(area.cell_flags, [](Ar& a, auto& cf) { a(cf); }, sizeof(u16));
    ar(area.grid, area.colors);
}

template <class Ar, class FieldMapT> void VisitFieldMapEntitiesAndEncounters(Ar& ar, FieldMapT& area) {
    ar.Vec(area.placements, [](Ar& a, auto& p) { VisitPlacement(a, p); }, kMinPlacementWireBytes);
    ar(area.messages);
    ar.Vec(area.message_choices, [](Ar& a, auto& ch) { a(ch); }, sizeof(u32));
    ar.Vec(area.units, [](Ar& a, auto& e) { internal::ArchiveEnemy(a, e); }, kMinEnemyWireBytes);
    ar.Vec(area.formations, [](Ar& a, auto& f) { a(f); }, sizeof(u32));
    ar.Vec(area.scripted_formations, [](Ar& a, auto& f) { a(f); }, sizeof(u32));
}

template <class Ar, class FieldMapT> void VisitFieldMapTail(Ar& ar, FieldMapT& area) {
    ar(area.formation_weights, area.scripted_slots, area.atlas, area.atlas_width, area.atlas_height, area.clear_color,
       area.initial_chapter, area.last_room);
    ar.Vec(area.music_zones, [](Ar& a, auto& z) { VisitMusicZone(a, z); }, kMinMusicZoneWireBytes);
    ar.Vec(area.geometry, [](Ar& a, auto& q) { VisitMapQuad(a, q); }, kMinMapQuadWireBytes);
    ar.Vec(area.cell_patches, [](Ar& a, auto& cp) { VisitCellPatch(a, cp); }, kMinCellPatchWireBytes);
    ar.Vec(area.animations, [](Ar& a, auto& anim) { VisitTileAnim(a, anim); }, kMinTileAnimWireBytes);
    ar(area.tile_blend);
    ar.Vec(area.models, [](Ar& a, auto& m) { VisitAreaModel(a, m); }, kMinAreaModelWireBytes);
    ar.Vec(
        area.model_textures, [](Ar& a, auto& img) { internal::ArchiveRenderImage(a, img); }, kMinRenderImageWireBytes);
}

} // namespace

std::vector<byte> EncodeFieldMap(const FieldMap& area) {
    std::vector<byte> out;
    CookedWriter w(out);
    VisitFieldMapHeaderAndCells(w, area);
    VisitFieldMapEntitiesAndEncounters(w, area);
    VisitFieldMapTail(w, area);
    return out;
}

Expected<FieldMap, Str> DecodeFieldMap(ByteSpan bytes) {
    CookedReader r(bytes);
    FieldMap area{};
    VisitFieldMapHeaderAndCells(r, area);
    if (!r.Ok()) return std::unexpected(Str{"corrupt field map header"});
    VisitFieldMapEntitiesAndEncounters(r, area);
    if (!r.Ok()) return std::unexpected(Str{"corrupt field entities or encounters"});
    VisitFieldMapTail(r, area);
    if (!r.Ok()) return std::unexpected(Str{"corrupt field atlas or geometry"});
    return area;
}

} // namespace bof3
