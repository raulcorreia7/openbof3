#include <bof3/area_queries.hpp>

extern "C" {

void* psx_host_ptr(bof3::u32 address);
bof3::i16 Area_HeightSample(bof3::i32 x, bof3::i32 y);
bof3::u16* Area_ProjectPosition(bof3::u16* out, bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 view_height);
bof3::u8* Area_RunSetupChainBody(bof3::u8* script);
bof3::u8* Area_SkipSetupChainBody(bof3::u8* script);

void Actor_SpawnFromRecord(bof3::u8* script);
void Actor_SpawnNoRoute(bof3::u8* script);
void Actor_SpawnAttached(bof3::u8* script);
void Actor_SpawnVoiced(bof3::u8* script);
void Actor_SpawnWithAction(bof3::u8* script);
void Actor_SpawnAttachedFixedFlags(bof3::u8* script);
void Actor_SpawnPartyFromRecord(bof3::u8* script);
void Actor_SpawnBattleEntry(bof3::u8* script);
void Actor_SpawnBlocker(bof3::u8* script);
void Actor_SpawnSearchSpot(bof3::u8* script);
void Actor_SpawnFromDefRow(bof3::u8* script);
void Actor_SpawnPartyFromDefRow(bof3::u8* script);
void Area_ScrollInitRoute(bof3::u8* script);
void Area_SetEntityCallback(bof3::u8* script);
void Actor_Create(bof3::u8* script);

void* MulMatrix2(void* m0, void* m1);
void SetRotMatrix(void* m);
void SetTransMatrix(void* m);

extern bof3::u8* g_AreaMap;
extern bof3::u8 s_ScriptOpcodeLengths[];
extern bof3::area::SetupTestFn g_AreaScriptTests[];
extern bof3::u8 g_Actors[];
extern bof3::u8 g_AreaCamera[];

bof3::u32 Area_GetWidth(bof3::i32 map_column, bof3::i32 map_row) {
    const auto* bundle = static_cast<const bof3::u8*>(psx_host_ptr(bof3::area::kAreaMapBundleAddr));
    const bof3::u8 width = bundle[0];
    const bof3::u8 height = bundle[1];
    const auto* arena = static_cast<const bof3::u8*>(psx_host_ptr(bof3::area::kAreaHeightArenaAddr));
    return bof3::area::area_get_width(map_column, map_row, width, height, arena);
}

bof3::i32 Area_IsFootprintOnScreen(bof3::i32 x, bof3::i32 y, bof3::i32 reach, bof3::i32 height) {
    return bof3::area::is_footprint_on_screen(x, y, reach, height, &Area_HeightSample, &Area_ProjectPosition) ? 1 : 0;
}

bof3::i16 Area_AbsDelta(bof3::i16 value) {
    return bof3::area::abs_delta(value);
}

bof3::i32 Area_SignOfDelta(bof3::i32 delta) {
    return bof3::area::sign_of_delta(delta);
}

void Area_CellSetCode(bof3::i32 column, bof3::i32 row, bof3::i32 code) {
    const auto* bundle = static_cast<const bof3::u8*>(psx_host_ptr(bof3::area::kAreaMapBundleAddr));
    bof3::area::cell_set_code(g_AreaMap, bundle[0], column, row, code);
}

bof3::u8* Area_RunSetupIfChain(bof3::u8* script) {
    return bof3::area::run_setup_if_chain(script, g_AreaScriptTests, &Area_RunSetupChainBody, &Area_SkipSetupChainBody);
}

bof3::u8* Area_RunSetupRecord(bof3::u8* script) {
    static constexpr bof3::area::SetupRecordHandlers kHandlers{
        .spawn_from_record = &Actor_SpawnFromRecord,
        .spawn_no_route = &Actor_SpawnNoRoute,
        .spawn_attached = &Actor_SpawnAttached,
        .spawn_voiced = &Actor_SpawnVoiced,
        .spawn_with_action = &Actor_SpawnWithAction,
        .spawn_attached_fixed_flags = &Actor_SpawnAttachedFixedFlags,
        .spawn_party_from_record = &Actor_SpawnPartyFromRecord,
        .spawn_battle_entry = &Actor_SpawnBattleEntry,
        .spawn_blocker = &Actor_SpawnBlocker,
        .spawn_search_spot = &Actor_SpawnSearchSpot,
        .spawn_from_def_row = &Actor_SpawnFromDefRow,
        .spawn_party_from_def_row = &Actor_SpawnPartyFromDefRow,
        .scroll_init_route = &Area_ScrollInitRoute,
        .set_entity_callback = &Area_SetEntityCallback,
        .create_actor = &Actor_Create,
    };
    return bof3::area::run_setup_record(script, s_ScriptOpcodeLengths, kHandlers);
}

bof3::i8 Script_FindSlot(bof3::i32 code) {
    return bof3::area::script_find_slot(code, g_Actors);
}

void Camera_ApplyMatrix(void* matrix) {
    bof3::area::apply_camera_matrix(g_AreaCamera + bof3::area::kAreaCameraMatrixOffset, matrix, &MulMatrix2,
                                    &SetRotMatrix, &SetTransMatrix);
}

} // extern "C"
