#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

namespace bof3 {

// Opt-in character progression limits. An unset limit inherits the host's
// resolved cap; zero selects the full representable u16 range (65535).
// Level growth remains bounded by the fixed experience table.
struct Progression {
    static constexpr u32 full_cap = std::numeric_limits<u16>::max();

    std::optional<u32> hp_limit{};
    std::optional<u32> ap_limit{};
    std::optional<u32> stat_limit{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return valid_limit(hp_limit) && valid_limit(ap_limit) && valid_limit(stat_limit);
    }

    [[nodiscard]] constexpr u16 hp_cap(u32 provider_cap) const noexcept { return resolve(hp_limit, provider_cap); }

    [[nodiscard]] constexpr u16 ap_cap(u32 provider_cap) const noexcept { return resolve(ap_limit, provider_cap); }

    [[nodiscard]] constexpr u16 stat_cap(u32 provider_cap) const noexcept { return resolve(stat_limit, provider_cap); }

    // Upper-capped addition matching Char_AddCappedStat. Returns 1 when the
    // record is visited, 0 when it already sits at its cap.
    [[nodiscard]] constexpr i32 add_capped_stat(u16& value, i32 delta, u32 provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        const u16 current = value;
        if (current == cap) return 0;
        if (cap != full_cap) {
            const auto next = static_cast<u16>(static_cast<u32>(current) + static_cast<u32>(delta));
            value = next;
            if (next > cap) value = cap;
            return 1;
        }

        const i64 sum = static_cast<i64>(current) + delta;
        if (std::cmp_greater(sum, cap)) {
            value = cap;
        } else if (sum < 0) {
            value = 0;
        } else {
            value = static_cast<u16>(sum);
        }
        return 1;
    }

    // Signed addition matching Char_AddStat. Returns the clamped distance, or
    // zero when the requested delta lands without crossing a bound.
    [[nodiscard]] constexpr i16 add_stat(u16& value, i32 change, u32 provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        const auto delta = static_cast<i16>(change);
        const u16 current = value;
        if (delta > 0) {
            if (current == cap) return 0;
            const i64 sum = static_cast<i64>(current) + delta;
            if (std::cmp_greater(sum, cap)) {
                value = cap;
                return narrow_delta(static_cast<i32>(cap) - static_cast<i32>(current));
            }
            value = static_cast<u16>(sum);
            return 0;
        }
        if (delta < 0 && current != 0) {
            const i64 sum = static_cast<i64>(current) + delta;
            if (sum >= 0) {
                value = static_cast<u16>(sum);
                return 0;
            }
            value = 0;
            return narrow_delta(-static_cast<i32>(current));
        }
        return 0;
    }

    [[nodiscard]] constexpr u16 gain_hp(u16 current, i32 gain, u32 provider_cap) const noexcept {
        return apply_gain(current, gain, hp_cap(provider_cap));
    }

    [[nodiscard]] constexpr u16 gain_ap(u16 current, i32 gain, u32 provider_cap) const noexcept {
        return apply_gain(current, gain, ap_cap(provider_cap));
    }

    [[nodiscard]] constexpr u16 gain_stat(u16 current, i32 gain, u32 provider_cap) const noexcept {
        return apply_gain(current, gain, stat_cap(provider_cap));
    }

    // Stat scaling for Battle_ScaleStat: (stat * percent) / 100, clamped to
    // [0, cap]. Percent uses the provider's percent denominator.
    [[nodiscard]] constexpr u16 scale_stat(i32 stat, i32 percent, u32 provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        const i64 scaled = (static_cast<i64>(stat) * percent) / 100;
        if (scaled <= 0) return 0;
        if (std::cmp_greater(scaled, cap)) return cap;
        return static_cast<u16>(scaled);
    }

    // Battle enemy-event scaling computes its own scaled value before applying
    // the stat cap.
    [[nodiscard]] constexpr u16 clamp_stat(u32 value, u32 provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        return value > cap ? cap : static_cast<u16>(value);
    }

private:
    [[nodiscard]] static constexpr bool valid_limit(const std::optional<u32>& limit) noexcept {
        return !limit || *limit <= full_cap;
    }

    [[nodiscard]] static constexpr u16 resolve(const std::optional<u32>& limit, u32 provider_cap) noexcept {
        u32 resolved = provider_cap;
        if (limit) resolved = *limit == 0 ? full_cap : *limit;
        return static_cast<u16>(resolved > full_cap ? full_cap : resolved);
    }

    [[nodiscard]] static constexpr u16 apply_gain(u16 current, i32 gain, u16 cap) noexcept {
        gain = std::max(gain, 0);
        const i64 sum = static_cast<i64>(current) + gain;
        if (sum <= 0) return 0;
        if (std::cmp_greater(sum, cap)) return cap;
        return static_cast<u16>(sum);
    }

    [[nodiscard]] static constexpr i16 narrow_delta(i32 delta) noexcept {
        return static_cast<i16>(std::clamp(delta, static_cast<i32>(std::numeric_limits<i16>::min()),
                                           static_cast<i32>(std::numeric_limits<i16>::max())));
    }
};

} // namespace bof3
