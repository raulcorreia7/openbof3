#include <engine/core/hash.hpp>

#include "field_tile_bake.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace bof3::assets::import::field_bake {
namespace {

using namespace bof3::assets::formats;

struct PaletteCycleRule {
    u16 gate = internal::kGateAlwaysPrimary;
    u32 period = 0u;
    u32 dst_row = 0u;
    u32 dst_sub = 0u;
    std::vector<std::pair<u32, PaletteCopy>> frames;
};

constexpr u16 kGateClassMask = 0xff00u;
constexpr u16 kGateClassConst = 0x4000u;
constexpr u16 kGateClassSceneRecord = 0xfa00u;
constexpr u16 kGateClassCameraYaw = 0xfb00u;
constexpr u16 kGateClassLookOrShop = 0xfc00u;
constexpr u16 kGateClassCellType = 0xfd00u;
constexpr u16 kGateClassSceneMode = 0xfe00u;
constexpr u16 kGateClassSceneScript = 0xff00u;

} // namespace

// Preserves all 8 Area_TestCondition gate classes while keeping full raw 16-bit gates for special checks.
void ApplyAnimGate(bof3::TileAnimation& animation, u16 gate) noexcept {
    const u16 cls = gate & kGateClassMask;
    if (cls == kGateClassConst) {
        animation.gate_kind = (gate & 1u) != 0u ? bof3::TileAnimGate::Always : bof3::TileAnimGate::Disabled;
        return;
    }
    if (cls < internal::kGateDisabledMin) {
        animation.gate_kind = bof3::TileAnimGate::LocalFlag;
        animation.gate_bank = ((gate >> internal::kGateBankShift) & internal::kGateBankMask) +
                              ((gate & (internal::kPaletteRowColors - 1u)) >> internal::kGateLowBankShift);
        animation.gate_flag = bof3::FieldStory::LocalFlag(animation.gate_bank, gate & internal::kGateFlagMask);
        animation.gate_negated = (gate & internal::kGateNegatedBit) != 0u;
        return;
    }
    animation.gate_bank = 0u;
    animation.gate_flag = gate;
    switch (cls) {
    case kGateClassSceneScript:
        animation.gate_kind = bof3::TileAnimGate::SceneScript;
        animation.gate_negated = (gate & 1u) != 0u;
        return;
    case kGateClassSceneMode:
        animation.gate_kind = bof3::TileAnimGate::SceneMode;
        animation.gate_negated = false;
        return;
    case kGateClassCellType:
        animation.gate_kind = bof3::TileAnimGate::CellType;
        animation.gate_negated = true;
        return;
    case kGateClassLookOrShop:
        animation.gate_kind = bof3::TileAnimGate::LookOrShop;
        animation.gate_negated = (gate & 1u) != 0u;
        return;
    case kGateClassCameraYaw:
        animation.gate_kind = bof3::TileAnimGate::CameraYaw;
        animation.gate_negated = (gate & 1u) != 0u;
        return;
    case kGateClassSceneRecord:
        animation.gate_kind = bof3::TileAnimGate::SceneRecord;
        animation.gate_negated = false;
        return;
    default:
        animation.gate_kind = (gate & 1u) != 0u ? bof3::TileAnimGate::Always : bof3::TileAnimGate::Disabled;
        return;
    }
}

namespace {

bool IsUnconditionalGate(u16 gate) noexcept {
    return gate == internal::kGateAlwaysPrimary || gate == internal::kGateAlwaysAlt;
}

void PushAtlasSlot(std::vector<AtlasSlot>& slots, AtlasSlot slot) {
    // Keep the expanded atlas within the grid's 16-bit slot range.
    if (slots.size() > std::numeric_limits<u16>::max()) {
        throw std::runtime_error("field animation atlas exceeds grid range");
    }
    slots.push_back(std::move(slot));
}

void AppendVramCopyCommand(const MapLayout& map, const FieldTexture& texture, const std::vector<u32>& descriptors,
                           const MapCommand& command, std::vector<AtlasSlot>& slots, bof3::FieldMap& area) {
    const auto& words = command.operands;
    const u32 period = (command.head & 255u) + 1u;
    if (words.size() < internal::kMinVramCopyWords || words.size() % 2u == 0u ||
        (words[words.size() - 2u] >> internal::kCutoffShiftBits) + 1u != period) {
        throw std::runtime_error("invalid field animation sequence");
    }
    const auto gate = static_cast<u16>(words[0]);
    std::vector<TextureCopy> copies;
    for (usize i = 1u; i < words.size(); i += 2u) {
        if (i > 1u && (words[i] >> internal::kCutoffShiftBits) <= (words[i - 2u] >> internal::kCutoffShiftBits)) {
            throw std::runtime_error("unordered field animation cutoffs");
        }
        copies.push_back(MakeTextureCopy(texture.image, words[i], words[i + 1u]));
    }
    ankerl::unordered_dense::map<u64, u32> sources;
    for (u32 slot = 0u; slot < descriptors.size(); ++slot) {
        const u32 desc = descriptors[slot];
        if (!copies.front().Touches(map, desc)) continue;
        bof3::TileAnimation animation{slot, period, {}};
        ApplyAnimGate(animation, gate);
        animation.frames.reserve(copies.size());
        for (usize i = 0u; i < copies.size(); ++i) {
            const auto& copy = copies[i];
            const u64 key = (u64{desc} << 32u) | (copy.source_y * texture.image.width + copy.source_x);
            const u32 cutoff = words[1u + 2u * i] >> internal::kCutoffShiftBits;
            if (i == 0u && gate == internal::kGateAlwaysPrimary) {
                slots[slot].copy = copy;
                sources.try_emplace(key, slot);
                animation.frames.emplace_back(cutoff, slot);
                continue;
            }
            const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
            if (inserted) {
                PushAtlasSlot(slots, AtlasSlot{desc, copy});
            }
            animation.frames.emplace_back(cutoff, it->second);
        }
        area.animations.push_back(std::move(animation));
    }
}

void DecodeVramCopyAnimations(const MapLayout& map, const FieldTexture& texture, const std::vector<u32>& descriptors,
                              std::vector<AtlasSlot>& slots, bof3::FieldMap& area) {
    for (const auto& command : map.lists[1]) {
        if (command.opcode == internal::kOpcodeVramCopy) {
            AppendVramCopyCommand(map, texture, descriptors, command, slots, area);
        }
    }
}

Opt<PaletteCycleRule> ParsePaletteRule(const MapCommand& command, u32 pal_rows) {
    // Field palette-cycle command format:
    // VRAM palette row 3 corresponds to row 0 of the field palette table.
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
        if (cutoff == 0u || cutoff > period || raw_sr < internal::kVramPaletteRowBase ||
            raw_dr < internal::kVramPaletteRowBase)
            return std::nullopt;
        const u32 sr = raw_sr - internal::kVramPaletteRowBase;
        const u32 dr = raw_dr - internal::kVramPaletteRowBase;
        if (sr >= pal_rows || dr >= pal_rows) return std::nullopt;
        if (!frames.empty() && cutoff - 1u <= frames.back().first) return std::nullopt;
        frames.emplace_back(cutoff - 1u, PaletteCopy{dr, ds, sr, ss});
    }
    if (frames.empty() || frames.back().first + 1u != period) return std::nullopt;
    return PaletteCycleRule{gate, period, frames.front().second.dst_row, frames.front().second.dst_sub,
                            std::move(frames)};
}

std::vector<PaletteCycleRule> ParsePaletteCycleRules(const MapLayout& map, u32 pal_rows) {
    std::vector<PaletteCycleRule> pal_rules;
    for (const auto& command : map.lists[1]) {
        if (command.opcode != internal::kOpcodePaletteCycle) continue;
        if (auto rule = ParsePaletteRule(command, pal_rows)) {
            pal_rules.push_back(std::move(*rule));
        }
    }
    return pal_rules;
}

u64 ClutStripHash(const FieldTexture& texture, u32 row, u32 sub) noexcept {
    const usize base = usize{row} * internal::kPaletteRowColors + usize{sub} * internal::kPaletteStripColors;
    if (base + internal::kPaletteStripColors > texture.palette.size()) return 0u;
    return core::Fnv1a64(ByteSpan{reinterpret_cast<const byte*>(texture.palette.data() + base),
                                  internal::kPaletteStripColors * sizeof(u16)});
}

PaletteCopy EvalPaletteRule(const PaletteCycleRule& rule, u32 phase) noexcept {
    const u32 p = phase % rule.period;
    for (const auto& [last, copy] : rule.frames) {
        if (p <= last) return copy;
    }
    return rule.frames.back().second;
}

void MergePaletteCopy(std::vector<PaletteCopy>& list, const PaletteCopy& copy) {
    for (auto& existing : list) {
        if (existing.dst_row == copy.dst_row && existing.dst_sub == copy.dst_sub) {
            existing = copy;
            return;
        }
    }
    list.push_back(copy);
}

u64 HashSlotCopies(const FieldTexture& texture, u32 desc, const TextureCopy& copy,
                   Span<const PaletteCopy> copies) noexcept {
    u64 key = core::Fnv1a64MixU64(core::kFnv1a64OffsetBasis, desc);
    key = core::Fnv1a64MixU64(key, u64{copy.source_y} * texture.image.width + copy.source_x);
    key = core::Fnv1a64MixU64(key, copies.size());
    for (const auto& pc : copies) {
        key = core::Fnv1a64MixU64(key, (u64{pc.dst_row} << internal::kRowHashShiftBits) | pc.dst_sub);
        key = core::Fnv1a64MixU64(key, ClutStripHash(texture, pc.src_row, pc.src_sub));
    }
    return key;
}

u32 ComputeCombinedPeriod(Span<const PaletteCycleRule> rules, Span<const usize> matched, u16 gate) noexcept {
    u32 combined_period = 1u;
    for (const usize r : matched) {
        if (rules[r].gate != gate) continue;
        const u64 next = std::lcm<u64>(combined_period, rules[r].period);
        combined_period = static_cast<u32>(std::min<u64>(next, internal::kMaxCombinedPeriod));
    }
    return combined_period;
}

void ApplyPaletteCycleForGate(const FieldTexture& texture, Span<const PaletteCycleRule> pal_rules,
                              Span<const usize> matched, u32 slot, u16 gate,
                              ankerl::unordered_dense::map<u64, u32>& sources, std::vector<AtlasSlot>& slots,
                              bof3::FieldMap& area) {
    const bool unconditional = IsUnconditionalGate(gate);
    const u32 desc = slots[slot].descriptor;
    const TextureCopy slot_copy = slots[slot].copy;
    const u32 combined_period = ComputeCombinedPeriod(pal_rules, matched, gate);
    const std::vector<PaletteCopy> base_copies = slots[slot].pal_copies;
    bof3::TileAnimation animation{slot, combined_period, {}};
    ApplyAnimGate(animation, gate);

    for (u32 phase = 0u; phase < combined_period; ++phase) {
        std::vector<PaletteCopy> combined = base_copies;
        for (const usize r : matched) {
            if (pal_rules[r].gate == gate) {
                MergePaletteCopy(combined, EvalPaletteRule(pal_rules[r], phase));
            }
        }
        std::ranges::sort(combined, [](const PaletteCopy& a, const PaletteCopy& b) {
            return std::pair{a.dst_row, a.dst_sub} < std::pair{b.dst_row, b.dst_sub};
        });
        const u64 key = HashSlotCopies(texture, desc, slot_copy, combined);
        u32 target_slot = slot;
        if (phase == 0u && unconditional && slots[slot].pal_copies.empty()) {
            slots[slot].pal_copies = std::move(combined);
            sources.try_emplace(key, slot);
        } else {
            const auto [it, inserted] = sources.try_emplace(key, static_cast<u32>(slots.size()));
            if (inserted) {
                PushAtlasSlot(slots, AtlasSlot{desc, slot_copy, std::move(combined)});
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

void ApplyPaletteCycleAnimations(const MapLayout& map, const FieldTexture& texture,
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
            if (texture.UsesPaletteStrip(map, desc, slot_copy, pal_rules[r].dst_row, pal_rules[r].dst_sub)) {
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
        std::ranges::stable_partition(gates, IsUnconditionalGate);
        for (const u16 gate : gates) {
            ApplyPaletteCycleForGate(texture, pal_rules, matched, slot, gate, sources, slots, area);
        }
    }
}

} // namespace

// SLUS +0xc2830..0xc293c (0x82 VRAM texture copies) and Area_PaletteCycle (0x80 CLUT strip cycles)
// choose the first inclusive cutoff at or after the current phase. Repeated source frames reuse the same atlas slot.
std::vector<AtlasSlot> BuildAnimatedSlots(const MapLayout& map, const FieldTexture& texture,
                                          const std::vector<u32>& descriptors, bof3::FieldMap& area) {
    std::vector<AtlasSlot> slots;
    slots.reserve(descriptors.size());
    for (const auto desc : descriptors) slots.push_back({desc});
    DecodeVramCopyAnimations(map, texture, descriptors, slots, area);
    const u32 pal_rows = static_cast<u32>(texture.palette.size() / 256u);
    const auto pal_rules = ParsePaletteCycleRules(map, pal_rows);
    if (!pal_rules.empty()) {
        ApplyPaletteCycleAnimations(map, texture, pal_rules, slots, area);
    }
    return slots;
}

} // namespace bof3::assets::import::field_bake
