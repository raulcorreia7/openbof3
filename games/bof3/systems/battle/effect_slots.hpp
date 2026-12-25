#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3::core::battle::effect_slots {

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

void ResetSlot(EffectSlot& slot) noexcept;
u32 AllocateSlot(std::span<EffectSlot> slots, u8 slot_mode, u8 effect_type) noexcept;
void ClearAllSlots(std::span<EffectSlot> slots) noexcept;

using DispatchFn = void (*)(void* user, usize slot_index, void* target, u8 mode);

void UpdateSlots(std::span<const EffectSlot> slots, DispatchFn dispatch, void* user) noexcept;

} // namespace bof3::core::battle::effect_slots
