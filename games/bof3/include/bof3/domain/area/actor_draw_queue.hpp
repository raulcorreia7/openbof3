#pragma once

#include <bof3/domain/area/scene_extra_layout.hpp>

namespace bof3::area_scene_extra_ops {

inline bool try_follower_idle_action(u8* game, const u8* save_data, u8 game_request, u8* (*get_self)(),
                                     i32 (*rand_fn)(), void (*script_request)(i32)) noexcept {
    if (game[kPartyMemberFieldModeOffset] == kFollowerIdleMode || game_request != kGameRequestIdle) {
        return false;
    }
    u8* const current = read_at<u8*>(game, kGameCurrentOffset);
    const u8 char_idx = current[kPartyMemberCharIndexOffset];
    if ((save_data[kSaveCharactersOffset + static_cast<usize>(char_idx) * kSaveCharStride + kSaveCharStatusOffset] &
         kStatusConfused) != 0u) {
        return false;
    }
    current[kPartyMemberFieldStepOffset] = static_cast<u8>(current[kPartyMemberFieldStepOffset] + 1u);
    if (current[kPartyMemberFieldStepOffset] < kFollowerIdleThreshold) {
        return false;
    }
    current[kPartyMemberFieldStepOffset] = 0u;
    if (game[kPartyMemberFieldModeOffset] == kFollowerActionMode) {
        return false;
    }
    const u8 slot = get_self()[kActorVarsOffset + 2u];
    const auto other_idx = static_cast<usize>(slot ^ 3u);
    if (game[other_idx * kPartyMemberStride + kPartyMemberFieldModeOffset] == kFollowerActionMode) {
        return false;
    }
    if (static_cast<i32>(slot) != ((rand_fn() & 1) + 1)) {
        return false;
    }
    u8* const cur2 = read_at<u8*>(game, kGameCurrentOffset);
    cur2[kPartyMemberFieldModeOffset] = kFollowerActionMode;
    script_request(get_self()[kActorDirectionOffset]);
    get_self()[kActorTimerOffset] = 2u;
    get_self()[kActorModeOffset] = 6u;
    get_self()[kActorStepOffset] = 0u;
    return true;
}

inline void queue_party_draw(u8* game, u8 game_request, void (*set_self)(u8*), void (*set_draw_mode)(),
                             void (*add_grid_actor)()) noexcept {
    const i32 party_size = game[kGamePartySizeOffset];
    for (i32 index = party_size - 1; index >= 0; --index) {
        u8* const member = game + static_cast<usize>(index) * kPartyMemberStride;
        if ((member[kActorFlagsOffset] & kActorFlagHidden) == 0u) {
            set_self(member);
            if (game_request == kGameRequestBattle) {
                set_draw_mode();
            } else {
                add_grid_actor();
            }
        }
    }
}

inline void queue_actors(u8* actors, u8 area_draw_mode, void (*set_self)(u8*), u8* (*get_self)(),
                         void (*project_for_draw)(), void (*add_grid_actor)()) noexcept {
    u8 index = 0u;
    do {
        u8* const entity = actors + static_cast<usize>(index) * kActorStride;
        set_self(entity);
        if ((entity[kActorFlagsOffset] & kActorFlagInUse) == 0u) {
            index = static_cast<u8>(index + 1u);
            continue;
        }
        const u8 kind = entity[kActorVarsOffset + 3u];
        if (kind != 9u) {
            entity[kActorDrawLayerOffset] =
                (entity[kActorActiveFlagsOffset] & kActorActiveDrawFront) != 0u ? 4u : area_draw_mode;
        } else if (area_draw_mode == kGfxLayerBattleScene) {
            index = static_cast<u8>(index + 1u);
            continue;
        }
        if (get_self()[kActorVarsOffset + 3u] == 10u) {
            index = static_cast<u8>(index + 1u);
            project_for_draw();
        } else {
            add_grid_actor();
            index = static_cast<u8>(index + 1u);
        }
    } while (index < kEntityMax);
}

inline void queue_battle_actors(u8* actors, void (*set_self)(u8*), void (*project_for_draw)(),
                                void (*set_draw_mode)()) noexcept {
    u8 index = 0u;
    do {
        u8* const entity = actors + static_cast<usize>(index) * kActorStride;
        set_self(entity);
        const u8 kind = entity[kActorVarsOffset + 3u];
        if ((kind >= 8u || kind == 7u) && (entity[kActorFlagsOffset] & kActorFlagInUse) != 0u) {
            if (kind == 10u) {
                index = static_cast<u8>(index + 1u);
                project_for_draw();
                continue;
            }
            if (kind != 9u) {
                set_draw_mode();
            }
        }
        index = static_cast<u8>(index + 1u);
    } while (index < kEntityMax);
}

} // namespace bof3::area_scene_extra_ops
