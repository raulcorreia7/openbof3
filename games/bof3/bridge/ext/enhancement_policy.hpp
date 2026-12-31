#pragma once

// Single source of truth for vanilla vs enhanced subsystem gating across the
// BOF3 bridge. kVanillaPolicy disables every non-retail extension simultaneously
// (0-LSB retail parity), while EnhancementPolicy allows granular opt-out per domain.

#include <engine/core/scalars.hpp>

namespace bof3::bridge {

struct EnhancementPolicy {
    bool widescreen = true;
    bool hd_lighting = true;
    bool sprite_composition = true;
    bool mod_hooks = true;
    bool i18n = true;
    bool rmlui_overlay = true;
    bool extended_limits = true;

    [[nodiscard]] constexpr bool IsVanilla() const noexcept {
        return !widescreen && !hd_lighting && !sprite_composition && !mod_hooks && !i18n && !rmlui_overlay &&
               !extended_limits;
    }

    [[nodiscard]] constexpr bool operator==(const EnhancementPolicy&) const noexcept = default;
};

inline constexpr EnhancementPolicy kVanillaPolicy{
    .widescreen = false,
    .hd_lighting = false,
    .sprite_composition = false,
    .mod_hooks = false,
    .i18n = false,
    .rmlui_overlay = false,
    .extended_limits = false,
};

inline constexpr EnhancementPolicy kEnhancedPolicy{};

[[nodiscard]] constexpr EnhancementPolicy EnhancementPolicyForMode(bool vanilla) noexcept {
    return vanilla ? kVanillaPolicy : kEnhancedPolicy;
}

} // namespace bof3::bridge
