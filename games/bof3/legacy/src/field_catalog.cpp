#include <bof3/compat/cell.hpp>
#include <bof3/compat/render.hpp>
#include <bof3/legacy/retail_tables.hpp>
#include <content/retail/area.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/texture.hpp>
#include <foundation/base/hash.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <exception>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace bof3::legacy {
std::vector<MapQuad> decode_map_geometry(const content::retail::MapLayout& map, ByteSpan executable,
                                         std::vector<u32>& descriptors);
} // namespace bof3::legacy

namespace {

using namespace bof3::legacy;
using namespace content::retail;
using bof3::FieldMap;

constexpr u32 field_upload = 0x0a081000;
constexpr u32 field_palette = 0x80033e00;
constexpr u32 tile_size = 16;
constexpr u32 atlas_columns = 32;

using TextureQuad = std::array<MapUv, 4>;

// The low bits select a regular 16x16 tile, a variable rectangle (0x100..0x700) or a freeform quad (0x800, 11-bit
// index).
TextureQuad tile_uv(const MapBank& bank, u32 descriptor) {
    if ((descriptor & 0x800u) != 0) return bank.quads.at(descriptor & 0x7ffu);

    const u32 index = descriptor & 255u;
    MapRect rect{static_cast<u8>((index % 16u) * tile_size), static_cast<u8>((index / 16u) * tile_size), 15, 15};
    if ((descriptor & 0x700u) != 0) rect = bank.rectangles.at(index);
    const auto right = static_cast<u8>(rect.u + rect.du);
    const auto bottom = static_cast<u8>(rect.v + rect.dv);
    return {{{rect.u, rect.v}, {right, rect.v}, {rect.u, bottom}, {right, bottom}}};
}

MapUv texel(const TextureQuad& quad, u32 orientation, u32 x, u32 y) {
    constexpr u32 edge = tile_size - 1;
    if ((orientation & 1u) != 0) x = edge - x;
    if ((orientation & 2u) != 0) y = edge - y;
    if ((orientation & 4u) != 0) {
        std::swap(x, y);
        y = edge - y;
    }
    const auto sample = [x, y](u32 a, u32 b, u32 c, u32 d) {
        constexpr u32 scale = edge * edge;
        const u32 top = a * (edge - x) + b * x;
        const u32 bottom = c * (edge - x) + d * x;
        return static_cast<u8>((top * (edge - y) + bottom * y + scale / 2) / scale);
    };
    return {sample(quad[0].u, quad[1].u, quad[2].u, quad[3].u), sample(quad[0].v, quad[1].v, quad[2].v, quad[3].v)};
}

// Texture pages span 128 words. SLUS +0xc2830 uses horizontal positions
// measured in eight-bit texels and vertical positions measured in rows.
struct TextureCopy {
    u32 x = 0, y = 0, width = 0, height = 0;
    u32 source_x = 0, source_y = 0;

    bool touches(const MapLayout& map, u32 descriptor) const {
        if (!descriptor) return false;
        const u32 bank = (descriptor >> 28u) & 3u;
        const u32 pixels = descriptor >> 31u ? 4u : 2u;
        const auto quad = tile_uv(map.banks[bank], descriptor);
        const auto [left, right] = std::ranges::minmax(quad, {}, &MapUv::u);
        const auto [top, bottom] = std::ranges::minmax(quad, {}, &MapUv::v);
        return bank * 128 + left.u / pixels < x + width && bank * 128 + right.u / pixels >= x && top.v < y + height &&
               bottom.v >= y;
    }
};

struct PaletteCopy {
    u32 dst_row = 0, dst_sub = 0;
    u32 src_row = 0, src_sub = 0;
};

struct AtlasSlot {
    u32 descriptor;
    TextureCopy copy{};
    std::vector<PaletteCopy> pal_copies{};
};

struct FieldTexture {
    WordGrid image;
    std::vector<u16> palette;

    u32 sample_index(u32 bank, MapUv uv, bool indexed4, const TextureCopy& copy) const {
        const u32 pixels = indexed4 ? 4u : 2u;
        const u32 colors = indexed4 ? 16u : 256u;
        u32 x = bank * 128 + uv.u / pixels;
        u32 y = uv.v;
        // The disc never copies from a region written by another command.
        if (x >= copy.x && x < copy.x + copy.width && y >= copy.y && y < copy.y + copy.height) {
            x = copy.source_x + (x - copy.x);
            y = copy.source_y + (y - copy.y);
        }
        const u32 offset = y * image.width + x;
        const u32 word = image.words.at(offset);
        return (word >> ((uv.u % pixels) * (16u / pixels))) & (colors - 1u);
    }

    u16 sample(u32 bank, u32 clut, MapUv uv, bool indexed4, const TextureCopy& copy,
               Span<const PaletteCopy> pal_copies) const {
        // SLUS +0xbf580 and +0xbf78c select 4-bit textures with bit 31.
        // Their sixteen-color palettes share the first 256-color row.
        const u32 index = sample_index(bank, uv, indexed4, copy);
        const u32 row = indexed4 ? 0u : clut;
        const u32 col = indexed4 ? (clut * 16u + index) : index;
        const u32 sub = col / 16u;
        for (const auto& pal_copy : pal_copies) {
            if (row == pal_copy.dst_row && sub == pal_copy.dst_sub) {
                return palette.at(pal_copy.src_row * 256u + pal_copy.src_sub * 16u + (col % 16u));
            }
        }
        return palette.at(row * 256u + col);
    }

    bool uses_palette_strip(const MapLayout& map, u32 desc, const TextureCopy& copy, u32 dst_row, u32 dst_sub) const {
        if (!desc) return false;
        const bool indexed4 = (desc & 0x80000000u) != 0;
        const u32 clut = (desc >> 24u) & 15u;
        if (indexed4) return dst_row == 0u && dst_sub == clut;
        if (dst_row != clut) return false;
        const u32 bank = (desc >> 28u) & 3u;
        const auto quad = tile_uv(map.banks[bank], desc);
        for (u32 y = 0; y < tile_size; ++y) {
            for (u32 x = 0; x < tile_size; ++x) {
                if (sample_index(bank, texel(quad, desc >> 16u, x, y), false, copy) / 16u == dst_sub) return true;
            }
        }
        return false;
    }
};

TextureCopy texture_copy(const WordGrid& image, u32 target, u32 source) {
    const TextureCopy copy{((target >> 20u) & 15u) * 128 + ((target >> 8u) & 255u) / 2,
                           target & 255u,
                           source >> 24u,
                           ((source >> 16u) & 255u) + 1,
                           ((target >> 16u) & 15u) * 128 + ((source >> 8u) & 255u) / 2,
                           source & 255u};
    if (std::max(copy.x, copy.source_x) + copy.width > image.width ||
        std::max(copy.y, copy.source_y) + copy.height > image.height)
        throw std::runtime_error("field animation outside texture upload");
    return copy;
}

bof3::CellFlags decode_cell_flags(u8 code) noexcept {
    using bof3::CellFlags;
    CellFlags flags = CellFlags::None;
    if (bof3::compat::cell_is_blocked(code)) flags |= CellFlags::Blocked;
    switch (code & 0xf0u) {
    case 0x20u:
        flags |= CellFlags::SplitLayer;
        if ((code & 1u) != 0u) flags |= CellFlags::SplitLayerOdd;
        break;
    case 0x70u:
        flags |= CellFlags::Ledge;
        break;
    case 0x80u:
        flags |= CellFlags::Hazard;
        break;
    case 0xb0u:
        flags |= CellFlags::Ladder;
        for (u8 facing = 0u; facing < 8u; ++facing) {
            if (bof3::compat::ladder_accepts_facing(code, facing)) flags |= bof3::ladder_facing_flag(facing);
        }
        break;
    case 0xc0u:
        flags |= CellFlags::Threshold;
        break;
    default:
        break;
    }
    if (code != 0u && flags == CellFlags::None) flags |= CellFlags::Special;
    return flags;
}

void apply_anim_gate(bof3::TileAnimation& animation, u16 gate) noexcept {
    if (gate == 0x4001u || gate == 0xfc01u) {
        animation.gate_kind = bof3::TileAnimGate::Always;
        return;
    }
    if (gate >= 0x4000u) {
        animation.gate_kind = bof3::TileAnimGate::Disabled;
        return;
    }
    animation.gate_kind = bof3::TileAnimGate::LocalFlag;
    animation.gate_bank = ((gate >> 8u) & 31u) + ((gate & 255u) >> 6u);
    animation.gate_flag = bof3::FieldStory::local_flag(animation.gate_bank, gate & 63u);
    animation.gate_negated = (gate & 0x2000u) != 0u;
}

// SLUS +0xc2830..0xc293c (0x82 VRAM texture copies) and Area_PaletteCycle (0x80 CLUT strip cycles)
// choose the first inclusive cutoff at or after the current phase. Repeated source frames reuse the same atlas slot.
std::vector<AtlasSlot> animated_slots(const MapLayout& map, const FieldTexture& texture,
                                      const std::vector<u32>& descriptors, FieldMap& area) {
    std::vector<AtlasSlot> slots;
    slots.reserve(descriptors.size());
    for (const auto desc : descriptors) slots.push_back({desc});
    const u32 pal_rows = static_cast<u32>(texture.palette.size() / 256u);
    for (const auto& command : map.lists[1]) {
        if (command.opcode == 0x82) {
            const auto& words = command.operands;
            const u32 period = (command.head & 255u) + 1;
            if (words.size() < 3 || words.size() % 2 == 0 || (words[words.size() - 2] >> 24u) + 1 != period)
                throw std::runtime_error("invalid field animation sequence");
            const auto gate = static_cast<u16>(words[0]);
            std::vector<TextureCopy> copies;
            for (usize i = 1; i < words.size(); i += 2) {
                if (i > 1 && (words[i] >> 24u) <= (words[i - 2] >> 24u))
                    throw std::runtime_error("unordered field animation cutoffs");
                copies.push_back(texture_copy(texture.image, words[i], words[i + 1]));
            }
            ankerl::unordered_dense::map<u64, u32> sources;
            for (u32 slot = 0; slot < descriptors.size(); ++slot) {
                const u32 desc = descriptors[slot];
                if (!copies.front().touches(map, desc)) continue;
                bof3::TileAnimation animation{slot, period, {}};
                apply_anim_gate(animation, gate);
                animation.frames.reserve(copies.size());
                for (usize i = 0; i < copies.size(); ++i) {
                    const auto& copy = copies[i];
                    const u64 key = (u64{desc} << 32u) | (copy.source_y * texture.image.width + copy.source_x);
                    const u32 cutoff = words[1 + 2 * i] >> 24u;
                    if (i == 0 && gate == 0x4001) {
                        slots[slot].copy = copy;
                        sources.try_emplace(key, slot);
                        animation.frames.emplace_back(cutoff, slot);
                        continue;
                    }
                    const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
                    if (inserted) {
                        // Keep the expanded atlas within the grid's 16-bit slot range.
                        if (slots.size() > std::numeric_limits<u16>::max())
                            throw std::runtime_error("field animation atlas exceeds grid range");
                        slots.push_back({desc, copy});
                    }
                    animation.frames.emplace_back(cutoff, it->second);
                }
                area.animations.push_back(std::move(animation));
            }
        }
    }

    struct PaletteCycleRule {
        u16 gate = 0x4001u;
        u32 period = 0u;
        u32 dst_row = 0u;
        u32 dst_sub = 0u;
        std::vector<std::pair<u32, PaletteCopy>> frames;
    };
    std::vector<PaletteCycleRule> pal_rules;
    for (const auto& command : map.lists[1]) {
        if (command.opcode != 0x80) continue;
        // Area_PaletteCycle (src/engine/area/map/area_draw_parts.c):
        // VRAM palette row 3 corresponds to row 0 of field_palette (0x80033e00).
        const auto& words = command.operands;
        const u32 period = command.head & 255u;
        if (!period || words.size() < 2) continue;
        const auto gate = static_cast<u16>(words[0]);
        std::vector<std::pair<u32, PaletteCopy>> frames;
        frames.reserve(words.size() - 1);
        bool valid = true;
        for (usize i = 1; i < words.size(); ++i) {
            const u32 w = words[i];
            const u32 cutoff = w >> 24u;
            const u32 raw_sr = (w >> 16u) & 255u;
            const u32 ss = (w >> 12u) & 15u;
            const u32 raw_dr = (w >> 4u) & 255u;
            const u32 ds = w & 15u;
            if (cutoff == 0 || cutoff > period || raw_sr < 3u || raw_dr < 3u) {
                valid = false;
                break;
            }
            const u32 sr = raw_sr - 3u;
            const u32 dr = raw_dr - 3u;
            if (sr >= pal_rows || dr >= pal_rows) {
                valid = false;
                break;
            }
            if (!frames.empty() && cutoff - 1u <= frames.back().first) {
                valid = false;
                break;
            }
            frames.emplace_back(cutoff - 1u, PaletteCopy{dr, ds, sr, ss});
        }
        if (!valid || frames.empty() || frames.back().first + 1u != period) continue;
        const u32 dst_row = frames.front().second.dst_row;
        const u32 dst_sub = frames.front().second.dst_sub;
        pal_rules.push_back(PaletteCycleRule{gate, period, dst_row, dst_sub, std::move(frames)});
    }

    if (!pal_rules.empty()) {
        // Combine all 0x80 rules touching a given tile slot simultaneously so multi-strip
        // CLUT cycles (e.g. area024/area002 lit walls and pit floors) never leave strips black.
        auto clut_strip_hash = [&](u32 row, u32 sub) noexcept -> u64 {
            const usize base = usize{row} * 256u + usize{sub} * 16u;
            if (base + 16u > texture.palette.size()) return 0u;
            return foundation::base::fnv1a64(
                ByteSpan{reinterpret_cast<const byte*>(texture.palette.data() + base), 16u * sizeof(u16)});
        };
        auto eval_rule = [](const PaletteCycleRule& rule, u32 phase) noexcept -> PaletteCopy {
            const u32 p = phase % rule.period;
            for (const auto& [last, copy] : rule.frames) {
                if (p <= last) return copy;
            }
            return rule.frames.back().second;
        };
        auto merge_copy = [](std::vector<PaletteCopy>& list, const PaletteCopy& copy) {
            for (auto& existing : list) {
                if (existing.dst_row == copy.dst_row && existing.dst_sub == copy.dst_sub) {
                    existing = copy;
                    return;
                }
            }
            list.push_back(copy);
        };
        auto hash_slot_copies = [&](u32 desc, const TextureCopy& copy, Span<const PaletteCopy> copies) noexcept -> u64 {
            u64 key = foundation::base::fnv1a64_mix_u64(foundation::base::fnv1a64_offset_basis, desc);
            key = foundation::base::fnv1a64_mix_u64(key, u64{copy.source_y} * texture.image.width + copy.source_x);
            key = foundation::base::fnv1a64_mix_u64(key, copies.size());
            for (const auto& pc : copies) {
                key = foundation::base::fnv1a64_mix_u64(key, (u64{pc.dst_row} << 4u) | pc.dst_sub);
                key = foundation::base::fnv1a64_mix_u64(key, clut_strip_hash(pc.src_row, pc.src_sub));
            }
            return key;
        };

        ankerl::unordered_dense::map<u64, u32> sources;
        const usize base_slot_count = slots.size();
        for (usize slot_idx = 0; slot_idx < base_slot_count; ++slot_idx) {
            const u32 slot = static_cast<u32>(slot_idx);
            const u32 desc = slots[slot].descriptor;
            const TextureCopy slot_copy = slots[slot].copy;
            std::vector<usize> matched;
            for (usize r = 0; r < pal_rules.size(); ++r) {
                if (texture.uses_palette_strip(map, desc, slot_copy, pal_rules[r].dst_row, pal_rules[r].dst_sub)) {
                    matched.push_back(r);
                }
            }
            if (matched.empty()) continue;

            // Group matched rules by gate, running unconditional (0x4001 / 0xfc01) first.
            std::vector<u16> gates;
            for (const usize r : matched) {
                const u16 g = pal_rules[r].gate;
                if (std::ranges::find(gates, g) == gates.end()) gates.push_back(g);
            }
            std::ranges::stable_partition(gates, [](u16 g) { return g == 0x4001u || g == 0xfc01u; });

            for (const u16 gate : gates) {
                const bool unconditional = gate == 0x4001u || gate == 0xfc01u;
                u32 combined_period = 1u;
                for (const usize r : matched) {
                    if (pal_rules[r].gate != gate) continue;
                    const u64 next = std::lcm<u64>(combined_period, pal_rules[r].period);
                    combined_period = static_cast<u32>(std::min<u64>(next, 1024u));
                }
                const std::vector<PaletteCopy> base_copies = slots[slot].pal_copies;
                bof3::TileAnimation animation{slot, combined_period, {}};
                apply_anim_gate(animation, gate);
                for (u32 phase = 0u; phase < combined_period; ++phase) {
                    std::vector<PaletteCopy> combined = base_copies;
                    for (const usize r : matched) {
                        if (pal_rules[r].gate != gate) continue;
                        merge_copy(combined, eval_rule(pal_rules[r], phase));
                    }
                    std::ranges::sort(combined, [](const PaletteCopy& a, const PaletteCopy& b) {
                        return std::pair{a.dst_row, a.dst_sub} < std::pair{b.dst_row, b.dst_sub};
                    });
                    const u64 key = hash_slot_copies(desc, slot_copy, combined);
                    u32 target_slot = slot;
                    if (phase == 0u && unconditional && slots[slot].pal_copies.empty()) {
                        slots[slot].pal_copies = std::move(combined);
                        sources.try_emplace(key, slot);
                    } else {
                        const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
                        if (inserted) {
                            if (slots.size() > std::numeric_limits<u16>::max())
                                throw std::runtime_error("field animation atlas exceeds grid range");
                            slots.push_back({desc, slot_copy, std::move(combined)});
                        }
                        target_slot = it->second;
                    }
                    if (!animation.frames.empty() && animation.frames.back().second == target_slot) {
                        animation.frames.back().first = phase;
                    } else {
                        animation.frames.emplace_back(phase, target_slot);
                    }
                }
                if (animation.frames.size() > 1u || !unconditional ||
                    (!animation.frames.empty() && animation.frames.front().second != slot)) {
                    area.animations.push_back(std::move(animation));
                }
            }
        }
    }
    return slots;
}

// Bake once at load time. The host needs only RGBA8 and the grid of atlas slots.
u32 bake_tile(const MapLayout& map, const FieldTexture& texture, FieldMap& area, usize slot, const AtlasSlot& source) {
    const u32 desc = source.descriptor;
    if (desc == 0) return 0;
    const u32 bank = (desc >> 28u) & 3u;
    const u32 clut = (desc >> 24u) & 15u;
    const bool indexed4 = (desc & 0x80000000u) != 0;
    const u32 light = (desc >> 16u) & 0xf8u;
    const bool semi = ((desc >> 15u) & 1u) != 0;
    const u32 abr = (desc >> 12u) & 3u;
    const auto quad = tile_uv(map.banks[bank], desc);
    const usize start = ((slot / atlas_columns) * area.atlas_width + slot % atlas_columns) * tile_size;
    std::array<u32, 3> sum{};
    u32 count = 0;
    for (u32 y = 0; y < tile_size; ++y) {
        for (u32 x = 0; x < tile_size; ++x) {
            const u16 color =
                texture.sample(bank, clut, texel(quad, desc >> 16u, x, y), indexed4, source.copy, source.pal_copies);
            const auto px = bof3::compat::decode_ps1_tile_pixel(color, light, semi, abr);
            if (px.a == 0u) continue;
            const usize pixel = (start + y * area.atlas_width + x) * 4;
            area.atlas[pixel + 0] = static_cast<byte>(px.r);
            area.atlas[pixel + 1] = static_cast<byte>(px.g);
            area.atlas[pixel + 2] = static_cast<byte>(px.b);
            area.atlas[pixel + 3] = static_cast<byte>(px.a);
            sum[0] += px.r;
            sum[1] += px.g;
            sum[2] += px.b;
            ++count;
        }
    }
    if (count == 0) return 0;
    return 0xff000000u | (sum[0] / count) | ((sum[1] / count) << 8u) | ((sum[2] / count) << 16u);
}

bool descriptor_valid(const MapLayout& map, u32 desc) noexcept {
    if (desc == 0u) return true;
    const u32 bank_idx = (desc >> 28u) & 3u;
    const auto& bank = map.banks[bank_idx];
    if ((desc & 0x800u) != 0u) return (desc & 0x7ffu) < bank.quads.size();
    if ((desc & 0x700u) != 0u) return (desc & 255u) < bank.rectangles.size();
    return true;
}

// Decodes retail Area_ApplyCellPatches object lists into conditional floor, corner, and walkability overrides.
void decode_cell_patches(const MapLayout& layout, std::vector<u32>& descriptors, FieldMap& area) {
    if (layout.objects.empty() || layout.tiles.empty()) return;
    ankerl::unordered_dense::map<u32, u16> descriptor_slots;
    descriptor_slots.reserve(descriptors.size());
    for (usize i = 0; i < descriptors.size() && i <= std::numeric_limits<u16>::max(); ++i) {
        descriptor_slots.try_emplace(descriptors[i], static_cast<u16>(i));
    }
    const auto intern_descriptor = [&](u32 desc) -> Opt<u16> {
        if (desc == 0u) return u16{0u};
        if (!descriptor_valid(layout, desc)) return std::nullopt;
        if (const auto it = descriptor_slots.find(desc); it != descriptor_slots.end()) return it->second;
        if (descriptors.size() >= std::numeric_limits<u16>::max()) return std::nullopt;
        const auto slot = static_cast<u16>(descriptors.size());
        descriptors.push_back(desc);
        descriptor_slots.emplace(desc, slot);
        return slot;
    };

    for (const auto& object : layout.objects) {
        ankerl::unordered_dense::map<u16, usize> cell_to_patch;
        const auto get_or_create_patch = [&](u8 col, u8 row) -> bof3::CellPatch& {
            const u16 key = static_cast<u16>((u16{row} << 8u) | col);
            if (const auto it = cell_to_patch.find(key); it != cell_to_patch.end()) {
                return area.cell_patches[it->second];
            }
            const usize tile_idx = usize{row} * layout.width + col;
            const auto& base = layout.tiles[tile_idx];
            bof3::CellPatch patch{};
            patch.x = col;
            patch.y = row;
            patch.gate = object.tag;
            patch.grid = base.grid < descriptors.size() ? base.grid : 0u;
            patch.code = base.code;
            patch.flags = decode_cell_flags(base.code);
            patch.corners = {static_cast<f32>(base.corners[0]) / 16.0f, static_cast<f32>(base.corners[1]) / 16.0f,
                             static_cast<f32>(base.corners[2]) / 16.0f, static_cast<f32>(base.corners[3]) / 16.0f};
            cell_to_patch.emplace(key, area.cell_patches.size());
            area.cell_patches.push_back(patch);
            return area.cell_patches.back();
        };

        const auto& words = object.words;
        usize i = 0;
        while (i < words.size()) {
            const u32 head = words[i];
            const u8 row = static_cast<u8>(head & 0xffu);
            const u8 col = static_cast<u8>((head >> 8u) & 0xffu);
            const u8 kind = static_cast<u8>(head >> 24u);
            const bool in_bounds = col < layout.width && row < layout.height;
            switch (kind) {
            case 0u:
                if (i + 2u >= words.size()) {
                    i = words.size();
                    break;
                }
                if (in_bounds && ((head >> 16u) & 0xfu) == 0u) {
                    if (const auto slot = intern_descriptor(words[i + 2u])) {
                        get_or_create_patch(col, row).grid = *slot;
                    }
                }
                i += 3u;
                break;
            case 1u:
                if (i + 1u >= words.size()) {
                    i = words.size();
                    break;
                }
                i += 2u;
                break;
            case 2u:
                if (i + 2u >= words.size()) {
                    i = words.size();
                    break;
                }
                if (in_bounds) {
                    const u32 packed = words[i + 2u];
                    auto& patch = get_or_create_patch(col, row);
                    patch.corners = {
                        static_cast<f32>(static_cast<i8>(packed & 0xffu)) / 16.0f,
                        static_cast<f32>(static_cast<i8>((packed >> 8u) & 0xffu)) / 16.0f,
                        static_cast<f32>(static_cast<i8>((packed >> 16u) & 0xffu)) / 16.0f,
                        static_cast<f32>(static_cast<i8>((packed >> 24u) & 0xffu)) / 16.0f,
                    };
                    patch.has_corners = true;
                }
                i += 3u;
                break;
            default:
                if (i + 1u >= words.size()) {
                    i = words.size();
                    break;
                }
                if (in_bounds) {
                    const u8 patched_code = static_cast<u8>((words[i + 1u] >> 16u) & 0xffu);
                    auto& patch = get_or_create_patch(col, row);
                    patch.code = patched_code;
                    patch.flags = decode_cell_flags(patched_code);
                }
                i += 2u;
                break;
            }
        }
    }
}

FieldTexture decode_terrain(const EmiArchive& archive, ByteSpan executable, FieldMap& area) {
    const auto map = parse_area(entry(archive, usa_addresses.map));
    const auto& layout = map.layout();
    FieldTexture texture{parse_texture(field_upload, entry(archive, field_upload, 3)).image,
                         parse_palette(field_palette, entry(archive, field_palette)).colors};
    area.width = layout.width;
    area.height = layout.height;
    area.decoded_cell_count = static_cast<u32>(layout.cells.size());
    const u16 bg = layout.colors[0];
    const f32 bg_r = static_cast<f32>(bg & 31u) / 31.0f;
    const f32 bg_g = static_cast<f32>((bg >> 5u) & 31u) / 31.0f;
    const f32 bg_b = static_cast<f32>((bg >> 10u) & 31u) / 31.0f;
    area.clear_color = Vec4{bg_r, bg_g, bg_b, 1.0f};
    auto descriptors = layout.descriptors;
    area.geometry = decode_map_geometry(layout, executable, descriptors);
    decode_cell_patches(layout, descriptors, area);
    const auto slots = animated_slots(layout, texture, descriptors, area);
    area.atlas_width = atlas_columns * tile_size;
    area.atlas_height = static_cast<u32>((slots.size() + atlas_columns - 1) / atlas_columns) * tile_size;
    area.atlas.resize(usize{area.atlas_width} * area.atlas_height * 4);
    area.tile_blend.resize(slots.size(), 0u);
    std::vector<u32> colors(slots.size());
    for (usize i = 0; i < colors.size(); ++i) {
        const u32 desc = slots[i].descriptor;
        const u8 semi = static_cast<u8>((desc >> 15u) & 1u);
        const u8 abr = static_cast<u8>((desc >> 12u) & 3u);
        area.tile_blend[i] = static_cast<u8>(semi | (abr << 1u));
        colors[i] = bake_tile(layout, texture, area, i, slots[i]);
    }

    area.tiles.reserve(layout.tiles.size());
    area.corner_heights.reserve(layout.tiles.size());
    area.cell_flags.reserve(layout.tiles.size());
    area.grid.reserve(layout.tiles.size());
    area.colors.reserve(layout.tiles.size());
    for (const auto& tile : layout.tiles) {
        const auto flags = decode_cell_flags(tile.code);
        area.tiles.push_back(bof3::has_flag(flags, bof3::CellFlags::Blocked) ? 1u : 0u);
        area.cell_flags.push_back(flags);
        area.grid.push_back(tile.grid);
        area.corner_heights.push_back(
            {static_cast<f32>(tile.corners[0]) / 16.0f, static_cast<f32>(tile.corners[1]) / 16.0f,
             static_cast<f32>(tile.corners[2]) / 16.0f, static_cast<f32>(tile.corners[3]) / 16.0f});
        area.colors.push_back(colors.at(tile.grid));
    }
    if (!layout.heights.empty()) {
        area.lifted_corner_heights.reserve(layout.tiles.size());
        for (usize i = 0; i < layout.tiles.size(); ++i) {
            const i32 lift = i < layout.heights.size() ? static_cast<i8>(std::to_integer<u8>(layout.heights[i])) : 0;
            const auto& tc = layout.tiles[i].corners;
            area.lifted_corner_heights.push_back({static_cast<f32>(static_cast<i8>(tc[0] + lift)) / 16.0f,
                                                  static_cast<f32>(static_cast<i8>(tc[1] + lift)) / 16.0f,
                                                  static_cast<f32>(static_cast<i8>(tc[2] + lift)) / 16.0f,
                                                  static_cast<f32>(static_cast<i8>(tc[3] + lift)) / 16.0f});
        }
    }
    return texture;
}

void decode_units(const EmiArchive& archive, ByteSpan battle, FieldMap& area) {
    const auto block = parse_encounters(entry(archive, usa_addresses.encounters));
    std::array<Opt<u32>, std::tuple_size_v<decltype(block.enemies)>> indices{};
    for (usize i = 0; i < block.enemies.size(); ++i) {
        const auto& enemy = block.enemies[i];
        if (enemy.hp == 0) continue;
        indices[i] = static_cast<u32>(area.units.size());
        area.units.push_back(decode_enemy(enemy, battle));
    }
    for (usize slot = 0; slot < block.encounters.size(); ++slot) {
        const auto& encounter = block.encounters[slot];
        std::vector<u32> formation;
        for (u8 index : encounter.enemies) {
            if (index != 255 && indices.at(index)) formation.push_back(*indices[index]);
        }
        // A populated zero-rate group is selected by a script, including repeated enemy slots.
        if (formation.empty()) continue;
        if (encounter.rate == 0) {
            area.scripted_slots.push_back(static_cast<u32>(slot));
            area.scripted_formations.push_back(std::move(formation));
        } else {
            area.formations.push_back(std::move(formation));
            area.formation_weights.push_back(encounter.rate);
        }
    }
}

FieldMap decode_area(const DiscCueReader& disc, const DiscFileEntry& file, ByteSpan executable, ByteSpan battle,
                     usize index) {
    const auto archive = read_archive(disc, file.path);
    FieldMap area;
    area.area_id = std::filesystem::path(file.path).stem().string();
    const auto texture = decode_terrain(archive, executable, area);
    decode_units(archive, battle, area);
    area.messages = decode_field_messages(archive, &area.message_choices);
    decode_music_zones(executable, index, area);
    decode_field_actors(archive, executable, index, texture.image, texture.palette, area);
    return area;
}

std::vector<FieldMap> field_catalog(const DiscCueReader& disc) {
    auto files = disc.list_files(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) {
        return !std::filesystem::path(f.path).filename().string().starts_with("area");
    });
    if (files.empty()) throw std::runtime_error("no field archives found");
    std::ranges::sort(files, {}, &DiscFileEntry::path);

    const auto battle_archive = read_archive(disc, "bin/battle/battle.emi");
    const auto battle = entry(battle_archive, usa_addresses.modules[0]);
    const auto executable = disc.read_file("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    std::vector<FieldMap> areas(files.size());
    std::vector<std::exception_ptr> errors(files.size());
    engine::core::JobSystem jobs(3);
    jobs.parallel_for(static_cast<u32>(files.size()), 2u, [&](u32 begin, u32 end, u32) {
        for (u32 i = begin; i < end; ++i) {
            try {
                areas[i] = decode_area(disc, files[i], *executable, battle, i);
            } catch (...) {
                errors[i] = std::current_exception();
            }
        }
    });
    for (usize i = 0; i < files.size(); ++i) {
        if (!errors[i]) continue;
        try {
            std::rethrow_exception(errors[i]);
        } catch (const std::exception& e) {
            throw std::runtime_error(files[i].path + ": " + e.what());
        }
    }
    connect_field_entrances(areas);
    return areas;
}

} // namespace

namespace bof3::legacy {
std::vector<bof3::FieldMap> load_areas(const DiscCueReader& disc) {
    return field_catalog(disc);
}
} // namespace bof3::legacy

extern "C" bool engine_load_areas(const char* source, std::vector<bof3::FieldMap>* areas, engine::core::Str* error) {
    return bof3::legacy::load_catalog(source, areas, error, field_catalog);
}
