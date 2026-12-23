#pragma once

#include <bof3/types.hpp>

namespace bof3 {

// Field task request gates: leader switch, field menu, camera look, scene
// camera and field request eligibility. Each rule reads only explicit state;
// the transition bridge performs the original task writes, route request and
// sound in order once a gate returns true.
struct FieldRequests {
    static constexpr u32 kMenuLock = 1u << 6;
    static constexpr u32 kCameraLock = 0x2000u;
    static constexpr u32 kWalkBusyAll = 0x7u;
    static constexpr u32 kWalkAcceptLock = 1u << 4;
    static constexpr u32 kSceneLoadBlocks = (1u << 0) | (1u << 3) | (1u << 5) | (1u << 6);
    static constexpr u32 kWaitFaceMode = 6u;
    static constexpr u32 kFullPartySize = 3u;

    struct AcceptInput {
        u32 flags{}, walk_flags{}, party_size{}, second_mode{}, third_mode{};
    };

    struct SwitchInput {
        u32 party_size{}, flags{}, walk_flags{};
        bool pressed{};
        void* context{};
        bool (*can_switch_leader)(void*) noexcept {};
    };

    struct MenuInput {
        bool pressed{};
        u32 flags{};
    };

    struct LookInput {
        bool view_held{};
        u32 flags{};
    };

    struct SceneInput {
        bool start_pressed{};
        u32 flags{};
        u32 request_flags{};
    };

    // Eligible when no party entry is busy, except when the third slot is
    // merely waiting in a field face mode. Reads mirror the pinned order.
    bool (*can_accept)(AcceptInput in) noexcept = [](AcceptInput in) noexcept {
        if (((in.flags | in.walk_flags) & kWalkBusyAll) != 0u) return false;
        if (in.party_size <= 1u || (in.second_mode != 1u && in.second_mode != kWaitFaceMode) ||
            in.party_size != kFullPartySize || in.third_mode == 1u || in.third_mode == kWaitFaceMode)
            return true;
        return false;
    };

    // Leader eligibility is queried only after the party, lock and press gates.
    bool (*leader_switch)(SwitchInput in) noexcept = [](SwitchInput in) noexcept {
        if (in.party_size < 2u) return false;
        if (((in.flags | in.walk_flags) & kWalkAcceptLock) != 0u || !in.pressed) return false;
        return in.can_switch_leader && in.can_switch_leader(in.context);
    };

    bool (*menu_request)(MenuInput in) noexcept = [](MenuInput in) noexcept {
        if (!in.pressed) return false;
        return (in.flags & kMenuLock) == 0u;
    };

    bool (*camera_look)(LookInput in) noexcept = [](LookInput in) noexcept {
        if ((in.flags & kCameraLock) != 0u) return false;
        return in.view_held;
    };

    bool (*scene_camera)(SceneInput in) noexcept = [](SceneInput in) noexcept {
        if ((in.flags & kCameraLock) != 0u) return false;
        if ((in.request_flags & kSceneLoadBlocks) != 0u) return false;
        return in.start_pressed;
    };

    [[nodiscard]] bool Valid() const noexcept {
        return can_accept && leader_switch && menu_request && camera_look && scene_camera;
    }
};

} // namespace bof3
