#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include "area_sprites.hpp"
#include "field_conditions.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace bof3::legacy {
namespace {

using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u32 overlay_base = content::retail::usa_addresses.modules[6];
constexpr usize area_directory = 0xe9974; // SLUS_004.22, including EXE header.

ByteSpan region(ByteSpan bytes, usize offset, usize size) {
    if (offset > bytes.size() || size > bytes.size() - offset) throw std::runtime_error("truncated field overlay");
    return bytes.subspan(offset, size);
}

u32 octet(ByteSpan data, usize i) {
    return std::to_integer<u32>(data[i]);
}

u16 little(ByteSpan data, usize i) {
    return foundation::base::load_le<u16>(data.data() + i);
}

u16 big(ByteSpan data, usize i) {
    return foundation::base::load_be<u16>(data.data() + i);
}

usize offset_of(ByteSpan data, usize i) {
    const auto address = foundation::base::load_le<u32>(data.data() + i);
    if (!address) return 0;
    if (address < overlay_base) throw std::runtime_error("invalid field pointer");
    return address - overlay_base;
}

bool inside(const FieldMap& area, Vec2 p) {
    return p.x >= 0 && p.y >= 0 && p.x < static_cast<f32>(area.width) && p.y < static_cast<f32>(area.height);
}

// Both tables store an inclusive last index and an axis-aligned run of trigger tiles.
void place_segment(Placement& placement, ByteSpan row, bool vertical, u32 length) {
    const auto half = static_cast<f32>(length) * 0.5f;
    placement.half_extent = vertical ? Vec2{0.5f, half} : Vec2{half, 0.5f};
    placement.position = Vec2{octet(row, 0), octet(row, 1)} + placement.half_extent;
}

// GAME + 0xa964 follows the first matching chapter flag in a destination table.
// The entry after the last condition is the unconditional fallback.
void warp_options(FieldMap& area, ByteSpan module, ByteSpan header, usize index, Placement& warp) {
    const auto table = offset_of(header, 36);
    const auto counts = offset_of(header, 40);
    const auto list = offset_of(region(module, table + index * 4, 4), 0);
    const auto count = octet(region(module, counts + index, 1), 0);
    for (u32 i = 0; i <= count; ++i) {
        const auto row = region(module, list + i * 10, 10);
        warp.value = little(row, 0);
        warp.destination = Vec2{little(row, 2), little(row, 4)} / 256.0f;
        if (i < count) warp.guard.clauses.push_back({{FieldStory::local_flag(octet(row, 6), octet(row, 7))}});
        area.placements.push_back(warp);
        if (i < count) warp.guard.clauses.back().negate = true;
    }
}

void portals(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = offset_of(header, 32);
    if (!start) return;
    for (u32 i = 0; i <= octet(header, 48); ++i) {
        const auto row = region(module, start + i * 12, 12);
        const auto target = little(row, 2);
        if (!octet(row, 9) || octet(row, 8) > 1) continue;
        Placement warp{};
        warp.kind = PlacementKind::Warp;
        warp.id = static_cast<u32>(start) + i * 12;
        place_segment(warp, row, octet(row, 8) != 0, octet(row, 9));
        if (!inside(area, warp.position)) continue;
        if (target == 0xffff) {
            warp_options(area, module, header, little(row, 4), warp);
            continue;
        }
        warp.value = target;
        warp.destination = Vec2{little(row, 4), little(row, 6)} / 256.0f;
        area.placements.push_back(std::move(warp));
    }
}

void reward(Placement& spot, u32 flag, u32 id, u32 category, bool actor) {
    // GAME + 0x1d7f0 and + 0x1df88 use separate search and actor flag banks.
    spot.kind = PlacementKind::Chest;
    spot.id = flag == 255 ? 512 + spot.id : flag + (actor ? 256u : 0u);
    // Both currency branches multiply by five and shift by three.
    spot.value = category == 255 ? id * 40 : 1;
    if (category != 255) spot.item_proto_id = (u64{category + 1} << 32u) | id;
}

// g_SceneObjects[0x1e..0x2a] points into different area overlays. A shared
// address can grant different genes. Check the callback against Game_IsGeneFound.
Opt<u32> gene_source(const Placement& placement, Span<const FieldLine> lines) {
    if (placement.sprite != 633) return {};
    constexpr std::array<u32, 13> selections{2, 1, 4, 5, 7, 8, 9, 11, 14, 13, 15, 12, 10};
    for (const auto& line : lines) {
        if (!line.scene_object || *line.scene_object < 0x1e || *line.scene_object > 0x2a) continue;
        const auto gene = selections[*line.scene_object - 0x1e];
        for (const auto& clause : placement.guard.clauses) {
            if (clause.negate && clause.keys.size() == 1 && clause.keys.front() == (0x1000u | gene)) return gene;
        }
    }
    return {};
}

bool dialogue(Placement& placement, const FieldMap& area, ByteSpan module, usize scripts, u16 ref) {
    auto lines = field_lines(module, scripts, ref);
    if (const auto gene = gene_source(placement, lines)) {
        placement.kind = PlacementKind::Gene;
        placement.value = *gene;
        placement.dialogue = std::move(lines);
        return true;
    }
    bool valid = false;
    for (auto& line : lines) {
        if (line.message_index && *line.message_index >= area.messages.size()) line.message_index.reset();
        if (line.message_index || line.action_index) valid = true;
    }
    if (!valid) return false;
    if (lines.size() == 1 && lines.front().message_index && lines.front().guard.clauses.empty()) {
        placement.message_index = lines.front().message_index;
    } else {
        placement.dialogue = std::move(lines);
    }
    return true;
}

void interactions(FieldMap& area, ByteSpan module, ByteSpan header) {
    const auto start = offset_of(header, 44);
    if (!start) return;
    for (u32 i = 0; i <= octet(header, 49); ++i) {
        const auto row = region(module, start + i * 8, 8);
        Placement spot{};
        spot.id = static_cast<u32>(start) + i * 8;
        place_segment(spot, row, (octet(row, 2) & 128u) != 0, octet(row, 3));
        if (!inside(area, spot.position)) continue;
        const auto id = octet(row, 5);
        const auto category = octet(row, 6);
        if (id < 128) {
            reward(spot, octet(row, 4), id, category, false);
        } else {
            // Category 0 addresses a different, shared message bank.
            if (category != 1 && category != 2) continue;
            const auto ref = static_cast<u16>((little(row, 4) & 0xfffu) | (category == 2 ? 0x8000u : 0u));
            if (!dialogue(spot, area, module, offset_of(header, 4), ref)) continue;
        }
        area.placements.push_back(std::move(spot));
    }
}

// USA GAME + 0x32c44 is indexed by the high nibble. A placement script interleaves
// these fixed-size records with nested IF/ELSE and SWITCH/CASE instructions.
constexpr std::array<usize, 15> lengths{17, 16, 19, 18, 17, 18, 16, 17, 12, 13, 14, 14, 2, 4, 7};

SpawnState walk_actors(ByteSpan module, ByteSpan header, const auto& visit) {
    SpawnState state;
    usize at = offset_of(header, 0);
    if (!at) return state;
    for (;;) {
        const u32 op = octet(region(module, at, 1), 0);
        if (op == 0xff) break;
        if (op < 0xf0) {
            const auto row = region(module, at, lengths[op >> 4u]);
            visit(at, row, state.guard);
            at += row.size();
        } else {
            const usize size = condition_length(op);
            state.control(region(module, at, size));
            at += size;
        }
    }
    if (!state.branches.empty()) throw std::runtime_error("unterminated field condition");
    return state;
}

bool overlaps_warp(const FieldMap& area, Vec2 pos) noexcept {
    return std::ranges::any_of(area.placements, [&](const Placement& placement) {
        return placement.kind == PlacementKind::Warp &&
               std::abs(pos.x - placement.position.x) <= placement.half_extent.x + 0.5f &&
               std::abs(pos.y - placement.position.y) <= placement.half_extent.y + 0.5f;
    });
}

void actor(FieldMap& area, ByteSpan module, usize offset, ByteSpan row, const FieldGuard& guard, ByteSpan header,
           ByteSpan executable, const AreaSprites& sprites) {
    const auto family = octet(module, offset) >> 4u;
    if (family == 12u || family == 13u || family > 14u) return;

    const auto coordinate = [&](usize at) {
        return static_cast<f32>(octet(row, at)) + (octet(row, at - 1) ? 0.5f : 0.0f);
    };
    if (family == 10u || family == 11u) {
        // Def-row actors reference area-defined 3D/staged rows rather than 2D AreaSprites entries.
        const Vec2 pos{coordinate(2), coordinate(4)};
        if (!inside(area, pos) || pos == Vec2{}) return;
        const u16 talk_ref = big(row, 12);
        Placement prop{};
        prop.position = pos;
        prop.id = static_cast<u32>(offset);
        prop.guard = guard;
        prop.value = octet(row, 9);
        prop.facing_left = (octet(row, 0) & 7u) >= 5;
        const bool talks = talk_ref != 0xffffu && dialogue(prop, area, module, offset_of(header, 4), talk_ref);
        if (family == 11u && !talks) return;
        if (prop.kind != PlacementKind::Gene) prop.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
        area.placements.push_back(std::move(prop));
        return;
    }
    if (family == 14u) {
        // Family 14 (Actor_Create) stages non-speaking scene props and effect anchors.
        const Vec2 pos{coordinate(3), coordinate(5)};
        if (!inside(area, pos) || pos == Vec2{}) return;
        Placement prop{};
        prop.kind = PlacementKind::Decoration;
        prop.position = pos;
        prop.id = static_cast<u32>(offset);
        prop.guard = guard;
        prop.value = octet(row, 1);
        prop.facing_left = (octet(row, 0) & 7u) >= 5;
        area.placements.push_back(std::move(prop));
        return;
    }
    if (family == 6) {
        // Actor_SpawnPartyFromRecord spawns story party NPCs (CHAR_ID in row[1]).
        // In AREA007, Scene_RunMcneilArrival repositions Rei (script 0) and Teepo (script 1)
        // via 0x0d and assigns their interactive talk script via 0xe2 before yielding control.
        const auto scripts = offset_of(header, 16);
        u16 talk_ref = big(row, 12);
        Vec2 pos{coordinate(5), coordinate(7)};
        if (talk_ref == 0xffffu && area.area_id == "area007" && scripts) {
            const auto script_id = octet(row, 14);
            const auto code = offset_of(region(module, scripts + script_id * 4, 4), 0);
            const auto set_from = [&](usize pos_pc, usize talk_pc) {
                if (octet(region(module, code + pos_pc, 5), 0) != 0x0du ||
                    octet(region(module, code + talk_pc, 3), 0) != 0xe2u)
                    return;
                const auto p = region(module, code + pos_pc, 5);
                pos = {static_cast<f32>(octet(p, 1)) + (octet(p, 2) ? 0.5f : 0.0f),
                       static_cast<f32>(octet(p, 3)) + (octet(p, 4) ? 0.5f : 0.0f)};
                talk_ref = big(region(module, code + talk_pc, 3), 1);
            };
            if (script_id == 0) set_from(168, 164);
            if (script_id == 1) set_from(102, 112);
        }
        if (talk_ref == 0xffffu || !inside(area, pos) || pos == Vec2{}) return;
        Placement npc{};
        npc.kind = PlacementKind::Actor;
        npc.position = pos;
        npc.id = static_cast<u32>(offset);
        npc.guard = guard;
        npc.sprite = 0x10000u | octet(row, 1);
        npc.facing_left = (octet(row, 0) & 7u) >= 5;
        if (!dialogue(npc, area, module, offset_of(header, 4), talk_ref)) return;
        area.placements.push_back(std::move(npc));
        return;
    }

    usize x = family <= 4 ? 7 : 6;
    if (family >= 8) x = 5;
    Placement npc{};
    npc.position = {coordinate(x), coordinate(x + 2)};
    if (!inside(area, npc.position) || npc.position == Vec2{}) return;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    const auto id = big(row, 1);
    npc.sprite = id;
    npc.facing_left = (octet(row, 0) & 7u) >= 5;
    const bool talks = family < 8 && dialogue(npc, area, module, offset_of(header, 4), big(row, x + 7));
    if (npc.kind != PlacementKind::Gene) npc.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
    // Family 8 (Actor_SpawnBlocker) stamps solid walkmesh cells unless overlapping a doorway warp trigger.
    if (family == 8u && npc.kind == PlacementKind::Decoration && !overlaps_warp(area, npc.position)) {
        npc.blocks_walk = true;
    }
    if (family == 5) {
        if (octet(row, 16) == 0) npc.kind = PlacementKind::Shop;
        if (octet(row, 16) == 1) npc.kind = PlacementKind::Inn;
        npc.value = octet(row, 17);
    }
    const bool alternate = sprites.available(id, 1);
    if (family == 9) {
        reward(npc, octet(row, 8), octet(row, 9), octet(row, 10), true);
        // GAME + 0x11e70 hides collected loose items and switches containers to pose 1.
        if (!(octet(row, 12) & 1u) && alternate) npc.opened = sprites.render(id, 1, true);
    }
    const auto pose = family != 9 && alternate ? 1u : 0u;
    if (sprites.available(id, pose)) npc.image = sprites.render(id, pose, true);
    decode_route(npc, row, module, header, executable);
    if (!npc.waypoints.empty() && alternate) npc.motion = sprites.animation(id, 1);
    area.placements.push_back(std::move(npc));
}

ByteSpan field_header(ByteSpan module, ByteSpan executable, usize index) {
    const auto start = offset_of(region(executable, area_directory + index * 4, 4), 0);
    return region(module, start, 68);
}

} // namespace

std::array<Opt<u16>, 8> scripted_actors(const content::retail::EmiArchive& archive, ByteSpan executable, usize index) {
    std::array<Opt<u16>, 8> result{};
    const auto module = entry(archive, overlay_base);
    Opt<u32> duel_position;
    walk_actors(module, field_header(module, executable, index), [&](usize, ByteSpan row, const FieldGuard&) {
        const auto family = octet(row, 0) >> 4u;
        // The Garr duel replaces the party sprite at the same coordinates with a local battle actor.
        if (index == 85 && family == 6 && octet(row, 1) == 2)
            duel_position = foundation::base::load_le<u32>(row.data() + 4);
        if (family == 0 && duel_position && *duel_position == foundation::base::load_le<u32>(row.data() + 6))
            result[0] = big(row, 1);
        if (family != 7) return;
        const auto slot = octet(row, 16);
        if (slot < result.size() && !result[slot]) result[slot] = big(row, 1);
    });
    return result;
}

void decode_field_actors(const content::retail::EmiArchive& archive, ByteSpan executable, usize index, FieldMap& area) {
    const auto module = entry(archive, overlay_base);
    const auto header = field_header(module, executable, index);
    portals(area, module, header);
    interactions(area, module, header);
    const AreaSprites sprites(archive);
    const auto state = walk_actors(module, header, [&](usize at, ByteSpan row, const FieldGuard& guard) {
        actor(area, module, at, row, guard, header, executable, sprites);
    });
    area.initial_chapter = state.chapter.value_or(1);
    area.last_room = state.last_room;
}

void connect_field_entrances(std::vector<FieldMap>& areas) {
    std::vector<Opt<Vec2>> arrivals(areas.size());
    for (usize source = 0; source < areas.size(); ++source) {
        std::erase_if(areas[source].placements, [&](const Placement& p) {
            if (p.kind != PlacementKind::Warp || p.return_to_previous) return false;
            if (p.value >= areas.size() || !inside(areas[p.value], p.destination)) return true;
            if (p.value != source && !arrivals[p.value]) arrivals[p.value] = p.destination;
            return false;
        });
    }
    for (usize i = 0; i < areas.size(); ++i) {
        if (!arrivals[i]) continue;
        Placement entrance{};
        entrance.kind = PlacementKind::Entrance;
        entrance.position = *arrivals[i];
        areas[i].placements.push_back(std::move(entrance));
    }
}

} // namespace bof3::legacy
