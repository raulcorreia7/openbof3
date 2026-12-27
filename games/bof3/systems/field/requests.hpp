#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Field task request gates: leader switch, field menu, camera look, scene
// camera and field request eligibility. Each rule reads only explicit state;
// callers apply task writes, route requests, and sound cues once a gate returns true.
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

    static bool DefaultCanAccept(AcceptInput in) noexcept;
    static bool DefaultLeaderSwitch(SwitchInput in) noexcept;
    static bool DefaultMenuRequest(MenuInput in) noexcept;
    static bool DefaultCameraLook(LookInput in) noexcept;
    static bool DefaultSceneCamera(SceneInput in) noexcept;

    bool (*can_accept)(AcceptInput in) noexcept = &DefaultCanAccept;
    bool (*leader_switch)(SwitchInput in) noexcept = &DefaultLeaderSwitch;
    bool (*menu_request)(MenuInput in) noexcept = &DefaultMenuRequest;
    bool (*camera_look)(LookInput in) noexcept = &DefaultCameraLook;
    bool (*scene_camera)(SceneInput in) noexcept = &DefaultSceneCamera;

    [[nodiscard]] bool Valid() const noexcept {
        return can_accept && leader_switch && menu_request && camera_look && scene_camera;
    }
};

} // namespace bof3
