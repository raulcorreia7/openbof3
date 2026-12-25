#pragma once

#include <bof3/assets/schema/types.hpp>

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
    using Quantity = u64;
    // A transfer can saturate an existing stack while declining the full
    // request. Publish its quantity but emit a gain event only on acceptance.
    struct Change {
        Quantity quantity{};
        bool accepted{};
    };
    enum class Result : u8 { Rejected, Applied, Inserted };

    [[nodiscard]] static constexpr Change Increase(Quantity current, Quantity amount, Quantity limit) noexcept {
        if (current > limit || amount > limit - current) return {limit, false};
        return {current + amount, true};
    }

    [[nodiscard]] static constexpr Change Decrease(Quantity current, Quantity amount) noexcept {
        if (amount > current) return {current, false};
        return {current - amount, true};
    }

    decltype(&Increase) gain{Increase};
    decltype(&Decrease) spend{Decrease};

    struct Wallet {
        Quantity held{}, earned{};
    };

    // Refunds change the balance without counting as lifetime earnings.
    [[nodiscard]] static constexpr Wallet Credit(Wallet wallet, Quantity amount, bool earned) noexcept {
        constexpr auto kMaximum = std::numeric_limits<Quantity>::max();
        wallet.held = Increase(wallet.held, amount, kMaximum).quantity;
        if (earned) wallet.earned = Increase(wallet.earned, amount, kMaximum).quantity;
        return wallet;
    }

    struct Rewards {
        static constexpr Quantity kDefaultDurationTicks = 30;
        Quantity duration{kDefaultDurationTicks};

        // Grant at least one unit per tick. A zero duration pays immediately.
        [[nodiscard]] constexpr Quantity Step(Quantity pool) const noexcept {
            return duration ? std::max<Quantity>(1, pool / duration) : pool;
        }

        [[nodiscard]] constexpr bool Finish(Quantity pool, Quantity increment, bool skip) const noexcept {
            return !duration || skip || pool <= increment;
        }
    } rewards;

    decltype(&Credit) receive_zenny{Credit};
    decltype(&Decrease) spend_zenny{Decrease};

    [[nodiscard]] bool Valid() const noexcept { return gain && spend && receive_zenny && spend_zenny; }

    template <std::unsigned_integral T> struct Row {
        std::span<T> ids;
        std::span<T> quantities;

        [[nodiscard]] constexpr Quantity Count(T id) const noexcept {
            const auto match = std::ranges::find(ids, id);
            if (match == ids.end() || quantities.size() != ids.size()) return 0;
            return quantities[static_cast<usize>(match - ids.begin())];
        }
    };

    template <std::unsigned_integral T>
    [[nodiscard]] constexpr Result ApplyExisting(const Row<T>& row, usize index, Quantity amount,
                                                 Quantity stack_limit) const noexcept {
        const auto next = gain(row.quantities[index], amount, stack_limit);
        if (next.quantity > std::numeric_limits<T>::max()) return Result::Rejected;
        row.quantities[index] = static_cast<T>(next.quantity);
        return next.accepted ? Result::Applied : Result::Rejected;
    }

    template <std::unsigned_integral T>
    [[nodiscard]] constexpr Result InsertAt(const Row<T>& row, usize index, T id, Quantity amount) const noexcept {
        if (amount > std::numeric_limits<T>::max()) return Result::Rejected;
        const auto initial = gain(0, amount, std::numeric_limits<T>::max());
        if (!initial.accepted || !initial.quantity || initial.quantity > std::numeric_limits<T>::max())
            return Result::Rejected;
        row.ids[index] = id;
        row.quantities[index] = static_cast<T>(initial.quantity);
        return Result::Inserted;
    }

    // Prefer a matching stack to a free slot, even when the matching quantity
    // is zero. A new slot stores the transfer in full.
    template <std::unsigned_integral T>
    [[nodiscard]] constexpr Result Add(const Row<T>& row, T id, Quantity amount,
                                       Quantity stack_limit = std::numeric_limits<T>::max()) const noexcept {
        if (!id || !amount || row.ids.size() != row.quantities.size()) return Result::Rejected;
        auto free = row.ids.size();
        for (usize i = 0; i < row.ids.size(); ++i) {
            if (row.ids[i] == id) return ApplyExisting(row, i, amount, stack_limit);
            if (free == row.ids.size() && (!row.ids[i] || !row.quantities[i])) free = i;
        }
        if (free == row.ids.size()) return Result::Rejected;
        return InsertAt(row, free, id, amount);
    }

    template <std::unsigned_integral T>
    [[nodiscard]] constexpr bool Remove(const Row<T>& row, T id, Quantity amount) const noexcept {
        if (!id || !amount || row.ids.size() != row.quantities.size()) return false;
        for (usize i = 0; i < row.ids.size(); ++i) {
            if (row.ids[i] != id) continue;
            const auto next = spend(row.quantities[i], amount);
            if (!next.accepted || next.quantity > std::numeric_limits<T>::max()) return false;
            row.quantities[i] = static_cast<T>(next.quantity);
            if (!next.quantity) row.ids[i] = 0;
            return true;
        }
        return false;
    }

    enum class Group : u8 { Weapon, Armor, Accessory };

    template <std::unsigned_integral T> struct Gear {
        T weapon{};
        std::span<const T> armor{}, accessories{};

        [[nodiscard]] constexpr Quantity Count(Group group, T id) const noexcept {
            if (group == Group::Weapon) return weapon == id;
            return static_cast<Quantity>(std::ranges::count(group == Group::Armor ? armor : accessories, id));
        }
    };

    struct Fishing {
        Quantity rod, lure, lure_count;

        [[nodiscard]] constexpr Quantity Count(Quantity id) const noexcept {
            const Quantity rods = rod == id;
            return lure == id ? Increase(rods, lure_count, std::numeric_limits<Quantity>::max()).quantity : rods;
        }
    };

    template <std::unsigned_integral T>
    [[nodiscard]] static constexpr bool ReplaceFirst(std::span<T> ids, T from, T to) noexcept {
        const auto match = std::ranges::find(ids, from);
        if (match == ids.end()) return false;
        *match = to;
        return true;
    }

    template <std::unsigned_integral T> [[nodiscard]] static constexpr Quantity Occupied(std::span<T> ids) noexcept {
        return static_cast<Quantity>(std::ranges::count_if(ids, [](T id) { return id != 0; }));
    }
};

} // namespace bof3
