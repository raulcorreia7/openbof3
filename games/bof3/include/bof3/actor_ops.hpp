#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bof3::actor_ops {

// Fixed LP64 offsets verified against decomp headers and `objdump -dr` of native_game objects.
inline constexpr std::size_t kScratchSelfOffset = 0x48u;
inline constexpr u32 kScratchpadBaseAddr = 0x1F800000u;
inline constexpr u32 kPaletteMirrorAddr = 0x80039600u;

// Actor offsets (LP64).
inline constexpr std::size_t kActorStride = 0xA8u;
inline constexpr std::size_t kActorFlagsOffset = 0x00u;
inline constexpr std::size_t kActorSlotVar2Offset = 0x05u;
inline constexpr std::size_t kActorModeVar3Offset = 0x06u;
inline constexpr std::size_t kActorOptionFlagsOffset = 0x07u;
inline constexpr std::size_t kActorDirectionOffset = 0x08u;
inline constexpr std::size_t kActorCounterOffset = 0x0Au;
inline constexpr std::size_t kActorArg0Offset = 0x18u;
inline constexpr std::size_t kActorActiveFlagsOffset = 0x24u;
inline constexpr std::size_t kActorSheetPageOffset = 0x25u;
inline constexpr std::size_t kActorSheetRowOffset = 0x26u;
inline constexpr std::size_t kActorDrawLayerOffset = 0x29u;
inline constexpr std::size_t kActorMirrorOffset = 0x2Au;
inline constexpr std::size_t kActorSortKeyOffset = 0x32u;
inline constexpr std::size_t kActorPosXFixedOffset = 0x34u;
inline constexpr std::size_t kActorPosYFixedOffset = 0x38u;
inline constexpr std::size_t kActorPosZIntOffset = 0x3Eu;
inline constexpr std::size_t kActorScaleFlagOffset = 0x48u;
inline constexpr std::size_t kActorScriptRecordOffset = 0x4Bu;
inline constexpr std::size_t kActorSpriteSectionOffset = 0x50u;
inline constexpr std::size_t kActorScriptPtrOffset = 0x58u;
inline constexpr std::size_t kActorRange54Offset = 0x60u;
inline constexpr std::size_t kActorScriptPcOffset = 0x68u;
inline constexpr std::size_t kActorAngleXOffset = 0x74u;
inline constexpr std::size_t kActorAngleYOffset = 0x78u;
inline constexpr std::size_t kActorAngleZOffset = 0x7Cu;
inline constexpr std::size_t kActorInteractionFlagsOffset = 0x84u;
inline constexpr std::size_t kActorMoveModeOffset = 0x88u;
inline constexpr std::size_t kActorSelectorContextOffset = 0xA5u;

// SpawnedActor array layout (LP64).
inline constexpr std::size_t kSpawnedActorStride = 0x88u;
inline constexpr std::size_t kSpawnedActorCount = 20u;
inline constexpr std::size_t kSpawnedActorTypeOffset = 0x05u;

// Flags and constants.
inline constexpr u8 kActorFlagSkipPaletteStage = 0x02u;
inline constexpr u8 kActorFlagSemiTransparent = 0x20u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorActiveFlagReadSlot = 0x20u;
inline constexpr u8 kActorActiveFlagForceLayer4 = 0x10u;
inline constexpr u8 kActorRangeFlagForceLayer6 = 0x20u;
inline constexpr u8 kActorOptHiddenOnSpawn = 0x01u;
inline constexpr u8 kActorOptClearScriptPending = 0x04u;
inline constexpr u8 kActorOptRouteLocked = 0x08u;
inline constexpr u8 kActorOptNoScale = 0x40u;
inline constexpr u8 kActorInteractionScriptPending = 0x20u;
inline constexpr u8 kGameNone = 0xFFu;
inline constexpr i16 kAreaCellOrigin = 0x4000;
inline constexpr std::size_t kPaletteSemiTransEntries = 31u;
inline constexpr std::size_t kPaletteRowShift = 5u;
inline constexpr std::size_t kPaletteClearIndex = 0x1Fu;
inline constexpr u16 kPsxColorStpBit = 0x8000u;
inline constexpr u8 kGfxTransferCapacity = 20u;
inline constexpr std::size_t kGfxTransferDestYOffset = 20u;
inline constexpr u8 kSheetPageSplitThreshold = 16u;
inline constexpr std::size_t kGameLeaderCharIdOffset = 0x89u;
inline constexpr std::size_t kSaveEventFlagsOffset = 0x650u;
inline constexpr std::size_t kGameAreaIdOffset = 0x00u;
inline constexpr std::size_t kGameAreaCellTypeOffset = 0x03u;
inline constexpr std::size_t kSceneRecordOffset = 0x00u;
inline constexpr std::size_t kSceneFlags01Offset = 0x01u;
inline constexpr std::size_t kSceneScenarioStateOffset = 0x04u;
inline constexpr std::size_t kSceneScriptVarsOffset = 0x10u;
inline constexpr std::size_t kMatrixTranslationOffset = 0x14u;
inline constexpr i32 kHookScriptReadValue = 0x16;

// Script test selector IDs (decomp include/game/script.h).
inline constexpr u8 kScriptTestSceneRecord = 0u;
inline constexpr u8 kScriptTestAreaId = 1u;
inline constexpr u8 kScriptTestSceneFlag = 2u;
inline constexpr u8 kScriptTestVar0 = 3u;
inline constexpr u8 kScriptTestVar1 = 4u;
inline constexpr u8 kScriptTestVar2 = 5u;
inline constexpr u8 kScriptTestVar3 = 6u;
inline constexpr u8 kScriptTestScenarioState = 7u;
inline constexpr u8 kScriptTestCellType = 8u;
inline constexpr u8 kScriptTestScenarioFlag = 9u;
inline constexpr u8 kScriptTestScriptPc = 10u;
inline constexpr u8 kScriptTestLeader = 11u;
inline constexpr u8 kScriptTestEventFlag = 12u;
inline constexpr u8 kScriptTestVitalItem = 13u;
inline constexpr u8 kScriptTestSceneRecordAtMost = 14u;

using CallbackFn = void (*)(void);
using SelfPtrFn = u8* (*)(void);
using SetSelfFn = void (*)(u8* actor);
using FindSlotFn = i8 (*)(i32 code);
using FindOverlappingFn = i8 (*)(void);
using GuestAddrFn = u32 (*)(const void* ptr);
using ScriptRequestFn = u32 (*)(u8 script_id);
using ScriptSelectFn = void (*)(u8 script_id);
using ScriptBeginFn = void (*)(i32 script_id, i32 context);
using RotTransFn = void (*)(void* svector, void* vector, i32* flag);
using RotMatrixFn = void* (*)(void* svector, void* matrix);

struct ShortVector {
    i16 vx = 0;
    i16 vy = 0;
    i16 vz = 0;
    i16 pad = 0;
};

struct ScriptReadEnv {
    const u8* scene_frame = nullptr;
    const u8* game_area = nullptr;
    const i32* const* scene_flags = nullptr;
    const u8* game = nullptr;
    const u8* save_data = nullptr;
    SelfPtrFn get_self = nullptr;
};

struct TransferState {
    u8* count = nullptr;
    u16* dest_params = nullptr;
    u32* sources = nullptr;
    GuestAddrFn guest_addr = nullptr;
};

struct SelectorDispatchCallbacks {
    ScriptRequestFn request = nullptr;
    ScriptSelectFn select = nullptr;
    ScriptBeginFn begin = nullptr;
};

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

[[nodiscard]] inline i16 read_i16(const u8* ptr) noexcept {
    i16 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline i32 read_i32(const u8* ptr) noexcept {
    i32 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline u32 read_u32(const u8* ptr) noexcept {
    u32 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline u8* read_ptr(const u8* ptr) noexcept {
    u8* value = nullptr;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_ptr(u8* ptr, u8* value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

// Actor_ReadValue: copies sort_key from the actor selected by Script_FindSlot or Area_FindOverlappingActor.
inline void read_actor_value(SelfPtrFn get_self, const u8* actors_base, FindSlotFn find_slot,
                             FindOverlappingFn find_overlapping) {
    u8* self = get_self();
    if ((self[kActorActiveFlagsOffset] & kActorActiveFlagReadSlot) != 0u) {
        const i8 index = find_slot(static_cast<i32>(get_self()[kActorArg0Offset]));
        u8* dst = get_self();
        const u8* src = actors_base + (static_cast<std::ptrdiff_t>(index) * static_cast<std::ptrdiff_t>(kActorStride));
        write_u16(dst + kActorSortKeyOffset, read_u16(src + kActorSortKeyOffset));
        return;
    }
    const i8 index = find_overlapping();
    if (index != static_cast<i8>(-1)) {
        u8* dst = get_self();
        const u8* src = actors_base + (static_cast<std::ptrdiff_t>(index) * static_cast<std::ptrdiff_t>(kActorStride));
        write_u16(dst + kActorSortKeyOffset, read_u16(src + kActorSortKeyOffset));
    }
}

// Actor_DispatchAll: runs g_ActorTypes[slot->type]() for each in-use spawned actor slot.
inline void dispatch_all_spawned(u8* spawned_base, const CallbackFn* actor_types, SetSelfFn set_self) {
    for (std::size_t i = 0u; i < kSpawnedActorCount; ++i) {
        u8* slot = spawned_base + (i * kSpawnedActorStride);
        if (slot[kActorFlagsOffset] != 0u) {
            set_self(slot);
            const u8 type = slot[kSpawnedActorTypeOffset];
            actor_types[type]();
        }
    }
}

// Actor_BuildTransformMatrix: fills matrix translation via RotTrans and rotation via RotMatrix.
inline void build_transform_matrix(const u8* self, u8* matrix, RotTransFn rot_trans, RotMatrixFn rot_matrix) {
    ShortVector vertex{};
    vertex.vx = static_cast<i16>(static_cast<i16>(read_i32(self + kActorPosXFixedOffset) >> 9) - kAreaCellOrigin);
    vertex.vy = static_cast<i16>(static_cast<i16>(read_i32(self + kActorPosYFixedOffset) >> 9) - kAreaCellOrigin);
    vertex.vz = static_cast<i16>(-static_cast<i32>(read_i16(self + kActorPosZIntOffset)) / 2);

    ShortVector rotation{};
    rotation.vx = static_cast<i16>(read_i32(self + kActorAngleXOffset));
    rotation.vy = static_cast<i16>(read_i32(self + kActorAngleYOffset));
    rotation.vz = static_cast<i16>(read_i32(self + kActorAngleZOffset));

    i32 flag = 0;
    rot_trans(&vertex, matrix + kMatrixTranslationOffset, &flag);
    (void)rot_matrix(&rotation, matrix);
}

// Actor_ProjectForDraw: sets draw_layer from active/range flags or area draw mode, then projects.
inline void project_for_draw(u8* self, u8 area_draw_mode, CallbackFn project_visible) {
    u8 state = area_draw_mode;
    if ((self[kActorActiveFlagsOffset] & kActorActiveFlagForceLayer4) != 0u) {
        state = 4u;
    } else if ((read_ptr(self + kActorRange54Offset)[3] & kActorRangeFlagForceLayer6) != 0u) {
        state = 6u;
    }
    self[kActorDrawLayerOffset] = state;
    project_visible();
}

// Actor_SetSemiTransparent: sets STP bit on entries 0..30 of the actor's palette row and clears entry 31.
inline void set_semi_transparent(u16* palette_mirror, SelfPtrFn get_self, u8* palette_pending) noexcept {
    const u8* self = get_self();
    const std::size_t row = static_cast<std::size_t>(self[kActorSlotVar2Offset]);
    for (std::size_t i = 0u; i < kPaletteSemiTransEntries; ++i) {
        const std::size_t idx = (row << kPaletteRowShift) + i;
        palette_mirror[idx] = static_cast<u16>(palette_mirror[idx] | kPsxColorStpBit);
    }
    u8* updated_self = get_self();
    updated_self[kActorFlagsOffset] = static_cast<u8>(updated_self[kActorFlagsOffset] | kActorFlagSemiTransparent);
    const std::size_t clear_row = static_cast<std::size_t>(get_self()[kActorSlotVar2Offset]);
    *palette_pending = 1u;
    palette_mirror[(clear_row << kPaletteRowShift) + kPaletteClearIndex] = 0u;
}

// Actor_SelectSprite: queues a VRAM sheet transfer when allowed and latches mirror + animation script pointer.
inline void select_sprite(SelfPtrFn get_self, u32 record_index, const TransferState& transfer) {
    u8* self = get_self();
    u8* header = read_ptr(self + kActorSpriteSectionOffset);
    u8* base0 = header + read_i32(header + 0x00u);
    u8* base8 = header + read_i32(header + 0x08u);
    const u8* entry = header + read_i32(header + 0x0Cu) + (static_cast<std::size_t>(record_index & 0xFFu) * 3u);

    if ((self[kActorFlagsOffset] & kActorFlagSkipPaletteStage) == 0u && *transfer.count < kGfxTransferCapacity) {
        const std::size_t idx = static_cast<std::size_t>(*transfer.count);
        const u8 level = self[kActorSheetPageOffset];
        if (level > kSheetPageSplitThreshold) {
            transfer.dest_params[idx] = static_cast<u16>((level - 0x10u) << 6u);
            transfer.dest_params[kGfxTransferDestYOffset + idx] = static_cast<u16>(self[kActorSheetRowOffset] + 0x100u);
        } else {
            transfer.dest_params[idx] = static_cast<u16>(level << 6u);
            transfer.dest_params[kGfxTransferDestYOffset + idx] = static_cast<u16>(self[kActorSheetRowOffset]);
        }
        const u32 src_offset = read_u32(base0 + (static_cast<std::size_t>(entry[0]) * sizeof(u32)));
        transfer.sources[idx] = transfer.guest_addr(base0 + src_offset);
        *transfer.count = static_cast<u8>(idx + 1u);
    }

    get_self()[kActorMirrorOffset] = entry[2];
    const u16 script_offset = read_u16(base8 + (static_cast<std::size_t>(entry[1]) * sizeof(u16)));
    write_ptr(get_self() + kActorScriptPtrOffset, base8 + script_offset);
}

// Script_ReadValue: evaluates the script test selector ID (0..14), returning 0xFF otherwise.
[[nodiscard]] inline i32 read_script_value(u32 type, const ScriptReadEnv& env) {
    switch (static_cast<u8>(type & 0xFFu)) {
        case kScriptTestSceneRecord:
        case kScriptTestSceneRecordAtMost:
            return static_cast<i8>(env.scene_frame[kSceneRecordOffset]);
        case kScriptTestAreaId:
            return static_cast<i32>(read_u16(env.game_area + kGameAreaIdOffset));
        case kScriptTestSceneFlag:
            return **env.scene_flags;
        case kScriptTestVar0:
        case kScriptTestVar1:
        case kScriptTestVar2:
        case kScriptTestVar3:
            return static_cast<i32>(
                env.scene_frame[kSceneScriptVarsOffset + static_cast<std::size_t>((type & 0xFFu) - kScriptTestVar0)]);
        case kScriptTestScenarioState:
            return static_cast<i8>(env.scene_frame[kSceneScenarioStateOffset]);
        case kScriptTestCellType:
            return static_cast<i32>(env.game_area[kGameAreaCellTypeOffset]);
        case kScriptTestScenarioFlag:
            return static_cast<i32>(env.scene_frame[kSceneFlags01Offset] & 0x1u);
        case kScriptTestScriptPc:
            return static_cast<i32>(read_u16(env.get_self() + kActorScriptPcOffset));
        case kScriptTestLeader:
            return static_cast<i32>(env.game[kGameLeaderCharIdOffset]);
        case kScriptTestEventFlag:
            return read_i32(env.save_data + kSaveEventFlagsOffset);
        case kScriptTestVitalItem:
            return 1;
        default:
            return 0xFF;
    }
}

// Script_DispatchSelector: latches mirror and routes selector bytes via Request, Begin, or Select.
inline void dispatch_selector(SelfPtrFn get_self, const u8* current_actor, const u8* selector_specs, u8 selector,
                              const SelectorDispatchCallbacks& cb) {
    u8* self = get_self();
    const u8 mode = self[kActorModeVar3Offset];
    if (mode >= 8u) {
        return;
    }
    if (mode == 6u) {
        (void)cb.request(selector);
        return;
    }
    const std::size_t spec_offset = static_cast<std::size_t>(selector) * 2u;
    self[kActorMirrorOffset] = selector_specs[spec_offset + 1u];
    const u8 context = current_actor[kActorSelectorContextOffset];
    if (context == kGameNone) {
        (void)cb.request(selector_specs[spec_offset]);
        return;
    }
    const u8 table_byte = selector_specs[spec_offset];
    if (get_self()[kActorScriptRecordOffset] == table_byte) {
        return;
    }
    if (table_byte == 5u || table_byte == 6u) {
        cb.begin(static_cast<i32>(table_byte), static_cast<i32>(context));
    } else {
        cb.select(table_byte);
    }
}

// Actor_StartFacingScript: clears script_record and starts the facing script (direct if route-locked).
inline void start_facing_script(SelfPtrFn get_self, ScriptSelectFn select, ScriptSelectFn dispatch) {
    get_self()[kActorScriptRecordOffset] = kGameNone;
    u8* self = get_self();
    const u8 flags = self[kActorOptionFlagsOffset];
    if ((flags & kActorOptRouteLocked) != 0u) {
        self[kActorMirrorOffset] = static_cast<u8>((flags >> 4u) & 0x1u);
        select(get_self()[kActorDirectionOffset]);
        return;
    }
    dispatch(self[kActorDirectionOffset]);
}

// Actor_SetOptionFlags: applies option flags byte to self/current actor and recomputes route counter.
inline void set_option_flags(SelfPtrFn get_self, u8* current_actor, const u8* route_speed_scale, const u8* script) {
    get_self()[kActorOptionFlagsOffset] = script[0];
    if ((script[0] & kActorOptHiddenOnSpawn) != 0u) {
        u8* self = get_self();
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] | kActorFlagHidden);
    }
    if ((script[0] & kActorOptClearScriptPending) != 0u) {
        current_actor[kActorInteractionFlagsOffset] =
            static_cast<u8>(current_actor[kActorInteractionFlagsOffset] & ~kActorInteractionScriptPending);
    }
    get_self()[kActorScaleFlagOffset] = ((script[0] & kActorOptNoScale) != 0u) ? 0u : 1u;
    const u8 mode = current_actor[kActorMoveModeOffset];
    if (mode != 0u) {
        get_self()[kActorCounterOffset] = static_cast<u8>(0x10u / static_cast<u32>(route_speed_scale[mode]));
    }
}

} // namespace bof3::actor_ops
