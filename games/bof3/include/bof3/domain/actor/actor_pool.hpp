#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

#include <utility>

namespace bof3::domain::actor {

using SelfPtrFn = u8* (*)();
using FindSlotFn = i8 (*)(i32 code);
using FindOverlappingFn = i8 (*)();

inline constexpr u8 kActorActiveFlagReadSlot = 0x20u;
inline constexpr usize kGameMember0ScreenYOffset = 0x30u;
inline constexpr u8 kSpawnedTypeClaim = 6u;
inline constexpr u8 kSpawnedTypeScene = 0x19u;
inline constexpr u8 kSpawnedTypeToss = 0x32u;

[[nodiscard]] inline i32 get_owner(const u8* self, const u8* scroll_actor, const u8* members,
                                   const u8* party_actors) noexcept {
    if (self == scroll_actor) {
        return static_cast<i32>(ActorOwner::Scroll);
    }
    if (self == members || self == members + kPartyMemberStride || self == members + 2u * kPartyMemberStride) {
        return static_cast<i32>(ActorOwner::PartyMember);
    }
    return (self < party_actors) ? static_cast<i32>(ActorOwner::Field) : static_cast<i32>(ActorOwner::PartyActor);
}

inline void start_member_floor_damage(u8* members, i32 slot, u8 value) noexcept {
    u8* const member = members + static_cast<usize>(slot & 0xFF) * kPartyMemberStride;
    member[kPartyModeOffset] = 2u;
    member[kPartyStepOffset] = 8u;
    member[kPartySubStepOffset] = 0u;
    member[kPartyParamVarsOffset] = value;
}

[[nodiscard]] inline i32 find_free_field(const u8* actors) noexcept {
    for (usize i = 0u; i < kActorFieldCount; ++i) {
        if (actors[i * kActorStride + kActorFlagsOffset] == 0u) {
            return static_cast<i32>(i);
        }
    }
    return static_cast<i32>(kGameNone);
}

[[nodiscard]] inline u8* spawned_actor_ptr(u8* base, usize index) noexcept {
    return base + index * kSpawnedStride;
}

[[nodiscard]] inline u8 find_free_spawned(const u8* spawned) noexcept {
    for (u8 i = 0u; i < kSpawnedSlotCount; ++i) {
        if (read_at<u8>(spawned + static_cast<usize>(i) * kSpawnedStride, kSpawnedFlagsOffset) == 0u) {
            return i;
        }
    }
    return kGameNone;
}

inline void clear_self_actor(u8* self) noexcept {
    write_at<u8>(self, kActorFlagsOffset, 0u);
    write_at<u8>(self, kActorModeOffset, 0u);
    write_at<u8>(self, kActorStepOffset, 0u);
    write_at<u8>(self, kActorVarsOffset, 0u);
    write_at<u8>(self, kActorVarsOffset + 1u, 0u);
}

inline void free_spawned_actor(u8* spawned, u8 record_index) noexcept {
    u8* slot = spawned_actor_ptr(spawned, record_index);
    write_at<u8>(slot, kSpawnedFlagsOffset, 0u);
    write_at<u8>(slot, kSpawnedModeOffset, 0u);
    write_at<u8>(slot, kSpawnedStepOffset, 0u);
    write_at<u8>(slot, kSpawnedSubStepOffset, 0u);
    write_at<u8>(slot, kSpawnedSlotIndexOffset, 0u);
}

inline void clear_all_spawned(u8* spawned) noexcept {
    for (u8 i = 0u; i < kSpawnedSlotCount; ++i) {
        free_spawned_actor(spawned, i);
    }
}

[[nodiscard]] inline i32 claim_slot(u8* spawned, i32 slot, i32 raw_id, i32 raw_vx, i32 raw_sel, i32 raw_x,
                                    i32 raw_y) noexcept {
    const i32 idx = slot & 0xFF;
    if (std::cmp_not_equal(idx, kGameNone)) {
        u8* const rec = spawned_actor_ptr(spawned, static_cast<usize>(idx));
        rec[kSpawnedFlagsOffset] = kActorFlagInUse;
        rec[kSpawnedTypeOffset] = kSpawnedTypeClaim;
        write_at<i32>(rec, kSpawnedVxOffset, static_cast<i8>(raw_vx));
        rec[kSpawnedAreaSlotOffset] = static_cast<u8>(raw_id);
        write_at<i32>(rec, kSpawnedSelectionOffset, static_cast<i8>(raw_sel));
        write_at<i16>(rec, kSpawnedScreenXOffset, static_cast<i16>(raw_x));
        write_at<u16>(rec, kSpawnedScreenYOffset, static_cast<u16>(raw_y));
    }
    return idx;
}

[[nodiscard]] inline i32 spawn_at(u8* spawned, i32 slot, i32 raw_id, i32 vx, i32 sel, i32 x, i32 y, i32 z) noexcept {
    const i32 idx = slot & 0xFF;
    if (std::cmp_not_equal(idx, kGameNone)) {
        u8* const rec = spawned_actor_ptr(spawned, static_cast<usize>(idx));
        rec[kSpawnedFlagsOffset] = kActorFlagInUse;
        rec[kSpawnedTypeOffset] = kSpawnedTypeScene;
        rec[kSpawnedAreaSlotOffset] = static_cast<u8>(raw_id);
        write_at<i32>(rec, kSpawnedVxOffset, static_cast<i8>(vx));
        write_at<i32>(rec, kSpawnedSelectionOffset, static_cast<i8>(sel));
        write_at<i32>(rec, kSpawnedPosXOffset, x);
        write_at<i32>(rec, kSpawnedPosYOffset, y);
        write_at<i32>(rec, kSpawnedPosZOffset, z);
    }
    return idx;
}

inline void create_spawned_actor(u8* spawned, const u8* request, HeightSampleFn height_sample) {
    const u8 slot_idx = find_free_spawned(spawned);
    if (slot_idx == kGameNone) {
        return;
    }
    u8* slot = spawned_actor_ptr(spawned, slot_idx);
    const i32 pos_x = pack_fixed_bytes(request[2], request[3]);
    const i32 pos_y = pack_fixed_bytes(request[4], request[5]);
    write_at<u8>(slot, kSpawnedFlagsOffset, kActorFlagInUse);
    write_at<u8>(slot, kSpawnedTypeOffset, request[1]);
    write_at<i32>(slot, kSpawnedPosXOffset, pos_x);
    write_at<i32>(slot, kSpawnedPosYOffset, pos_y);
    write_at<i16>(slot, kSpawnedPosZOffset + 2u, static_cast<i16>(height_sample(pos_x, pos_y)));
    write_at<u8>(slot, kSpawnedLinkOffset, request[6]);
}

[[nodiscard]] inline i8 scale_screen_y_offset(const u8* self, const u8* game_state) noexcept {
    const u8 self_y = read_at<u8>(self, kActorScreenYOffset);
    const u8 lead_y = read_at<u8>(game_state, kGameMember0ScreenYOffset);
    const auto unit = static_cast<i8>(static_cast<i8>(self_y - lead_y) / 28);
    return unit < 0 ? static_cast<i8>(unit << 2) : unit;
}

inline void spawn_scene_actor(u8* self, u8* spawned, const u8* game_state, i8 actor_slot) noexcept {
    const u8 free_slot = find_free_spawned(spawned);
    write_at<u8>(self, kActorParamOffset, free_slot);
    if (free_slot == kGameNone) {
        return;
    }
    u8* slot = spawned_actor_ptr(spawned, free_slot);
    write_at<u8>(slot, kSpawnedFlagsOffset, kActorFlagInUse);
    write_at<u8>(slot, kSpawnedTypeOffset, kSpawnedTypeScene);
    write_at<i8>(slot, kSpawnedAreaSlotOffset, actor_slot);
    write_at<i32>(slot, kSpawnedVxOffset, 0);
    write_at<i32>(slot, kSpawnedSelectionOffset, static_cast<i32>(scale_screen_y_offset(self, game_state)) + 0x28);
    write_at<i32>(slot, kSpawnedPosXOffset, read_at<i32>(self, kActorPosXOffset));
    write_at<i32>(slot, kSpawnedPosYOffset, read_at<i32>(self, kActorPosYOffset));
    write_at<i32>(slot, kSpawnedPosZOffset, read_at<i32>(self, kActorPosZOffset));
}

inline void spawn_toss_actor(u8* self, u8* spawned, u8 source_slot) noexcept {
    const u8 free_slot = find_free_spawned(spawned);
    write_at<u8>(self, kActorParamOffset, free_slot);
    if (free_slot == kGameNone) {
        return;
    }
    u8* slot = spawned_actor_ptr(spawned, free_slot);
    write_at<u8>(slot, kSpawnedFlagsOffset, kActorFlagInUse);
    write_at<u8>(slot, kSpawnedTypeOffset, kSpawnedTypeToss);
    write_at<u8>(slot, kSpawnedAreaSlotOffset, source_slot);
}

inline void dispatch_all_spawned(u8* spawned_base, const VoidFn* actor_types, MutBytesFn set_self) {
    for (usize i = 0u; i < kSpawnedSlotCount; ++i) {
        u8* slot = spawned_actor_ptr(spawned_base, i);
        if (slot[kActorFlagsOffset] != 0u) {
            set_self(slot);
            actor_types[slot[kSpawnedTypeOffset]]();
        }
    }
}

inline void read_actor_value(SelfPtrFn get_self, const u8* actors_base, FindSlotFn find_slot,
                             FindOverlappingFn find_overlapping) {
    u8* self = get_self();
    const i8 index = (self[kActorActiveFlagsOffset] & kActorActiveFlagReadSlot) != 0u
                         ? find_slot(static_cast<i32>(get_self()[kActorArgs0Offset]))
                         : find_overlapping();
    if (index == static_cast<i8>(-1)) {
        return;
    }
    u8* dst = get_self();
    const u8* src = actors_base + (static_cast<isize>(index) * static_cast<isize>(kActorStride));
    write_at<u16>(dst, kActorSortKeyOffset, read_at<u16>(src, kActorSortKeyOffset));
}

} // namespace bof3::domain::actor
