#include <bof3/item_queries.hpp>

extern "C" {

bof3::i32 Item_GetIcon(bof3::i32 category, bof3::i32 item_id);
bof3::i32 Item_GetEquipability(bof3::i32 category, bof3::i32 item_id);
bof3::i32 Item_VitalHas(bof3::u8 item_id);
bof3::i32 SYS_TestFlag(const void* bits, bof3::i32 bit_index);
extern bof3::u8 g_SaveData[];

bof3::i32 Item_CanEquip(bof3::i32 bit, bof3::i32 role, bof3::u8 category, bof3::u8 item_id) {
    const auto icon = static_cast<bof3::u8>(static_cast<bof3::u32>(Item_GetIcon(category, item_id)) & 0xFFu);
    if (bof3::item::equip_slot_for_icon(icon) < 0) {
        return 0;
    }
    const auto equipability =
        static_cast<bof3::u8>(static_cast<bof3::u32>(Item_GetEquipability(category, item_id)) & 0xFFu);
    return bof3::item::can_equip(bit, role, icon, equipability) ? 1 : 0;
}

bof3::u8 Game_HasVitalItem(bof3::u8** cursor) {
    return bof3::item::has_vital_item(cursor, &Item_VitalHas);
}

bof3::u8 Game_HasPartyFlag(bof3::u8** cursor) {
    return bof3::item::has_party_flag(g_SaveData, **cursor);
}

bof3::u8 Game_IsGeneFound(bof3::u8** cursor) {
    return bof3::item::is_gene_found(g_SaveData, **cursor, &SYS_TestFlag);
}

} // extern "C"
