#pragma once

#include <bof3/inventory_rules.hpp>
#include <bof3/types.hpp>

#include <bit>
#include <concepts>
#include <span>

namespace bof3 {

// Round each discount up. Subtracting the savings also handles wide AP costs.
[[nodiscard]] constexpr u32 ability_ap_cost(u32 base, bool spirit, bool shaman) noexcept {
    if (spirit) return base - base / 2;
    return shaman ? base - base / 4 : base;
}

struct AbilityRules {
    enum class Panel : u8 { Healing, Assist, Attack, Skill, Stock };

    [[nodiscard]] static constexpr Panel select(u32 type, Panel fallback) noexcept {
        return type <= static_cast<u32>(Panel::Skill) ? static_cast<Panel>(type) : fallback;
    }

    [[nodiscard]] static constexpr u32 first_element(u64 mask) noexcept {
        return mask ? static_cast<u32>(std::countr_zero(mask)) + 1 : 0;
    }

    decltype(&select) panel{select};
    decltype(&first_element) element{first_element};
    decltype(&ability_ap_cost) cost{ability_ap_cost};
    bool (*accept)(u64, Panel) noexcept = [](u64 id, Panel) noexcept { return id != 0; };

    [[nodiscard]] bool valid() const noexcept { return panel && element && cost && accept; }

    // Duplicates consume another slot. A stock entry and a personal ability
    // use the same insertion rule with independent storage supplied by the world.
    template <std::unsigned_integral T>
    [[nodiscard]] constexpr bool learn(std::span<T> slots, T id, Panel group) const noexcept {
        return accept(id, group) && InventoryRules::replace_first(slots, T{}, id);
    }
};
} // namespace bof3
