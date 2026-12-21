#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace bof3 {

// Opt-in character progression limits. An unset limit inherits the host's
// resolved cap; zero selects the full representable u16 range (65535).
// Level growth remains bounded by the fixed experience table.
struct Progression {
    static constexpr unsigned full_cap = std::numeric_limits<std::uint16_t>::max();

    std::optional<unsigned> hp_limit{};
    std::optional<unsigned> ap_limit{};
    std::optional<unsigned> stat_limit{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return valid_limit(hp_limit) && valid_limit(ap_limit) && valid_limit(stat_limit);
    }

    [[nodiscard]] constexpr std::uint16_t hp_cap(unsigned provider_cap) const noexcept {
        return resolve(hp_limit, provider_cap);
    }

    [[nodiscard]] constexpr std::uint16_t ap_cap(unsigned provider_cap) const noexcept {
        return resolve(ap_limit, provider_cap);
    }

    [[nodiscard]] constexpr std::uint16_t stat_cap(unsigned provider_cap) const noexcept {
        return resolve(stat_limit, provider_cap);
    }

    // Upper-capped addition matching Char_AddCappedStat. Returns 1 when the
    // record is visited, 0 when it already sits at its cap.
    [[nodiscard]] constexpr std::int32_t add_capped_stat(std::uint16_t& value, std::int32_t delta,
                                                         unsigned provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        const std::uint16_t current = value;
        if (current == cap) return 0;
        if (cap != full_cap) {
            const auto next =
                static_cast<std::uint16_t>(static_cast<std::uint32_t>(current) + static_cast<std::uint32_t>(delta));
            value = next;
            if (next > cap) value = cap;
            return 1;
        }

        const std::int64_t sum = static_cast<std::int64_t>(current) + delta;
        if (std::cmp_greater(sum, cap)) {
            value = cap;
        } else if (sum < 0) {
            value = 0;
        } else {
            value = static_cast<std::uint16_t>(sum);
        }
        return 1;
    }

    // Signed addition matching Char_AddStat. Returns the clamped distance, or
    // zero when the requested delta lands without crossing a bound.
    [[nodiscard]] constexpr std::int16_t add_stat(std::uint16_t& value, std::int32_t change,
                                                  unsigned provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        const auto delta = static_cast<std::int16_t>(change);
        const std::uint16_t current = value;
        if (delta > 0) {
            if (current == cap) return 0;
            const std::int64_t sum = static_cast<std::int64_t>(current) + delta;
            if (std::cmp_greater(sum, cap)) {
                value = cap;
                return narrow_delta(static_cast<std::int32_t>(cap) - static_cast<std::int32_t>(current));
            }
            value = static_cast<std::uint16_t>(sum);
            return 0;
        }
        if (delta < 0 && current != 0) {
            const std::int64_t sum = static_cast<std::int64_t>(current) + delta;
            if (sum >= 0) {
                value = static_cast<std::uint16_t>(sum);
                return 0;
            }
            value = 0;
            return narrow_delta(-static_cast<std::int32_t>(current));
        }
        return 0;
    }

    [[nodiscard]] constexpr std::uint16_t gain_hp(std::uint16_t current, std::int32_t gain,
                                                  unsigned provider_cap) const noexcept {
        return apply_gain(current, gain, hp_cap(provider_cap));
    }

    [[nodiscard]] constexpr std::uint16_t gain_ap(std::uint16_t current, std::int32_t gain,
                                                  unsigned provider_cap) const noexcept {
        return apply_gain(current, gain, ap_cap(provider_cap));
    }

    [[nodiscard]] constexpr std::uint16_t gain_stat(std::uint16_t current, std::int32_t gain,
                                                    unsigned provider_cap) const noexcept {
        return apply_gain(current, gain, stat_cap(provider_cap));
    }

    // Stat scaling for Battle_ScaleStat: (stat * percent) / 100, clamped to
    // [0, cap]. Percent uses the provider's percent denominator.
    [[nodiscard]] constexpr std::uint16_t scale_stat(std::int32_t stat, std::int32_t percent,
                                                     unsigned provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        const std::int64_t scaled = (static_cast<std::int64_t>(stat) * percent) / 100;
        if (scaled <= 0) return 0;
        if (std::cmp_greater(scaled, cap)) return cap;
        return static_cast<std::uint16_t>(scaled);
    }

    // Battle enemy-event scaling computes its own scaled value before applying
    // the stat cap.
    [[nodiscard]] constexpr std::uint16_t clamp_stat(std::uint32_t value, unsigned provider_cap) const noexcept {
        const auto cap = stat_cap(provider_cap);
        return value > cap ? cap : static_cast<std::uint16_t>(value);
    }

private:
    [[nodiscard]] static constexpr bool valid_limit(const std::optional<unsigned>& limit) noexcept {
        return !limit || *limit <= full_cap;
    }

    [[nodiscard]] static constexpr std::uint16_t resolve(const std::optional<unsigned>& limit,
                                                         unsigned provider_cap) noexcept {
        unsigned resolved = provider_cap;
        if (limit) resolved = *limit == 0 ? full_cap : *limit;
        return static_cast<std::uint16_t>(resolved > full_cap ? full_cap : resolved);
    }

    [[nodiscard]] static constexpr std::uint16_t apply_gain(std::uint16_t current, std::int32_t gain,
                                                            std::uint16_t cap) noexcept {
        gain = std::max(gain, 0);
        const std::int64_t sum = static_cast<std::int64_t>(current) + gain;
        if (sum <= 0) return 0;
        if (std::cmp_greater(sum, cap)) return cap;
        return static_cast<std::uint16_t>(sum);
    }

    [[nodiscard]] static constexpr std::int16_t narrow_delta(std::int32_t delta) noexcept {
        return static_cast<std::int16_t>(
            std::clamp(delta, static_cast<std::int32_t>(std::numeric_limits<std::int16_t>::min()),
                       static_cast<std::int32_t>(std::numeric_limits<std::int16_t>::max())));
    }
};

} // namespace bof3
