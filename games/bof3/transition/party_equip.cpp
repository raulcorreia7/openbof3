#include <bof3/party_equip.hpp>

extern "C" {

void Char_RebuildStats(bof3::u8* record);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
bof3::i16 Char_AddStat(bof3::u16* value, bof3::i32 change);
bof3::u32 Char_AddPercent(bof3::u8* value, bof3::u8 delta);
bof3::i32 Char_AddResistance(bof3::u8* counter, bof3::i32 delta);

extern bof3::u8 g_Game[];
extern bof3::u8 g_SaveData[];
extern const bof3::u8 g_Weapons[];

void Party_BattlersShow(void) {
    bof3::party_equip::battlers_show(g_Game);
}

void Party_BattlersHide(void) {
    bof3::party_equip::battlers_hide(g_Game);
}

void Char_PreviewEquipStats(bof3::i32 index, bof3::u8* patch, bof3::u8* flags, bof3::u16* values) {
    bof3::party_equip::preview_equip_stats(g_SaveData, index, patch, flags, values, &Char_RebuildStats);
}

void Char_ApplyWeapon(bof3::u8* character) {
    bof3::party_equip::apply_weapon(character, g_Weapons, &Port_HookTableBase, &Char_AddStat, &Char_AddPercent,
                                    &Char_AddResistance);
}

} // extern "C"
