#include <engine/base/hash.hpp>

#include "field_tile_bake.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace bof3::importer::field_bake {
namespace {

using namespace bof3::retail;

struct PaletteCycleRule {
    u16 gate = 0x4001u;
    u32 period = 0u;
    u32 dst_row = 0u;
    u32 dst_sub = 0u;
    std::vector<std::pair<u32, PaletteCopy>> frames;
};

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

bool is_unconditional_gate(u16 gate) noexcept {
    return gate == 0x4001u || gate == 0xfc01u;
}

void push_atlas_slot(std::vector<AtlasSlot>& slots, AtlasSlot slot) {
    // Keep the expanded atlas within the grid's 16-bit slot range.
    if (slots.size() > std::numeric_limits<u16>::max()) {
        throw std::runtime_error("field animation atlas exceeds grid range");
    }
    slots.push_back(std::move(slot));
}

void append_vram_copy_command(const MapLayout& map, const FieldTexture& texture, const std::vector<u32>& descriptors,
                              const MapCommand& command, std::vector<AtlasSlot>& slots, bof3::FieldMap& area) {
    const auto& words = command.operands;
    const u32 period = (command.head & 255u) + 1u;
    if (words.size() < 3u || words.size() % 2u == 0u || (words[words.size() - 2u] >> 24u) + 1u != period) {
        throw std::runtime_error("invalid field animation sequence");
    }
    const auto gate = static_cast<u16>(words[0]);
    std::vector<TextureCopy> copies;
    for (usize i = 1u; i < words.size(); i += 2u) {
        if (i > 1u && (words[i] >> 24u) <= (words[i - 2u] >> 24u)) {
            throw std::runtime_error("unordered field animation cutoffs");
        }
        copies.push_back(texture_copy(texture.image, words[i], words[i + 1u]));
    }
    ankerl::unordered_dense::map<u64, u32> sources;
    for (u32 slot = 0u; slot < descriptors.size(); ++slot) {
        const u32 desc = descriptors[slot];
        if (!copies.front().touches(map, desc)) continue;
        bof3::TileAnimation animation{slot, period, {}};
        apply_anim_gate(animation, gate);
        animation.frames.reserve(copies.size());
        for (usize i = 0u; i < copies.size(); ++i) {
            const auto& copy = copies[i];
            const u64 key = (u64{desc} << 32u) | (copy.source_y * texture.image.width + copy.source_x);
            const u32 cutoff = words[1u + 2u * i] >> 24u;
            if (i == 0u && gate == 0x4001u) {
                slots[slot].copy = copy;
                sources.try_emplace(key, slot);
                animation.frames.emplace_back(cutoff, slot);
                continue;
            }
            const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
            if (inserted) {
                push_atlas_slot(slots, AtlasSlot{desc, copy});
            }
            animation.frames.emplace_back(cutoff, it->second);
        }
        area.animations.push_back(std::move(animation));
    }
}

void decode_vram_copy_animations(const MapLayout& map, const FieldTexture& texture, const std::vector<u32>& descriptors,
                                 std::vector<AtlasSlot>& slots, bof3::FieldMap& area) {
    for (const auto& command : map.lists[1]) {
        if (command.opcode == 0x82u) {
            append_vram_copy_command(map, texture, descriptors, command, slots, area);
        }
    }
}

Opt<PaletteCycleRule> parse_palette_rule(const MapCommand& command, u32 pal_rows) {
    // Area_PaletteCycle (src/engine/area/map/area_draw_parts.c):
    // VRAM palette row 3 corresponds to row 0 of field_palette (0x80033e00).
    const auto& words = command.operands;
    const u32 period = command.head & 255u;
    if (!period || words.size() < 2u) return std::nullopt;
    const auto gate = static_cast<u16>(words[0]);
    std::vector<std::pair<u32, PaletteCopy>> frames;
    frames.reserve(words.size() - 1u);
    for (usize i = 1u; i < words.size(); ++i) {
        const u32 w = words[i];
        const u32 cutoff = w >> 24u;
        const u32 raw_sr = (w >> 16u) & 255u;
        const u32 ss = (w >> 12u) & 15u;
        const u32 raw_dr = (w >> 4u) & 255u;
        const u32 ds = w & 15u;
        if (cutoff == 0u || cutoff > period || raw_sr < 3u || raw_dr < 3u) return std::nullopt;
        const u32 sr = raw_sr - 3u;
        const u32 dr = raw_dr - 3u;
        if (sr >= pal_rows || dr >= pal_rows) return std::nullopt;
        if (!frames.empty() && cutoff - 1u <= frames.back().first) return std::nullopt;
        frames.emplace_back(cutoff - 1u, PaletteCopy{dr, ds, sr, ss});
    }
    if (frames.empty() || frames.back().first + 1u != period) return std::nullopt;
    return PaletteCycleRule{gate, period, frames.front().second.dst_row, frames.front().second.dst_sub,
                            std::move(frames)};
}

std::vector<PaletteCycleRule> parse_palette_cycle_rules(const MapLayout& map, u32 pal_rows) {
    std::vector<PaletteCycleRule> pal_rules;
    for (const auto& command : map.lists[1]) {
        if (command.opcode != 0x80u) continue;
        if (auto rule = parse_palette_rule(command, pal_rows)) {
            pal_rules.push_back(std::move(*rule));
        }
    }
    return pal_rules;
}

u64 clut_strip_hash(const FieldTexture& texture, u32 row, u32 sub) noexcept {
    const usize base = usize{row} * 256u + usize{sub} * 16u;
    if (base + 16u > texture.palette.size()) return 0u;
    return core::fnv1a64(ByteSpan{reinterpret_cast<const byte*>(texture.palette.data() + base), 16u * sizeof(u16)});
}

PaletteCopy eval_palette_rule(const PaletteCycleRule& rule, u32 phase) noexcept {
    const u32 p = phase % rule.period;
    for (const auto& [last, copy] : rule.frames) {
        if (p <= last) return copy;
    }
    return rule.frames.back().second;
}

void merge_palette_copy(std::vector<PaletteCopy>& list, const PaletteCopy& copy) {
    for (auto& existing : list) {
        if (existing.dst_row == copy.dst_row && existing.dst_sub == copy.dst_sub) {
            existing = copy;
            return;
        }
    }
    list.push_back(copy);
}

u64 hash_slot_copies(const FieldTexture& texture, u32 desc, const TextureCopy& copy,
                     Span<const PaletteCopy> copies) noexcept {
    u64 key = core::fnv1a64_mix_u64(core::fnv1a64_offset_basis, desc);
    key = core::fnv1a64_mix_u64(key, u64{copy.source_y} * texture.image.width + copy.source_x);
    key = core::fnv1a64_mix_u64(key, copies.size());
    for (const auto& pc : copies) {
        key = core::fnv1a64_mix_u64(key, (u64{pc.dst_row} << 4u) | pc.dst_sub);
        key = core::fnv1a64_mix_u64(key, clut_strip_hash(texture, pc.src_row, pc.src_sub));
    }
    return key;
}

u32 compute_combined_period(Span<const PaletteCycleRule> rules, Span<const usize> matched, u16 gate) noexcept {
    u32 combined_period = 1u;
    for (const usize r : matched) {
        if (rules[r].gate != gate) continue;
        const u64 next = std::lcm<u64>(combined_period, rules[r].period);
        combined_period = static_cast<u32>(std::min<u64>(next, 1024u));
    }
    return combined_period;
}

void apply_palette_cycle_for_gate(const FieldTexture& texture, Span<const PaletteCycleRule> pal_rules,
                                  Span<const usize> matched, u32 slot, u16 gate,
                                  ankerl::unordered_dense::map<u64, u32>& sources, std::vector<AtlasSlot>& slots,
                                  bof3::FieldMap& area) {
    const bool unconditional = is_unconditional_gate(gate);
    const u32 desc = slots[slot].descriptor;
    const TextureCopy slot_copy = slots[slot].copy;
    const u32 combined_period = compute_combined_period(pal_rules, matched, gate);
    const std::vector<PaletteCopy> base_copies = slots[slot].pal_copies;
    bof3::TileAnimation animation{slot, combined_period, {}};
    apply_anim_gate(animation, gate);

    for (u32 phase = 0u; phase < combined_period; ++phase) {
        std::vector<PaletteCopy> combined = base_copies;
        for (const usize r : matched) {
            if (pal_rules[r].gate == gate) {
                merge_palette_copy(combined, eval_palette_rule(pal_rules[r], phase));
            }
        }
        std::ranges::sort(combined, [](const PaletteCopy& a, const PaletteCopy& b) {
            return std::pair{a.dst_row, a.dst_sub} < std::pair{b.dst_row, b.dst_sub};
        });
        const u64 key = hash_slot_copies(texture, desc, slot_copy, combined);
        u32 target_slot = slot;
        if (phase == 0u && unconditional && slots[slot].pal_copies.empty()) {
            slots[slot].pal_copies = std::move(combined);
            sources.try_emplace(key, slot);
        } else {
            const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
            if (inserted) {
                push_atlas_slot(slots, AtlasSlot{desc, slot_copy, std::move(combined)});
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

void apply_palette_cycle_animations(const MapLayout& map, const FieldTexture& texture,
                                    Span<const PaletteCycleRule> pal_rules, std::vector<AtlasSlot>& slots,
                                    bof3::FieldMap& area) {
    // Combine all 0x80 rules touching a given tile slot simultaneously so multi-strip
    // CLUT cycles (e.g. area024/area002 lit walls and pit floors) never leave strips black.
    ankerl::unordered_dense::map<u64, u32> sources;
    const usize base_slot_count = slots.size();
    for (usize slot_idx = 0u; slot_idx < base_slot_count; ++slot_idx) {
        const auto slot = static_cast<u32>(slot_idx);
        const u32 desc = slots[slot].descriptor;
        const TextureCopy slot_copy = slots[slot].copy;
        std::vector<usize> matched;
        for (usize r = 0u; r < pal_rules.size(); ++r) {
            if (texture.uses_palette_strip(map, desc, slot_copy, pal_rules[r].dst_row, pal_rules[r].dst_sub)) {
                matched.push_back(r);
            }
        }
        if (matched.empty()) continue;

        // Group matched rules by gate, running unconditional (0x4001 / 0xfc01) first.
        std::vector<u16> gates;
        for (const usize r : matched) {
            if (std::ranges::find(gates, pal_rules[r].gate) == gates.end()) {
                gates.push_back(pal_rules[r].gate);
            }
        }
        std::ranges::stable_partition(gates, is_unconditional_gate);
        for (const u16 gate : gates) {
            apply_palette_cycle_for_gate(texture, pal_rules, matched, slot, gate, sources, slots, area);
        }
    }
}

} // namespace

// SLUS +0xc2830..0xc293c (0x82 VRAM texture copies) and Area_PaletteCycle (0x80 CLUT strip cycles)
// choose the first inclusive cutoff at or after the current phase. Repeated source frames reuse the same atlas slot.
std::vector<AtlasSlot> build_animated_slots(const MapLayout& map, const FieldTexture& texture,
                                            const std::vector<u32>& descriptors, bof3::FieldMap& area) {
    std::vector<AtlasSlot> slots;
    slots.reserve(descriptors.size());
    for (const auto desc : descriptors) slots.push_back({desc});
    decode_vram_copy_animations(map, texture, descriptors, slots, area);
    const u32 pal_rows = static_cast<u32>(texture.palette.size() / 256u);
    const auto pal_rules = parse_palette_cycle_rules(map, pal_rows);
    if (!pal_rules.empty()) {
        apply_palette_cycle_animations(map, texture, pal_rules, slots, area);
    }
    return slots;
}

} // namespace bof3::importer::field_bake
