#include <bof3/inventory_rules.hpp>
#include <bof3/types.hpp>

#include "session_inventory.h"

#include <limits>

namespace {
using Rules = bof3::InventoryRules;

Rules::Row<bof3::u8> items(ItemRow row) {
    return {{row.ids, row.size}, {row.quantities, row.size}};
}
} // namespace

bof3::u32 session_reward_step(bof3::u32 amount) {
    return static_cast<bof3::u32>(session_inventory().rewards.step(amount));
}

RewardPayment session_payment(bof3::i32 pool, bof3::u32 step, bof3::i32 skip) {
    const bool finish = pool < 0 || session_inventory().rewards.finish(static_cast<bof3::u32>(pool), step, skip != 0);
    return {finish ? pool : static_cast<bof3::i32>(step), finish};
}

bof3::i32 session_wallet_spend(bof3::u32* held, bof3::u32 amount) {
    const auto debit = session_inventory().spend_zenny(*held, amount);
    if (!debit.accepted || debit.quantity > std::numeric_limits<bof3::u32>::max()) return 0;
    *held = static_cast<bof3::u32>(debit.quantity);
    return 1;
}

void session_wallet_credit(bof3::u32* held, bof3::u32* lifetime, bof3::u32 amount, bof3::i32 earned) {
    const auto wallet = session_inventory().receive_zenny({*held, *lifetime}, amount, earned != 0);
    *held = static_cast<bof3::u32>(wallet.held);
    *lifetime = static_cast<bof3::u32>(wallet.earned);
}

bof3::u32 session_item_add(ItemRow row, bof3::u8 id, bof3::u32 amount, bof3::u32 limit) {
    using Result = Rules::Result;
    static_assert(static_cast<bof3::i32>(Result::Rejected) == ITEM_REJECTED &&
                  static_cast<bof3::i32>(Result::Applied) == ITEM_APPLIED &&
                  static_cast<bof3::i32>(Result::Inserted) == ITEM_INSERTED);
    return static_cast<bof3::u32>(session_inventory().add(items(row), id, amount, limit));
}

bof3::i32 session_item_remove(ItemRow row, bof3::u8 id, bof3::u32 amount) {
    return session_inventory().remove(items(row), id, amount);
}

bof3::u32 session_item_count(ItemRow row, bof3::u8 id) {
    return static_cast<bof3::u32>(items(row).count(id));
}

bof3::u32 session_item_held(bof3::u8* ids, bof3::u32 size) {
    return static_cast<bof3::u32>(Rules::occupied(std::span{ids, size}));
}

bof3::i32 session_item_key(bof3::u8* ids, bof3::u32 size, bof3::u8 id, bof3::u32 action) {
    const std::span keys{ids, size};
    constexpr bof3::u8 empty = 0;
    switch (action) {
    case KEY_ADD:
        return Rules::replace_first(keys, empty, id);
    case KEY_REMOVE:
        return Rules::replace_first(keys, id, empty);
    default:
        return std::ranges::contains(keys, id);
    }
}

bof3::u32 session_item_equipped(const WornGear* gear, bof3::u32 count, bof3::u32 group, bof3::u8 id,
                                FishingGear fishing) {
    using Group = Rules::Group;
    static_assert(static_cast<bof3::i32>(Group::Weapon) == GEAR_WEAPONS &&
                  static_cast<bof3::i32>(Group::Armor) == GEAR_ARMOR &&
                  static_cast<bof3::i32>(Group::Accessory) == GEAR_ACCESSORIES);
    Rules::Quantity total = 0;
    for (const auto& member : std::span{gear, count}) {
        const Rules::Gear<bof3::u8> items{member.weapon, member.armor, member.accessories};
        total += items.count(static_cast<Group>(group), id);
    }
    if (group == GEAR_ACCESSORIES) total += Rules::Fishing{fishing.rod, fishing.lure, fishing.bait}.count(id);
    return static_cast<bof3::u32>(total);
}
