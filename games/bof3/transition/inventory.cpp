#include <bof3/inventory_rules.hpp>

#include "session_inventory.h"

#include <limits>

namespace {
using Rules = bof3::InventoryRules;

Rules::Row<unsigned char> items(ItemRow row) {
    return {{row.ids, row.size}, {row.quantities, row.size}};
}
} // namespace

unsigned session_reward_step(unsigned amount) {
    return static_cast<unsigned>(session_inventory().rewards.step(amount));
}

RewardPayment session_payment(int pool, unsigned step, int skip) {
    const bool finish = pool < 0 || session_inventory().rewards.finish(static_cast<unsigned>(pool), step, skip != 0);
    return {finish ? pool : static_cast<int>(step), finish};
}

int session_wallet_spend(unsigned* held, unsigned amount) {
    const auto debit = session_inventory().spend_zenny(*held, amount);
    if (!debit.accepted || debit.quantity > std::numeric_limits<unsigned>::max()) return 0;
    *held = static_cast<unsigned>(debit.quantity);
    return 1;
}

void session_wallet_credit(unsigned* held, unsigned* lifetime, unsigned amount, int earned) {
    const auto wallet = session_inventory().receive_zenny({*held, *lifetime}, amount, earned != 0);
    *held = static_cast<unsigned>(wallet.held);
    *lifetime = static_cast<unsigned>(wallet.earned);
}

unsigned session_item_add(ItemRow row, unsigned char id, unsigned amount, unsigned limit) {
    using Result = Rules::Result;
    static_assert(static_cast<int>(Result::Rejected) == ITEM_REJECTED &&
                  static_cast<int>(Result::Applied) == ITEM_APPLIED &&
                  static_cast<int>(Result::Inserted) == ITEM_INSERTED);
    return static_cast<unsigned>(session_inventory().add(items(row), id, amount, limit));
}

int session_item_remove(ItemRow row, unsigned char id, unsigned amount) {
    return session_inventory().remove(items(row), id, amount);
}

unsigned session_item_count(ItemRow row, unsigned char id) {
    return static_cast<unsigned>(items(row).count(id));
}

unsigned session_item_held(unsigned char* ids, unsigned size) {
    return static_cast<unsigned>(Rules::occupied(std::span{ids, size}));
}

int session_item_key(unsigned char* ids, unsigned size, unsigned char id, unsigned action) {
    const std::span keys{ids, size};
    constexpr unsigned char empty = 0;
    switch (action) {
    case KEY_ADD:
        return Rules::replace_first(keys, empty, id);
    case KEY_REMOVE:
        return Rules::replace_first(keys, id, empty);
    default:
        return std::ranges::contains(keys, id);
    }
}

unsigned session_item_equipped(const WornGear* gear, unsigned count, unsigned group, unsigned char id,
                               FishingGear fishing) {
    using Group = Rules::Group;
    static_assert(static_cast<int>(Group::Weapon) == GEAR_WEAPONS && static_cast<int>(Group::Armor) == GEAR_ARMOR &&
                  static_cast<int>(Group::Accessory) == GEAR_ACCESSORIES);
    Rules::Quantity total = 0;
    for (const auto& member : std::span{gear, count}) {
        const Rules::Gear<unsigned char> items{member.weapon, member.armor, member.accessories};
        total += items.count(static_cast<Group>(group), id);
    }
    if (group == GEAR_ACCESSORIES) total += Rules::Fishing{fishing.rod, fishing.lure, fishing.bait}.count(id);
    return static_cast<unsigned>(total);
}
