#pragma once

#include <bof3/domain/area/overlay_layout.hpp>

#include <cstdlib>

namespace bof3::area_overlay_ops {

inline void hop_start(u8* actor, u8* current_member, const u8* route_speed_scale) noexcept {
    actor[kActorTimerOffset] = 0u;
    actor[kActorParamOffset] = kHopParamValue;
    const i32 scale = route_speed_scale[3];
    const i32 count = 16 / scale;
    actor[kActorCounterOffset] = static_cast<u8>(count);
    const i32 denom = static_cast<i32>(actor[kActorCounterOffset]) * 4;
    write_at<i32>(actor, kActorVelXOffset, kHopVelXNumerator / denom);
    write_at<i32>(actor, kActorVelYOffset, kHopVelYNumerator / denom);
    write_at<i32>(actor, kActorVelZOffset, kHopVelZ);
    actor[kActorCounterOffset] = kHopFinalCounter;
    actor[kActorVarsOffset + 1u] = kHopStepFlag;
    const i8 slide = read_at<i8>(current_member, kPartyFieldSlideCounterOffset);
    write_at<i8>(current_member, kPartyFieldSlideCounterOffset, static_cast<i8>(slide - 2));
}

[[nodiscard]] inline bool is_party_outside_cell(const u8* actor, i32 party_x, i32 party_y) noexcept {
    const i32 ax = coord_int(read_at<i32>(actor, kActorPosXOffset));
    const i32 ay = coord_int(read_at<i32>(actor, kActorPosYOffset));
    const bool along_x = actor[kActorDirectionOffset] != 0u;
    const i32 primary_party = along_x ? party_y : party_x;
    const i32 primary_actor = along_x ? ay : ax;
    const i32 secondary_party = along_x ? party_x : party_y;
    const i32 secondary_actor = along_x ? ax : ay;
    const i32 center = ((primary_actor + 1) << 16) | kCoordHalf;
    if (std::abs(primary_party - center) > kCoordTwoUnits) {
        return true;
    }
    const i32 edge0 = secondary_actor * kCoordUnit;
    const i32 edge1 = (secondary_actor + 1) * kCoordUnit;
    return std::abs(secondary_party - edge0) > kCoordTwoUnits && std::abs(secondary_party - edge1) > kCoordTwoUnits;
}

inline void advance_outside_party_cell(u8* actor, i32 party_x, i32 party_y) noexcept {
    if (is_party_outside_cell(actor, party_x, party_y)) {
        actor[kActorStepOffset] = static_cast<u8>(actor[kActorStepOffset] + 1u);
    }
}

[[nodiscard]] inline bool is_party_near_cell(const u8* actor, i32 party_x, i32 party_y) noexcept {
    const i32 ax = coord_int(read_at<i32>(actor, kActorPosXOffset));
    const i32 ay = coord_int(read_at<i32>(actor, kActorPosYOffset));
    const bool along_x = actor[kActorDirectionOffset] != kFacingUpLeft;
    const i32 primary_party = along_x ? party_y : party_x;
    const i32 primary_actor = along_x ? ay : ax;
    const i32 secondary_party = along_x ? party_x : party_y;
    const i32 secondary_actor = along_x ? ax : ay;
    const i32 center = ((primary_actor + 1) << 16) | kCoordHalf;
    if (std::abs(primary_party - center) > kCoordHalf) {
        return false;
    }
    return std::abs(secondary_party - (secondary_actor * kCoordUnit)) <= kCoordUnit ||
           std::abs(secondary_party - ((secondary_actor + 1) * kCoordUnit)) <= kCoordUnit;
}

inline void advance_when_party_near(u8* actor, i32 party_x, i32 party_y, u8 game_request, void (*play_se)(u32),
                                    void (*update_fn)()) noexcept {
    if (is_party_near_cell(actor, party_x, party_y)) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeDoorOpen);
        }
        actor[kActorStepOffset] = static_cast<u8>(actor[kActorStepOffset] + 1u);
    }
    update_fn();
}

inline void slide_screen_y(u8* actor, u16 step, i16 threshold, void (*update_fn)()) noexcept {
    const u16 origin = static_cast<u16>(read_at<u16>(actor, kActorScreenYOffset) + step);
    write_at<u16>(actor, kActorScreenYOffset, origin);
    if (static_cast<i16>(origin) >= threshold) {
        actor[kActorStepOffset] = static_cast<u8>(actor[kActorStepOffset] + 1u);
    }
    update_fn();
}

inline void slide_screen_down_16(u8* actor, u8 game_request, void (*play_se)(u32), void (*update_fn)()) noexcept {
    const i16 next = static_cast<i16>(read_at<u16>(actor, kActorScreenYOffset) - kArea168ScreenStep);
    write_at<i16>(actor, kActorScreenYOffset, next);
    if (next <= 0) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeSlideDone);
        }
        actor[kActorStepOffset] = 1u;
    }
    update_fn();
}

inline void advance_countdown(u8* actor, u8 game_request, void (*play_se)(u32), void (*update_fn)(i32)) noexcept {
    const u16 next = static_cast<u16>(read_at<u16>(actor, kActorScreenYOffset) - kArea168ScreenStep);
    write_at<u16>(actor, kActorScreenYOffset, next);
    if (static_cast<i16>(next) <= 0) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeSlideDone);
        }
        actor[kActorStepOffset] = 1u;
    }
    const i16 sort_key = read_at<i16>(actor, kActorSortKeyOffset);
    update_fn(sort_key != 0 ? 0 : -1);
}

inline void draw_hud_banner(i16 x, i16 y, u8 area_draw_flags, void (*draw_sprite)(i16, i16, i32),
                            const u8* (*get_msg_table)(), void (*draw_text)(i32, i32, i32, i32, const u8*)) noexcept {
    if ((area_draw_flags & kAreaDrawBannerMask) == 0u) {
        return;
    }
    draw_sprite(x, y, kBannerLeftSprite);
    draw_sprite(static_cast<i16>(x + kBannerRightOffset), y, kBannerRightSprite);
    const u8* const base = get_msg_table();
    const u8* const offset_base = get_msg_table();
    const u16 first_offset = read_at<u16>(offset_base, 0u);
    draw_text(static_cast<i16>(x + kBannerTextOffset), static_cast<i16>(y + kBannerTextOffset), 0, kBannerTextMaxLength,
              base + first_offset);
}

} // namespace bof3::area_overlay_ops
