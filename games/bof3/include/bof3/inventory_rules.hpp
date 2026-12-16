#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace bof3 {

// Storage belongs to the world. The same operations work on imported rows and
// wide, dynamically sized inventories without allocating on the mutation path.
struct InventoryRules {
    using Quantity = std::uint64_t;
    // A transfer can saturate an existing stack while declining the full
    // request. Publish its quantity but emit a gain event only on acceptance.
    struct Change {
        Quantity quantity;
        bool accepted;
    };
    enum class Result : std::uint8_t { Rejected, Applied, Inserted };

    [[nodiscard]] static constexpr Change increase(Quantity current, Quantity amount, Quantity limit) noexcept {
        if (current > limit || amount > limit - current) return {limit, false};
        return {current + amount, true};
    }

    [[nodiscard]] static constexpr Change decrease(Quantity current, Quantity amount) noexcept {
        if (amount > current) return {current, false};
        return {current - amount, true};
    }

    decltype(&increase) gain{increase};
    decltype(&decrease) spend{decrease};

    struct Wallet {
        Quantity held{}, earned{};
    };

    // Refunds change the balance without counting as lifetime earnings.
    [[nodiscard]] static constexpr Wallet credit(Wallet wallet, Quantity amount, bool earned) noexcept {
        constexpr auto maximum = std::numeric_limits<Quantity>::max();
        wallet.held = increase(wallet.held, amount, maximum).quantity;
        if (earned) wallet.earned = increase(wallet.earned, amount, maximum).quantity;
        return wallet;
    }

    struct Rewards {
        Quantity duration{30};

        // Grant at least one unit per tick. A zero duration pays immediately.
        [[nodiscard]] constexpr Quantity step(Quantity pool) const noexcept {
            return duration ? std::max<Quantity>(1, pool / duration) : pool;
        }

        [[nodiscard]] constexpr bool finish(Quantity pool, Quantity increment, bool skip) const noexcept {
            return !duration || skip || pool <= increment;
        }
    } rewards;

    decltype(&credit) receive_zenny{credit};
    decltype(&decrease) spend_zenny{decrease};

    [[nodiscard]] bool valid() const noexcept { return gain && spend && receive_zenny && spend_zenny; }

    template <std::unsigned_integral T> struct Row {
        std::span<T> ids;
        std::span<T> quantities;

        [[nodiscard]] constexpr Quantity count(T id) const noexcept {
            const auto match = std::ranges::find(ids, id);
            if (match == ids.end() || quantities.size() != ids.size()) return 0;
            return quantities[static_cast<std::size_t>(match - ids.begin())];
        }
    };

    // Prefer a matching stack to a free slot, even when the matching quantity
    // is zero. A new slot stores the transfer in full.
    template <std::unsigned_integral T>
    [[nodiscard]] constexpr Result add(Row<T> row, T id, Quantity amount,
                                       Quantity stack_limit = std::numeric_limits<T>::max()) const noexcept {
        if (!id || !amount || row.ids.size() != row.quantities.size()) return Result::Rejected;
        auto free = row.ids.size();
        for (std::size_t i = 0; i < row.ids.size(); ++i) {
            if (row.ids[i] == id) {
                const auto next = gain(row.quantities[i], amount, stack_limit);
                if (next.quantity > std::numeric_limits<T>::max()) return Result::Rejected;
                row.quantities[i] = static_cast<T>(next.quantity);
                return next.accepted ? Result::Applied : Result::Rejected;
            }
            if (free == row.ids.size() && (!row.ids[i] || !row.quantities[i])) free = i;
        }
        if (free == row.ids.size() || amount > std::numeric_limits<T>::max()) return Result::Rejected;
        const auto initial = gain(0, amount, std::numeric_limits<T>::max());
        if (!initial.accepted || !initial.quantity || initial.quantity > std::numeric_limits<T>::max())
            return Result::Rejected;
        row.ids[free] = id;
        row.quantities[free] = static_cast<T>(initial.quantity);
        return Result::Inserted;
    }

    template <std::unsigned_integral T>
    [[nodiscard]] constexpr bool remove(Row<T> row, T id, Quantity amount) const noexcept {
        if (!id || !amount || row.ids.size() != row.quantities.size()) return false;
        for (std::size_t i = 0; i < row.ids.size(); ++i) {
            if (row.ids[i] != id) continue;
            const auto next = spend(row.quantities[i], amount);
            if (!next.accepted || next.quantity > std::numeric_limits<T>::max()) return false;
            row.quantities[i] = static_cast<T>(next.quantity);
            if (!next.quantity) row.ids[i] = 0;
            return true;
        }
        return false;
    }

    enum class Group : std::uint8_t { Weapon, Armor, Accessory };

    template <std::unsigned_integral T> struct Gear {
        T weapon;
        std::span<const T> armor, accessories;

        [[nodiscard]] constexpr Quantity count(Group group, T id) const noexcept {
            if (group == Group::Weapon) return weapon == id;
            return static_cast<Quantity>(std::ranges::count(group == Group::Armor ? armor : accessories, id));
        }
    };

    struct Fishing {
        Quantity rod, lure, lure_count;

        [[nodiscard]] constexpr Quantity count(Quantity id) const noexcept {
            const Quantity rods = rod == id;
            return lure == id ? increase(rods, lure_count, std::numeric_limits<Quantity>::max()).quantity : rods;
        }
    };

    template <std::unsigned_integral T>
    [[nodiscard]] static constexpr bool replace_first(std::span<T> ids, T from, T to) noexcept {
        const auto match = std::ranges::find(ids, from);
        if (match == ids.end()) return false;
        *match = to;
        return true;
    }

    template <std::unsigned_integral T> [[nodiscard]] static constexpr Quantity occupied(std::span<T> ids) noexcept {
        return static_cast<Quantity>(std::ranges::count_if(ids, [](T id) { return id != 0; }));
    }
};

} // namespace bof3
