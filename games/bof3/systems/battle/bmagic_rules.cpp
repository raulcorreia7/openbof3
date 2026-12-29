#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>

namespace bof3 {

namespace {

usize FindFreeSlot(const u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    if (flags_base == nullptr || stride == 0u) {
        return BMagicRules::kNoSlotWide;
    }
    for (usize index = 0u; index < count; ++index) {
        if ((flags_base[index * stride] & in_use_mask) == 0u) {
            return index;
        }
    }
    return BMagicRules::kNoSlotWide;
}

void MarkSlot(u8* flags_base, usize stride, usize index, u8 in_use_mask) noexcept {
    auto& flags = flags_base[index * stride];
    flags = static_cast<u8>(flags | in_use_mask);
}

} // namespace

u8 BMagicRules::AllocFreeSlot(u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    const auto index = FindFreeSlot(flags_base, stride, count, in_use_mask);
    if (index >= static_cast<usize>(kNoSlot)) {
        return kNoSlot;
    }
    MarkSlot(flags_base, stride, index, in_use_mask);
    return static_cast<u8>(index);
}

usize BMagicRules::AllocFreeSlotWide(u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    const auto index = FindFreeSlot(flags_base, stride, count, in_use_mask);
    if (index == kNoSlotWide) {
        return kNoSlotWide;
    }
    MarkSlot(flags_base, stride, index, in_use_mask);
    return index;
}

BMagicPaletteFadeStep BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection direction, u8& count, u8& mode) noexcept {
    BMagicPaletteFadeStep result{};
    result.delta = (direction == BMagicPaletteFadeDirection::Brighten) ? i8{1} : i8{-1};
    count = static_cast<u8>(count - 1u);
    if (count == 0u) {
        mode = static_cast<u8>(mode + 1u);
        result.finished = true;
    }
    return result;
}

bool BMagicRules::ShouldFinishOnZeroTick(u8 live_count, u8 busy_count) noexcept {
    return live_count == 0u && busy_count == 0u;
}

} // namespace bof3
