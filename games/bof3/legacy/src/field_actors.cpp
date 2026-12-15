#include <bof3/compat/render.hpp>
#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include "area_sprites.hpp"
#include "field_conditions.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <stdexcept>

namespace bof3::legacy {
namespace {

using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u32 overlay_base = content::retail::usa_addresses.modules[6];
constexpr u32 panel_block_base = 0x80117000u; // PSX_ARENA_MAP_BUNDLE + 0x13000
constexpr u32 panel_data_base = 0x80117004u;  // AREA_PANEL_BASE
constexpr usize area_directory = 0xe9974;     // SLUS_004.22, including EXE header.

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
            if (category != 1 && category != 2) continue;
            spot.kind = PlacementKind::Actor;
            spot.talk_ref = static_cast<u16>((little(row, 4) & 0xfffu) | (category == 2 ? 0x8000u : 0u));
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
        // Def-row actors reference area-defined 3D PanelPiece models rather than 2D AreaSprites entries.
        const Vec2 pos{coordinate(2), coordinate(4)};
        if (!inside(area, pos) || pos == Vec2{}) return;
        const u16 talk_ref = big(row, 12);
        Placement prop{};
        prop.position = pos;
        prop.id = static_cast<u32>(offset);
        prop.guard = guard;
        prop.value = octet(row, 9);
        prop.direction = static_cast<u8>(octet(row, 0) & 7u);
        prop.facing_left = prop.direction >= 5u;
        if (prop.value < area.models.size() && !area.models[prop.value].quads.empty()) {
            prop.model_index = prop.value;
        }
        const bool talks = talk_ref != 0xffffu;
        prop.talk_ref = talk_ref;
        if (family == 11u && !talks && !prop.model_index) return;
        prop.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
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
        const u16 talk_ref = big(row, 12);
        const Vec2 pos{coordinate(5), coordinate(7)};
        if (talk_ref == 0xffffu || !inside(area, pos) || pos == Vec2{}) return;
        Placement npc{};
        npc.kind = PlacementKind::Actor;
        npc.position = pos;
        npc.id = static_cast<u32>(offset);
        npc.guard = guard;
        npc.sprite = 0x10000u | octet(row, 1);
        npc.facing_left = (octet(row, 0) & 7u) >= 5;
        npc.talk_ref = talk_ref;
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
    const u16 talk_ref = family < 8 ? big(row, x + 7) : 0xffffu;
    npc.talk_ref = talk_ref;
    npc.kind = talk_ref != 0xffffu ? PlacementKind::Actor : PlacementKind::Decoration;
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

usize header_offset(ByteSpan executable, usize index) {
    return offset_of(region(executable, area_directory + index * 4, 4), 0);
}

ByteSpan field_header(ByteSpan module, ByteSpan executable, usize index) {
    return region(module, header_offset(executable, index), 68);
}

ByteSpan optional_entry(const content::retail::EmiArchive& archive, u32 address, u16 type = 0) {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    return {};
}

// Decodes all 3D AreaDefRow / PanelPiece models in the area overlay (or optional 0x80117000 panel block).
void decode_area_models(const content::retail::EmiArchive& archive, ByteSpan module, ByteSpan header, usize hdr_off,
                        const content::retail::WordGrid& stage_texture, Span<const u16> stage_palette, FieldMap& area) {
    const usize def_rows_off = offset_of(header, 8);
    if (def_rows_off == 0 || def_rows_off + 8 > module.size()) return;

    usize min_end = module.size();
    if (hdr_off > def_rows_off) min_end = std::min(min_end, hdr_off);
    constexpr auto ptr_offsets = std::to_array<usize>({0, 4, 12, 16, 20, 24, 28, 32, 36, 40, 44, 52, 56, 60, 64});
    for (const usize po : ptr_offsets) {
        const u32 addr = foundation::base::load_le<u32>(header.data() + po);
        if (addr > overlay_base + def_rows_off && addr < overlay_base + module.size()) {
            min_end = std::min(min_end, static_cast<usize>(addr - overlay_base));
        }
    }

    const ByteSpan panel_block = optional_entry(archive, panel_block_base, 0);

    struct RawQuad {
        u32 model_idx = 0u;
        u32 quad_idx = 0u;
        u32 tex_key = 0u;
        std::array<u8, 4> u{};
        std::array<u8, 4> v{};
    };
    struct TexBounds {
        u32 min_u = 255u;
        u32 min_v = 255u;
        u32 max_u = 0u;
        u32 max_v = 0u;
        u32 clut = 0u;
        bool semi = false;
        u8 abr = 0u;
        u32 tex_index = 0u;
    };

    std::vector<RawQuad> raw_quads;
    ankerl::unordered_dense::map<u32, TexBounds> tex_map;

    for (usize off = def_rows_off; off + 8 <= min_end; off += 8) {
        const u8 count = static_cast<u8>(octet(module, off + 0));
        const u8 sort_bias = static_cast<u8>(octet(module, off + 1));
        const u8 flags = static_cast<u8>(octet(module, off + 3));
        const u32 quads_addr = foundation::base::load_le<u32>(module.data() + off + 4);
        if (count == 0u || quads_addr == 0u) break;

        const usize byte_len = usize{count} * 40u;
        ByteSpan quad_bytes;
        if (quads_addr >= overlay_base && static_cast<usize>(quads_addr - overlay_base) + byte_len <= module.size()) {
            quad_bytes = module.subspan(static_cast<usize>(quads_addr - overlay_base), byte_len);
        } else if (!panel_block.empty() && quads_addr >= panel_data_base &&
                   static_cast<usize>(quads_addr - panel_block_base) + byte_len <= panel_block.size()) {
            quad_bytes = panel_block.subspan(static_cast<usize>(quads_addr - panel_block_base), byte_len);
        } else {
            break;
        }

        const bool semi = (flags & 0x40u) != 0u;
        const u8 abr = semi ? static_cast<u8>(flags & 0x03u) : 0u;
        const bool lit = (flags & 0x80u) != 0u;
        const u32 model_idx = static_cast<u32>(area.models.size());
        bof3::AreaModel model{};
        model.semi_transparent = semi;
        model.abr = abr;
        model.lit = lit;
        model.sort_bias = sort_bias;
        model.quads.reserve(count);

        for (u32 qi = 0u; qi < count; ++qi) {
            const byte* panel = quad_bytes.data() + usize{qi} * 40u;
            const auto clut_raw = static_cast<i16>(foundation::base::load_le<u16>(panel));
            if (clut_raw < 0) continue;
            const auto clut = static_cast<u32>(clut_raw);
            if ((usize{clut} + 1u) * 16u > stage_palette.size()) continue;

            const auto load_s16 = [&](usize at) -> f32 {
                return static_cast<f32>(static_cast<i16>(foundation::base::load_le<u16>(panel + at)));
            };
            bof3::AreaModelQuad quad{};
            for (usize j = 0; j < 4; ++j) {
                const f32 x = load_s16(2u + 6u * j) / 128.0f;
                const f32 y = load_s16(4u + 6u * j) / 128.0f;
                const f32 z = load_s16(6u + 6u * j) / 128.0f;
                quad.vertices[j] = Vec3{x, -z, y};
            }
            const Vec3 raw_n{load_s16(26u), -load_s16(30u), load_s16(28u)};
            const f32 nlen = std::sqrt(raw_n.x * raw_n.x + raw_n.y * raw_n.y + raw_n.z * raw_n.z);
            if (nlen > 1e-4f) quad.normal = raw_n / nlen;

            const u32 tex_key = (clut << 4u) | (semi ? 8u : 0u) | (u32{abr} & 3u);
            auto& bounds = tex_map[tex_key];
            if (bounds.max_u < bounds.min_u) {
                bounds.clut = clut;
                bounds.semi = semi;
                bounds.abr = abr;
            }
            RawQuad rq{model_idx, static_cast<u32>(model.quads.size()), tex_key, {}, {}};
            for (usize j = 0; j < 4; ++j) {
                const u8 u = std::to_integer<u8>(panel[32u + 2u * j]);
                const u8 v = std::to_integer<u8>(panel[33u + 2u * j]);
                rq.u[j] = u;
                rq.v[j] = v;
                bounds.min_u = std::min<u32>(bounds.min_u, u);
                bounds.min_v = std::min<u32>(bounds.min_v, v);
                bounds.max_u = std::max<u32>(bounds.max_u, u);
                bounds.max_v = std::max<u32>(bounds.max_v, v);
            }
            model.quads.push_back(quad);
            raw_quads.push_back(rq);
        }
        area.models.push_back(std::move(model));
    }

    if (tex_map.empty() || stage_texture.width < 384u || stage_texture.height == 0u) return;

    area.model_textures.reserve(tex_map.size());
    for (auto& [key, b] : tex_map) {
        b.tex_index = static_cast<u32>(area.model_textures.size());
        const u32 w = b.max_u - b.min_u + 1u;
        const u32 h = b.max_v - b.min_v + 1u;
        engine::sim::RenderImage img{};
        img.width = w;
        img.height = h;
        img.rgba.resize(usize{w} * h * 4u, byte{0});
        for (u32 py = 0u; py < h; ++py) {
            const u32 v = b.min_v + py;
            if (v >= stage_texture.height) continue;
            for (u32 px = 0u; px < w; ++px) {
                const u32 u = b.min_u + px;
                // PanelPiece textures live in 4-bit VRAM bank 3 at (704, 256) = word offset 384.
                const u32 word_x = 384u + (u / 4u);
                if (word_x >= stage_texture.width) continue;
                const u32 word = stage_texture.words[usize{v} * stage_texture.width + word_x];
                const u32 idx = (word >> ((u % 4u) * 4u)) & 15u;
                const u16 color = stage_palette[usize{b.clut} * 16u + idx];
                const auto dec = bof3::compat::decode_ps1_tile_pixel(color, 128u, b.semi, b.abr);
                if (dec.a == 0u) continue;
                const usize dst = (usize{py} * w + px) * 4u;
                img.rgba[dst + 0u] = static_cast<byte>(dec.r);
                img.rgba[dst + 1u] = static_cast<byte>(dec.g);
                img.rgba[dst + 2u] = static_cast<byte>(dec.b);
                img.rgba[dst + 3u] = static_cast<byte>(dec.a);
            }
        }
        area.model_textures.push_back(std::move(img));
    }

    for (const auto& rq : raw_quads) {
        const auto& b = tex_map.at(rq.tex_key);
        auto& quad = area.models[rq.model_idx].quads[rq.quad_idx];
        quad.texture = b.tex_index;
        for (usize j = 0; j < 4; ++j) {
            quad.uv[j] = Vec2{static_cast<f32>(rq.u[j] - b.min_u) + 0.5f, static_cast<f32>(rq.v[j] - b.min_v) + 0.5f};
        }
    }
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

void decode_field_actors(const content::retail::EmiArchive& archive, ByteSpan executable, usize index,
                         const content::retail::WordGrid& stage_texture, Span<const u16> stage_palette,
                         FieldMap& area) {
    const auto module = entry(archive, overlay_base);
    const usize hdr_off = header_offset(executable, index);
    const auto header = region(module, hdr_off, 68);
    decode_area_models(archive, module, header, hdr_off, stage_texture, stage_palette, area);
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
