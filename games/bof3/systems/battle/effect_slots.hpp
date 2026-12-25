#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3::domain::battle::effect_slots {

inline constexpr usize kEffectSlotCount = 48u;
inline constexpr u8 kSlotNone = 0xFFu;
inline constexpr u8 kSlotInUse = 0x01u;

struct EffectSlot {
    u8 flags{};
    u8 mode{};
    u8 step{};
    u8 sub_vars{};
    u8 pick_vars{};
    u8 effect_type{};
    u8 slot_mode{};
    u8 scale_flag{};
    u8 tint_r{};
    u8 tint_g{};
    u8 tint_b{};
    void* target{};
};

inline void ResetSlot(EffectSlot& slot) noexcept {
    slot.flags = 0u;
    slot.effect_type = 0u;
    slot.slot_mode = 0u;
    slot.mode = 0u;
    slot.step = 0u;
    slot.sub_vars = 0u;
    slot.pick_vars = 0u;
    slot.scale_flag = 0u;
    slot.tint_r = 0u;
    slot.tint_g = 0u;
    slot.tint_b = 0u;
}

inline u32 AllocateSlot(std::span<EffectSlot> slots, u8 slot_mode, u8 effect_type) noexcept {
    for (usize i = 0u; i < slots.size(); ++i) {
        if ((slots[i].flags & kSlotInUse) == 0u) {
            slots[i].flags |= kSlotInUse;
            slots[i].slot_mode = slot_mode;
            slots[i].effect_type = effect_type;
            return static_cast<u32>(i);
        }
    }
    return kSlotNone;
}

inline void ClearAllSlots(std::span<EffectSlot> slots) noexcept {
    for (EffectSlot& slot : slots) {
        ResetSlot(slot);
    }
}

using DispatchFn = void (*)(void* user, usize slot_index, void* target, u8 mode);

inline void UpdateSlots(std::span<const EffectSlot> slots, DispatchFn dispatch, void* user) noexcept {
    for (usize i = 0u; i < slots.size(); ++i) {
        if (slots[i].flags != 0u) {
            dispatch(user, i, slots[i].target, slots[i].slot_mode);
        }
    }
}

} // namespace bof3::domain::battle::effect_slots
