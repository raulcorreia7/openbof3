#include <bof3/item_catalog.hpp>

#include <cstdint>

extern "C" {

void* Port_HookTableBase(const char* name, const volatile void* default_base);
std::int64_t Port_HookValue(int id, std::int64_t value, ...);

extern const bof3::u8 g_Items[];
extern const bof3::u8 g_Weapons[];
extern const bof3::u8 g_Armors[];
extern const bof3::u8 g_Accessories[];
extern const bof3::u8 g_VitalItems[];

} // extern "C"

namespace {

bof3::item_catalog::ItemTables item_tables() noexcept {
    return bof3::item_catalog::ItemTables{
        .items = g_Items,
        .weapons = g_Weapons,
        .armors = g_Armors,
        .accessories = g_Accessories,
        .vital_items = g_VitalItems,
    };
}

bof3::i64 hook_can_equip(bof3::i32 id, bof3::i64 value, bof3::i32 category, bof3::i32 item_id) {
    return static_cast<bof3::i64>(Port_HookValue(id, value, category, item_id));
}

} // namespace

extern "C" {

bof3::u8 Item_GetPower(bof3::u8 category, bof3::u8 item) {
    return bof3::item_catalog::get_power(category, item, item_tables(), &Port_HookTableBase);
}

bof3::u8 Item_GetEquipability(bof3::u8 category, bof3::u8 item) {
    return bof3::item_catalog::get_equipability(category, item, item_tables(), &Port_HookTableBase, &hook_can_equip);
}

bof3::i32 Item_GetDescription(bof3::i32 category, bof3::i32 item_id) {
    return bof3::item_catalog::get_description(category, item_id, item_tables(), &Port_HookTableBase);
}

bof3::u32 Item_GetFlags(bof3::u32 category, bof3::u32 item) {
    return bof3::item_catalog::get_flags(category, item, item_tables(), &Port_HookTableBase);
}

bof3::i32 Item_GetIcon(bof3::i32 category, bof3::i32 item_id) {
    return bof3::item_catalog::get_icon(category, item_id, item_tables(), &Port_HookTableBase);
}

} // extern "C"
