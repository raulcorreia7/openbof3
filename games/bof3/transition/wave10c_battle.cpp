#include <bof3/domain/battle/command_grid_icon.hpp>
#include <bof3/domain/battle/effect_slots.hpp>
#include <bof3/domain/battle/enemy_initializer.hpp>
#include <bof3/domain/battle/levelup_formats.hpp>
#include <bof3/domain/state/record_io.hpp>

namespace {

using Callback = void (*)();
using bof3::domain::state::read_at;
using bof3::domain::state::write_at;

// Verified LP64 offsets against pinned battle_15/battle_03 headers.
inline constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
inline constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
inline constexpr bof3::u32 kPsxArenaEncounter = 0x800E4000u;

inline constexpr bof3::usize kMemberModeOffset = 0x01u;
inline constexpr bof3::usize kMemberArgCountOffset = 0x09u;
inline constexpr bof3::usize kMemberTimerOffset = 0x0Au;
inline constexpr bof3::usize kMemberActiveFlagsOffset = 0x24u;
inline constexpr bof3::usize kMemberSheetPageOffset = 0x25u;
inline constexpr bof3::usize kMemberSheetRowOffset = 0x26u;
inline constexpr bof3::usize kMemberClutOffset = 0x27u;
inline constexpr bof3::usize kMemberPal8Offset = 0x28u;
inline constexpr bof3::usize kMemberDrawLayerOffset = 0x29u;
inline constexpr bof3::usize kMemberMirrorOffset = 0x2Au;
inline constexpr bof3::usize kMemberRotationOffset = 0x2Bu;
inline constexpr bof3::usize kMemberScriptSecOffset = 0x2Cu;
inline constexpr bof3::usize kMemberPosZOffset = 0x3Cu;
inline constexpr bof3::usize kMemberScriptRecOffset = 0x4Bu;

inline constexpr bof3::usize kPanelTaskStride = 0x28u;
inline constexpr bof3::usize kPanelRowBaseOffset = 0x12u;
inline constexpr bof3::usize kPanelSavedRowOffset = 0x1Eu;
inline constexpr bof3::usize kSaveGeneCombosOffset = 0xC40u;

inline constexpr bof3::usize kEnemyStride = 0x138u;
inline constexpr bof3::usize kEnemyRecordStride = 0x88u;
inline constexpr bof3::usize kEnemyRecordSceneIdOffset = 0x16u;
inline constexpr bof3::usize kEnemyRecordTypeOffset = 0x08u;

inline constexpr bof3::usize kBattleScrollDirOffset = 0x0Cu;
inline constexpr bof3::usize kBattleEnemyCountOffset = 0x12u;

inline constexpr bof3::usize kEffectStride = 0x90u;
inline constexpr bof3::usize kEffectFlagsOffset = 0x00u;
inline constexpr bof3::usize kEffectModeOffset = 0x01u;
inline constexpr bof3::usize kEffectStepOffset = 0x02u;
inline constexpr bof3::usize kEffectSubOffset = 0x03u;
inline constexpr bof3::usize kEffectPickOffset = 0x04u;
inline constexpr bof3::usize kEffectTypeOffset = 0x05u;
inline constexpr bof3::usize kEffectSlotModeOffset = 0x06u;
inline constexpr bof3::usize kEffectScaleFlagOffset = 0x48u;
inline constexpr bof3::usize kEffectTintROffset = 0x6Du;
inline constexpr bof3::usize kEffectTintGOffset = 0x6Eu;
inline constexpr bof3::usize kEffectTintBOffset = 0x6Fu;
inline constexpr bof3::usize kEffectTargetOffset = 0x88u;

extern "C" {
void* psx_host_ptr(bof3::u32 addr);
void* Port_HookTableBase(const char* name, void* fallback);
void Script_Select(bof3::i32 slot);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Area_SceneSelectRecord(bof3::u16 scene_id);
void Battle_LoadEnemyBattler__emi_battle_battle_15(bof3::u8 enemy_slot, bof3::u16 enemy_index);
void Battle_SetEnemyPanelOffset(bof3::u8 enemy_slot, bof3::u16 enemy_index);
bof3::u8 Battle_IsEnemyDefeated(bof3::u8 enemy_type);

extern bof3::u8 g_SaveData[];
extern bof3::u8 g_UIPanelTasks[];
extern bof3::u8 g_Battle[];
extern bof3::u8 g_BattleEnemyBattlers[];
extern bof3::u8 g_BattleEffects__emi_battle_battle_03[];
extern bof3::u8* g_BattleActiveEffect__emi_battle_battle_03;
extern bof3::u8* g_BattleEffectBattler__emi_battle_battle_03;
extern Callback g_BattleEffectModeHandlers[4];
extern Callback g_BattleBattlerEffectStepHandlers[19];
extern Callback g_BattleMagicEffectStepHandlers[110];
extern Callback g_BattleBossEffectStepHandlers[8];
} // extern "C"

bof3::u8* get_self() noexcept {
    const auto* sp = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    return read_at<bof3::u8*>(sp, kScratchpadSelfOffset);
}

void set_self(bof3::u8* ptr) noexcept {
    auto* sp = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    write_at<bof3::u8*>(sp, kScratchpadSelfOffset, ptr);
}

void write_enemy_slot(void* /*u*/, bof3::u8 slot,
                      const bof3::domain::battle::enemy_initializer::EnemySlotState& s) noexcept {
    bof3::u8* dst = g_BattleEnemyBattlers + (static_cast<bof3::usize>(slot) * kEnemyStride);
    write_at<bof3::u8>(dst, 0x00u, s.flags);
    write_at<bof3::u8>(dst, 0x01u, s.mode);
    write_at<bof3::u8>(dst, 0x02u, s.step);
    write_at<bof3::u8>(dst, 0x03u, s.sub_step);
    write_at<bof3::u8>(dst, 0x04u, s.pick);
    write_at<bof3::u8>(dst, 0x05u, s.slot);
    write_at<bof3::u8>(dst, 0x06u, s.unk_06);
    write_at<bof3::u8>(dst, 0x07u, s.fade_slot);
    write_at<bof3::u8>(dst, 0x08u, s.facing);
    write_at<bof3::i32>(dst, 0x0Cu, s.vx);
    write_at<bof3::i32>(dst, 0x10u, s.vy);
    write_at<bof3::i32>(dst, 0x14u, s.vz);
    write_at<bof3::i32>(dst, 0x18u, s.arg0);
    write_at<bof3::i32>(dst, 0x1Cu, s.arg1);
    write_at<bof3::i32>(dst, 0x20u, s.gravity);
    write_at<bof3::u8>(dst, 0x24u, s.active_flags);
    write_at<bof3::u8>(dst, 0x29u, s.draw_layer);
    write_at<bof3::u8>(dst, 0x2Bu, s.rotation);
    write_at<bof3::i16>(dst, 0x2Eu, s.screen_x);
    write_at<bof3::i16>(dst, 0x30u, s.screen_y);
    write_at<bof3::i16>(dst, 0x32u, s.depth);
    write_at<bof3::i32>(dst, 0x34u, s.pos_x);
    write_at<bof3::i32>(dst, 0x38u, s.pos_y);
    write_at<bof3::i16>(dst, 0x3Cu + 2u, static_cast<bof3::i16>(s.pos_z_int));
    write_at<bof3::u8>(dst, 0x48u, s.scale_flag);
    write_at<bof3::u8>(dst, 0x4Bu, s.script_record);
    write_at<bof3::u8>(dst, 0x6Cu, s.tint_flags);
    write_at<bof3::u8>(dst, 0x6Du, s.tint_r);
    write_at<bof3::u8>(dst, 0x6Eu, s.tint_g);
    write_at<bof3::u8>(dst, 0x6Fu, s.tint_b);
    write_at<bof3::u16>(dst, 0x9Au, s.scene_id);
}

void reset_effect_slot_raw(bof3::u8* slot) noexcept {
    write_at<bof3::u8>(slot, kEffectFlagsOffset, 0u);
    write_at<bof3::u8>(slot, kEffectTypeOffset, 0u);
    write_at<bof3::u8>(slot, kEffectSlotModeOffset, 0u);
    write_at<bof3::u8>(slot, kEffectModeOffset, 0u);
    write_at<bof3::u8>(slot, kEffectStepOffset, 0u);
    write_at<bof3::u8>(slot, kEffectSubOffset, 0u);
    write_at<bof3::u8>(slot, kEffectPickOffset, 0u);
    write_at<bof3::u8>(slot, kEffectScaleFlagOffset, 0u);
    write_at<bof3::u8>(slot, kEffectTintROffset, 0u);
    write_at<bof3::u8>(slot, kEffectTintGOffset, 0u);
    write_at<bof3::u8>(slot, kEffectTintBOffset, 0u);
}

} // namespace

extern "C" {

// battle_levelup_data.c (read-only .rodata)
extern const char g_BattleGainFormat[4] = {'%', 'd', '\0', '\0'};
extern const char g_BattleExpFormat[4] = {'%', '6', 'd', '\0'};
extern const char g_BattleLevelFormat[4] = {'%', '2', 'd', '\0'};
extern const char g_BattleZennyFormat[4] = {'%', '7', 'd', '\0'};
extern const char g_BattleDropFormat[8] = {'*', '%', '2', 'd', '\0', '\x1D', '\0', '\0'};

void Battle_CommandGridIconStart(void) {
    bof3::domain::battle::command_grid_icon::Host h{
        .read_self = [](void*) -> bof3::domain::battle::command_grid_icon::IconState {
            bof3::u8* w = get_self();
            return {
                .header_mode = read_at<bof3::u8>(w, kMemberModeOffset),
                .arg_count = read_at<bof3::u8>(w, kMemberArgCountOffset),
                .timer = read_at<bof3::u8>(w, kMemberTimerOffset),
                .active_flags = read_at<bof3::u8>(w, kMemberActiveFlagsOffset),
                .sheet_page = read_at<bof3::u8>(w, kMemberSheetPageOffset),
                .sheet_row = read_at<bof3::u8>(w, kMemberSheetRowOffset),
                .clut_select = read_at<bof3::u8>(w, kMemberClutOffset),
                .palette_8bit = read_at<bof3::u8>(w, kMemberPal8Offset),
                .draw_layer = read_at<bof3::u8>(w, kMemberDrawLayerOffset),
                .mirror = read_at<bof3::u8>(w, kMemberMirrorOffset),
                .rotation = read_at<bof3::u8>(w, kMemberRotationOffset),
                .script_section = read_at<bof3::i32>(w, kMemberScriptSecOffset),
                .pos_z = read_at<bof3::i32>(w, kMemberPosZOffset),
                .script_record = read_at<bof3::u8>(w, kMemberScriptRecOffset),
            };
        },
        .write_self =
            [](void*, const bof3::domain::battle::command_grid_icon::IconState& s) {
                bof3::u8* w = get_self();
                write_at<bof3::u8>(w, kMemberDrawLayerOffset, s.draw_layer);
                write_at<bof3::u8>(w, kMemberSheetPageOffset, s.sheet_page);
                write_at<bof3::u8>(w, kMemberSheetRowOffset, s.sheet_row);
                write_at<bof3::u8>(w, kMemberActiveFlagsOffset, s.active_flags);
                write_at<bof3::u8>(w, kMemberClutOffset, s.clut_select);
                write_at<bof3::u8>(w, kMemberPal8Offset, s.palette_8bit);
                write_at<bof3::u8>(w, kMemberRotationOffset, s.rotation);
                write_at<bof3::i32>(w, kMemberScriptSecOffset, s.script_section);
                write_at<bof3::u8>(w, kMemberMirrorOffset, s.mirror);
                write_at<bof3::u8>(w, kMemberScriptRecOffset, s.script_record);
                write_at<bof3::i32>(w, kMemberPosZOffset, s.pos_z);
                write_at<bof3::u8>(w, kMemberModeOffset, s.header_mode);
            },
        .panel_row_base = [](void*) -> bof3::i16 {
            return read_at<bof3::i16>(g_UIPanelTasks, (19u * kPanelTaskStride) + kPanelRowBaseOffset);
        },
        .set_panel_saved_row =
            [](void*, bof3::i16 row) {
                write_at<bof3::i16>(g_UIPanelTasks, (19u * kPanelTaskStride) + kPanelSavedRowOffset, row);
            },
        .combo_entry = [](void*, bof3::i32 row, bof3::u8 col) -> bof3::u8 {
            return g_SaveData[kSaveGeneCombosOffset + static_cast<bof3::usize>(row * 4) + col];
        },
        .select_script = [](void*, bof3::u8 slot) { Script_Select(slot); },
    };
    bof3::domain::battle::command_grid_icon::start_icon(h);
}

void Battle_InitEnemy(bof3::u8 enemy_slot, bof3::u16 enemy_index, bof3::i32 x, bof3::i32 y) {
    bof3::domain::battle::enemy_initializer::Host h{
        .arm_self = [](void*, bof3::u8 slot) { set_self(g_BattleEnemyBattlers + (slot * kEnemyStride)); },
        .encounter_info = [](void*, bof3::u16 idx) -> bof3::domain::battle::enemy_initializer::EncounterInfo {
            auto* table =
                static_cast<const bof3::u8*>(Port_HookTableBase("enemies", psx_host_ptr(kPsxArenaEncounter + 0x48u)));
            const bof3::u8* rec = table + (static_cast<bof3::usize>(idx) * kEnemyRecordStride);
            return {
                .scene_id = read_at<bof3::u16>(rec, kEnemyRecordSceneIdOffset),
                .enemy_type = read_at<bof3::u8>(rec, kEnemyRecordTypeOffset),
            };
        },
        .scroll_dir = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Battle, kBattleScrollDirOffset); },
        .sample_height = [](void*, bof3::i32 px, bof3::i32 py) -> bof3::i16 {
            return static_cast<bof3::i16>(Area_HeightSample(px, py));
        },
        .select_scene_record = [](void*, bof3::u16 id) { Area_SceneSelectRecord(id); },
        .load_enemy_battler = [](void*, bof3::u8 s,
                                 bof3::u16 i) { Battle_LoadEnemyBattler__emi_battle_battle_15(s, i); },
        .set_panel_offset = [](void*, bof3::u8 s, bof3::u16 i) { Battle_SetEnemyPanelOffset(s, i); },
        .is_enemy_defeated = [](void*, bof3::u8 t) -> bof3::u8 { return Battle_IsEnemyDefeated(t); },
        .write_slot = &write_enemy_slot,
        .set_identified =
            [](void*, bof3::u8 s, bof3::u8 id) {
                write_at<bof3::u8>(g_BattleEnemyBattlers, (static_cast<bof3::usize>(s) * kEnemyStride) + 0x8Fu, id);
            },
        .increment_enemy_count =
            [](void*) {
                const bof3::u8 c = read_at<bof3::u8>(g_Battle, kBattleEnemyCountOffset);
                write_at<bof3::u8>(g_Battle, kBattleEnemyCountOffset, static_cast<bof3::u8>(c + 1u));
            },
    };
    bof3::domain::battle::enemy_initializer::init_enemy(h, enemy_slot, enemy_index, x, y);
}

void Battle_UpdateEffects(void) {
    for (bof3::usize i = 0u; i < bof3::domain::battle::effect_slots::kEffectSlotCount; ++i) {
        bof3::u8* effect = g_BattleEffects__emi_battle_battle_03 + (i * kEffectStride);
        if (read_at<bof3::u8>(effect, kEffectFlagsOffset) == 0u) continue;
        bof3::u8* target = read_at<bof3::u8*>(effect, kEffectTargetOffset);
        g_BattleActiveEffect__emi_battle_battle_03 = effect;
        set_self(effect);
        g_BattleEffectBattler__emi_battle_battle_03 = target;
        g_BattleEffectModeHandlers[read_at<bof3::u8>(effect, kEffectSlotModeOffset)]();
    }
}

bof3::u32 Battle_AllocEffect__emi_battle_battle_03(bof3::u32 mode, bof3::u32 effect_type) {
    for (bof3::usize i = 0u; i < bof3::domain::battle::effect_slots::kEffectSlotCount; ++i) {
        bof3::u8* effect = g_BattleEffects__emi_battle_battle_03 + (i * kEffectStride);
        const bof3::u8 flags = read_at<bof3::u8>(effect, kEffectFlagsOffset);
        if ((flags & bof3::domain::battle::effect_slots::kSlotInUse) == 0u) {
            write_at<bof3::u8>(effect, kEffectFlagsOffset,
                               static_cast<bof3::u8>(flags | bof3::domain::battle::effect_slots::kSlotInUse));
            write_at<bof3::u8>(effect, kEffectSlotModeOffset, static_cast<bof3::u8>(mode));
            write_at<bof3::u8>(effect, kEffectTypeOffset, static_cast<bof3::u8>(effect_type));
            return static_cast<bof3::u32>(i);
        }
    }
    return bof3::domain::battle::effect_slots::kSlotNone;
}

void Effect_Reset__emi_battle_battle_03(void) {
    reset_effect_slot_raw(g_BattleActiveEffect__emi_battle_battle_03);
}

void Battle_ClearEffectSlots__emi_battle_battle_03(void) {
    for (bof3::usize i = 0u; i < bof3::domain::battle::effect_slots::kEffectSlotCount; ++i) {
        reset_effect_slot_raw(g_BattleEffects__emi_battle_battle_03 + (i * kEffectStride));
    }
}

void Battle_EffectIdle(void) {}

void Battle_RunBattlerEffect(void) {
    const bof3::u8 type = read_at<bof3::u8>(g_BattleActiveEffect__emi_battle_battle_03, kEffectTypeOffset);
    g_BattleBattlerEffectStepHandlers[type]();
}

void Battle_RunMagicEffect(void) {
    const bof3::u8 type = read_at<bof3::u8>(g_BattleActiveEffect__emi_battle_battle_03, kEffectTypeOffset);
    g_BattleMagicEffectStepHandlers[type]();
}

void Battle_RunBossEffect(void) {
    const bof3::u8 type = read_at<bof3::u8>(g_BattleActiveEffect__emi_battle_battle_03, kEffectTypeOffset);
    g_BattleBossEffectStepHandlers[type]();
}

} // extern "C"
