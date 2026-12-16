#pragma once

#ifdef __cplusplus
namespace bof3 {
struct InventoryRules;
}
const bof3::InventoryRules& session_inventory();
extern "C" {
#endif

struct ItemRow {
    unsigned char* ids;
    unsigned char* quantities;
    unsigned size;
};
static const unsigned char ITEM_REJECTED = 0, ITEM_APPLIED = 1, ITEM_INSERTED = 2;
static const unsigned char KEY_HAS = 0, KEY_ADD = 1, KEY_REMOVE = 2;
static const unsigned char GEAR_WEAPONS = 0, GEAR_ARMOR = 1, GEAR_ACCESSORIES = 2;
struct WornGear {
    unsigned char weapon, armor[3], accessories[2];
};
struct FishingGear {
    unsigned char rod, lure, bait;
};

struct RewardPayment {
    int amount, finish;
};
unsigned session_reward_step(unsigned amount);
struct RewardPayment session_payment(int pool, unsigned step, int skip);
int session_wallet_spend(unsigned* held, unsigned amount);
void session_wallet_credit(unsigned* held, unsigned* lifetime, unsigned amount, int earned);

unsigned session_item_add(struct ItemRow row, unsigned char id, unsigned amount, unsigned limit);
int session_item_remove(struct ItemRow row, unsigned char id, unsigned amount);
unsigned session_item_count(struct ItemRow row, unsigned char id);
unsigned session_item_held(unsigned char* ids, unsigned size);
int session_item_key(unsigned char* ids, unsigned size, unsigned char id, unsigned action);
unsigned session_item_equipped(const struct WornGear* gear, unsigned count, unsigned group, unsigned char id,
                               struct FishingGear fishing);

#ifdef __cplusplus
}
#endif
