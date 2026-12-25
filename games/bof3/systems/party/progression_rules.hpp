#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

namespace bof3 {

// Opt-in character progression limits. An unset limit inherits the host's
// resolved cap; zero selects the full representable u16 range (65535).
// Level growth remains bounded by the fixed experience table.
struct Progression {
    static constexpr u32 kFullCap = std::numeric_limits<u16>::max();

    std::optional<u32> hp_limit{};
    std::optional<u32> ap_limit{};
    std::optional<u32> stat_limit{};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return ValidLimit(hp_limit) && ValidLimit(ap_limit) && ValidLimit(stat_limit);
    }

    [[nodiscard]] constexpr u16 HpCap(u32 provider_cap) const noexcept { return Resolve(hp_limit, provider_cap); }

    [[nodiscard]] constexpr u16 ApCap(u32 provider_cap) const noexcept { return Resolve(ap_limit, provider_cap); }

    [[nodiscard]] constexpr u16 StatCap(u32 provider_cap) const noexcept { return Resolve(stat_limit, provider_cap); }

    // Upper-capped addition matching Char_AddCappedStat. Returns 1 when the
    // record is visited, 0 when it already sits at its cap.
    [[nodiscard]] constexpr i32 AddCappedStat(u16& value, i32 delta, u32 provider_cap) const noexcept {
        const auto cap = StatCap(provider_cap);
        const u16 current = value;
        if (current == cap) return 0;
        if (cap != kFullCap) {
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
    [[nodiscard]] constexpr i16 AddStat(u16& value, i32 change, u32 provider_cap) const noexcept {
        const auto cap = StatCap(provider_cap);
        const auto delta = static_cast<i16>(change);
        const u16 current = value;
        if (delta > 0) {
            if (current == cap) return 0;
            const i64 sum = static_cast<i64>(current) + delta;
            if (std::cmp_greater(sum, cap)) {
                value = cap;
                return NarrowDelta(static_cast<i32>(cap) - static_cast<i32>(current));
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
            return NarrowDelta(-static_cast<i32>(current));
        }
        return 0;
    }

    [[nodiscard]] constexpr u16 GainHp(u16 current, i32 gain, u32 provider_cap) const noexcept {
        return ApplyGain(current, gain, HpCap(provider_cap));
    }

    [[nodiscard]] constexpr u16 GainAp(u16 current, i32 gain, u32 provider_cap) const noexcept {
        return ApplyGain(current, gain, ApCap(provider_cap));
    }

    [[nodiscard]] constexpr u16 GainStat(u16 current, i32 gain, u32 provider_cap) const noexcept {
        return ApplyGain(current, gain, StatCap(provider_cap));
    }

    // Stat scaling for Battle_ScaleStat: (stat * percent) / 100, clamped to
    // [0, cap]. Percent uses the provider's percent denominator.
    [[nodiscard]] constexpr u16 ScaleStat(i32 stat, i32 percent, u32 provider_cap) const noexcept {
        const auto cap = StatCap(provider_cap);
        const i64 scaled = (static_cast<i64>(stat) * percent) / 100;
        if (scaled <= 0) return 0;
        if (std::cmp_greater(scaled, cap)) return cap;
        return static_cast<u16>(scaled);
    }

    // Battle enemy-event scaling computes its own scaled value before applying
    // the stat cap.
    [[nodiscard]] constexpr u16 ClampStat(u32 value, u32 provider_cap) const noexcept {
        const auto cap = StatCap(provider_cap);
        return value > cap ? cap : static_cast<u16>(value);
    }

private:
    [[nodiscard]] static constexpr bool ValidLimit(const std::optional<u32>& limit) noexcept {
        return !limit || *limit <= kFullCap;
    }

    [[nodiscard]] static constexpr u16 Resolve(const std::optional<u32>& limit, u32 provider_cap) noexcept {
        u32 resolved = provider_cap;
        if (limit) resolved = *limit == 0 ? kFullCap : *limit;
        return static_cast<u16>(resolved > kFullCap ? kFullCap : resolved);
    }

    [[nodiscard]] static constexpr u16 ApplyGain(u16 current, i32 gain, u16 cap) noexcept {
        gain = std::max(gain, 0);
        const i64 sum = static_cast<i64>(current) + gain;
        if (sum <= 0) return 0;
        if (std::cmp_greater(sum, cap)) return cap;
        return static_cast<u16>(sum);
    }

    [[nodiscard]] static constexpr i16 NarrowDelta(i32 delta) noexcept {
        return static_cast<i16>(std::clamp(delta, static_cast<i32>(std::numeric_limits<i16>::min()),
                                           static_cast<i32>(std::numeric_limits<i16>::max())));
    }
};

} // namespace bof3
