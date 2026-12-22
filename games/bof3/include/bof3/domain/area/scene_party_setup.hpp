#pragma once

#include <bof3/domain/area/scene_extra_layout.hpp>

namespace bof3::area_scene_extra_ops {

inline void scene_clear_member_state(u8* record) noexcept {
    write_at<u32>(record, 0u, 0u);  // flags, countdown, count, script_index
    write_at<u16>(record, 4u, 3u);  // move_mode = 3, direction = 0
    record[7] = 0u;                 // wait
    write_at<u16>(record, 10u, 0u); // cursor (s16/u16)
}

struct SceneSetupOps {
    u8* game = nullptr;
    u8* save_data = nullptr;
    u8* scratch = nullptr;
    u8** (*get_area_loads)() = nullptr;
    u16 area_id = 0u;
    void (*set_self)(u8*) = nullptr;
    u8* (*get_self)() = nullptr;
    void (*party_swap)(i32 a, i32 b, i32 flag) = nullptr;
    void (*battlers_clear_state)(i32 slot) = nullptr;
    void (*palette_load)(u8* clut, i32 flag) = nullptr;
    u8* palette_stage = nullptr;
    void (*scroll_start_route)(i32 route) = nullptr;
    u32 (*pack_addr)(const void* ptr) = nullptr;
};

inline bool match_scene_party_slots(const SceneSetupOps& ops, const u8* ids, u8 count) noexcept {
    u8* const values = ops.scratch;
    u8* const slots = ops.scratch + 4u;
    u8* const taken = ops.scratch + 8u;
    const u8 size = ops.game[kGamePartySizeOffset];
    if (size != count) {
        return false;
    }
    for (u8 i = 0u; i < size; ++i) {
        taken[i] = ops.save_data[kSavePartyFieldOrderOffset + static_cast<usize>(i)];
    }
    for (u8 i = 0u; i < count; ++i) {
        const u8 wanted = ids[i];
        u8 j = 0u;
        for (; j < size; ++j) {
            const u8* const member = ops.game + static_cast<usize>(j) * kPartyMemberStride;
            const bool match = wanted != kSceneWildcardId ? (member[kPartyMemberCharIdOffset] == wanted)
                                                          : (taken[j] != kSceneTakenSentinel);
            if (match) {
                values[i] = member[kPartyMemberScriptSectionOffset];
                slots[i] = j;
                taken[j] = kSceneTakenSentinel;
                break;
            }
        }
        if (wanted != kSceneWildcardId && j == size) {
            return false;
        }
    }
    for (u8 i = 0u; i < count; ++i) {
        ops.save_data[kSavePartyFieldOrderOffset + static_cast<usize>(i)] =
            ops.game[static_cast<usize>(slots[i]) * kPartyMemberStride + kPartyMemberCharIdOffset];
    }
    for (u8 i = 0u; static_cast<i32>(i) < static_cast<i32>(count) - 1; ++i) {
        if (i != slots[i]) {
            ops.party_swap(i, slots[i], 0);
            for (u8 j = i; j < count; ++j) {
                if (i == slots[j]) {
                    slots[j] = slots[i];
                    break;
                }
            }
        }
    }
    return true;
}

inline void place_scene_party_members(const SceneSetupOps& ops, const u8* ids) noexcept {
    const u8* const area_load = ops.get_area_loads()[ops.area_id];
    const auto* const actor_indices = read_at<const uptr*>(area_load, kAreaLoadActorIndicesOffset);
    const i32 count = ops.game[kGamePartySizeOffset];
    for (i32 i = 0; i < count; ++i) {
        u8* const member = ops.game + static_cast<usize>(i) * kPartyMemberStride;
        ops.set_self(member);
        member[kActorFlagsOffset] = static_cast<u8>(member[kActorFlagsOffset] & 0xDFu);
        u8* self = ops.get_self();
        self[kActorTintRgbFlagsOffset] = 2u;
        self[0x6Du] = 0u;
        self[0x6Eu] = 0u;
        self[0x6Fu] = 0u;
        ops.battlers_clear_state(i);
        self = ops.get_self();
        self[kActorModeOffset] = 2u;
        self[kActorOptionFlagsOffset] = 0u;
        self[kActorTimerOffset] = 0u;
        const uptr actor_entry = actor_indices[ids[i]];
        write_at<u32>(member, kPartyMemberFieldIndexOffset, ops.pack_addr(reinterpret_cast<const void*>(actor_entry)));
        scene_clear_member_state(member + kPartyMemberFieldOffset);
        const u8 palette_slot = ops.get_self()[kActorVarsOffset + 2u];
        ops.palette_load(ops.palette_stage + (static_cast<usize>(palette_slot) << 6), 0);
    }
    const u16 walk = read_at<u16>(ops.game, kGameWalkFlagsOffset);
    write_at<u16>(ops.game, kGameWalkFlagsOffset, static_cast<u16>(walk & ~kAreaWalkBusyAll));
}

inline i32 scene_setup_party(const SceneSetupOps& ops, u32 scene) noexcept {
    const u8* const area_load = ops.get_area_loads()[ops.area_id];
    const auto* const scripts = read_at<const u8* const*>(area_load, kAreaLoadScripts14Offset);
    const u8* ids = scripts[static_cast<u8>(scene)];
    const u8 command = *ids++;
    const u8 count = static_cast<u8>(command & 0x0Fu);
    const u32 type = command & 0xC0u;
    if (type == 0u) {
        if (!match_scene_party_slots(ops, ids, count)) {
            return 1;
        }
        ids += count;
    } else if (type == 0x80u && ops.game[kGamePartySizeOffset] < count) {
        return 1;
    }
    place_scene_party_members(ops, ids);
    ids += count;
    const u8 flags = static_cast<u8>(command & 0x30u);
    if ((flags & 0x20u) != 0u) {
        write_at<u16>(ops.game, kGameFlagsOffset,
                      static_cast<u16>(read_at<u16>(ops.game, kGameFlagsOffset) | kGameFlagScrollLock));
    }
    if (flags == 0x30u) {
        ops.scroll_start_route(*ids);
    }
    write_at<u16>(ops.game, kGameFlagsOffset,
                  static_cast<u16>(read_at<u16>(ops.game, kGameFlagsOffset) | kGameFlagScriptActive));
    write_at<u16>(ops.game, kGameWalkFlagsOffset,
                  static_cast<u16>(read_at<u16>(ops.game, kGameWalkFlagsOffset) | kAreaWalkMapLoading));
    return 0;
}

} // namespace bof3::area_scene_extra_ops
