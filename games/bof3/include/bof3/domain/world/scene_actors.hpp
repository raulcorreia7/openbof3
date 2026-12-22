#pragma once

#include <bof3/domain/world/field_layout.hpp>

namespace bof3::domain::world {

inline constexpr usize kSceneActorDefStride = 0x08u;

inline constexpr u8 kActorActiveReady = 0x40u;
inline constexpr u8 kActorInteractionPending = 0x01u;
inline constexpr u8 kPartyActorCount = 4u;
inline constexpr i8 kActorTotalCount = 34;

inline void update_party_actors(u8* party_actors, PtrFn set_self, VoidFn project_for_draw) {
    for (u8 i = 0u; i < kPartyActorCount; ++i) {
        u8* work = party_actors + static_cast<usize>(i) * kActorStride;
        set_self(work);
        const auto flags = read_at<u8>(work, kActorFlagsOffset);
        if ((flags & kActorFlagInUse) != 0u && (flags & kActorFlagHidden) == 0u) {
            project_for_draw();
        }
    }
}

inline void step_party_actors(u8* party_actors, u8** current_actor, const PtrFn* mode_handlers, PtrFn set_self,
                              PtrFn start_message, PtrFn end_interaction, VoidFn run_area_action) {
    for (u8 i = 0u; i < kPartyActorCount; ++i) {
        u8* rec = party_actors + static_cast<usize>(i) * kActorStride;
        set_self(rec);
        *current_actor = rec;
        if ((read_at<u8>(rec, kActorFlagsOffset) & kActorFlagInUse) == 0u) {
            continue;
        }
        if (read_at<u8>(rec, kActorTimerOffset) == 0u) {
            const auto ctrl = read_at<u8>(rec, kActorInteractionFlagsOffset);
            if ((ctrl & 0x20u) != 0u) {
                if ((ctrl & 0x80u) != 0u) {
                    start_message(rec + kActorInteractionFlagsOffset);
                } else {
                    end_interaction(rec);
                }
                continue;
            }
        }
        if ((read_at<u8>(*current_actor, kActorInteractionFlagsOffset) & kActorInteractionPending) != 0u) {
            run_area_action();
            continue;
        }
        mode_handlers[read_at<u8>(rec, kActorModeOffset)](rec);
    }
}

[[nodiscard]] inline i32 select_scene_record(u8* self, i32 wanted_id, const u8* scene_defs, const u8* scene_flag_pairs,
                                             u32 scenes_arena_addr, HostPtrFn host_ptr) {
    const i32 count = *static_cast<const u8*>(host_ptr(scenes_arena_addr));
    if (count <= 0) {
        return 1;
    }
    const auto wanted = static_cast<u16>(wanted_id & 0xFFFF);
    for (i32 i = 0; i < count; ++i) {
        const u8* def = scene_defs + static_cast<usize>(i) * kSceneActorDefStride;
        const auto id = read_at<u16>(def, 0x00u);
        if (id == wanted) {
            write_at<u8>(self, kActorSheetPageOffset, def[4]);
            write_at<u8>(self, kActorSheetRowOffset, def[5]);
            write_at<u8>(self, kActorClutSelectOffset, static_cast<u8>(read_at<u16>(def, 2u)));
            write_at<u8>(self, kActorPalette8BitOffset, def[6]);
            write_at<u16>(self, kActorScriptSectionOffset, def[7]);
            const usize pair_off = static_cast<usize>(id) * 2u;
            write_at<u32>(self, kActorVoiceFlagsRawOffset, scene_flag_pairs[pair_off]);
            write_at<u8>(self, kActorRotationOffset, scene_flag_pairs[pair_off + 1u]);
            return 0;
        }
    }
    return 1;
}

[[nodiscard]] inline i8 find_overlapping_actor(const u8* self, const u8* actors) noexcept {
    const auto sx = read_at<i32>(self, kActorPosXOffset);
    const auto sy = read_at<i32>(self, kActorPosYOffset);
    const auto sz = read_at<i16>(self, kActorPosZIntOffset);
    for (i8 i = 0; i < kActorTotalCount; ++i) {
        const u8* other = actors + static_cast<usize>(i) * kActorStride;
        if (other == self || (read_at<u8>(other, kActorFlagsOffset) & kActorFlagInUse) == 0u ||
            (read_at<u8>(other, kActorActiveFlagsOffset) & kActorActiveReady) == 0u ||
            read_at<u8>(other, kActorVarsOffset + 3u) != 0x0Au) {
            continue;
        }
        const auto* table = read_at<const u8*>(other, kActorRange54TableOffset);
        if ((table[3] & 0x10u) != 0u) {
            continue;
        }
        const i32 range = static_cast<i32>(static_cast<u32>(static_cast<i8>(table[2])) << 15);
        if (range < abs_i32(sx - read_at<i32>(other, kActorPosXOffset)) ||
            range < abs_i32(sy - read_at<i32>(other, kActorPosYOffset))) {
            continue;
        }
        if (abs_i32(sz - read_at<i16>(other, kActorPosZIntOffset)) < 769) {
            return i;
        }
    }
    return -1;
}

} // namespace bof3::domain::world
