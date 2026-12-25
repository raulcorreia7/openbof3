#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/inventory_rules.hpp>

#include <bit>
#include <concepts>
#include <span>

namespace bof3 {

// Round each discount up. Subtracting the savings also handles wide AP costs.
[[nodiscard]] constexpr u32 AbilityApCost(u32 base, bool spirit, bool shaman) noexcept {
    constexpr u32 kShamanDiscountDivisor = 4u;
    if (spirit) return base - base / 2;
    return shaman ? base - base / kShamanDiscountDivisor : base;
}

struct AbilityRules {
    enum class Panel : u8 { Healing, Assist, Attack, Skill, Stock };

    [[nodiscard]] static constexpr Panel Select(u32 type, Panel fallback) noexcept {
        return type <= static_cast<u32>(Panel::Skill) ? static_cast<Panel>(type) : fallback;
    }

    [[nodiscard]] static constexpr u32 FirstElement(u64 mask) noexcept {
        return mask ? static_cast<u32>(std::countr_zero(mask)) + 1 : 0;
    }

    decltype(&Select) panel{Select};
    decltype(&FirstElement) element{FirstElement};
    decltype(&AbilityApCost) cost{AbilityApCost};
    bool (*accept)(u64, Panel) noexcept = [](u64 id, Panel) noexcept { return id != 0; };

    [[nodiscard]] bool Valid() const noexcept { return panel && element && cost && accept; }

    // Duplicates consume another slot. A stock entry and a personal ability
    // use the same insertion rule with independent storage supplied by the world.
    template <std::unsigned_integral T>
    [[nodiscard]] constexpr bool Learn(std::span<T> slots, T id, Panel group) const noexcept {
        return accept(id, group) && InventoryRules::ReplaceFirst(slots, T{}, id);
    }
};
} // namespace bof3
