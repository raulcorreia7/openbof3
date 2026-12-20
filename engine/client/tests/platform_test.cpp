#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>

#include <doctest/doctest.h>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace {

using namespace engine::client;

TEST_CASE("platform: fixed simulation deadlines preserve phase and bound stalls") {
    const FrameSchedule::Clock::time_point start;
    const auto dt = FrameSchedule::interval;
    FrameSchedule frames(start);
    CHECK(frames.advance(start) == 1);
    CHECK(frames.advance(start + dt / 2) == 0);
    CHECK(frames.advance(start + 3 * dt + dt / 2) == 3);
    CHECK(frames.deadline() == start + 4 * dt);
    CHECK(frames.advance(start + 500 * dt) == FrameSchedule::catch_up_limit);
    CHECK(frames.deadline() == start + 501 * dt);
    CHECK(frames.advance(start + 501 * dt) == 1);
    FrameSchedule pal(start, std::chrono::milliseconds{20});
    CHECK(pal.advance(start + std::chrono::milliseconds{79}) == 4);
    CHECK(pal.deadline() == start + std::chrono::milliseconds{80});
    CHECK(pal.sleep_duration(start + std::chrono::milliseconds{75}) == std::chrono::milliseconds{5});
    CHECK(pal.sleep_duration(start + std::chrono::milliseconds{80}) == std::chrono::nanoseconds{0});
    CHECK(pal.sleep_duration(start + std::chrono::milliseconds{95}) == std::chrono::nanoseconds{0});
}

TEST_CASE("platform: query_system_ram_mb reports positive RAM when SDL3 is enabled") {
#if defined(ENGINE_HAS_SDL3)
    CHECK(query_system_ram_mb() > 0u);
#else
    CHECK(query_system_ram_mb() == 0u);
#endif
}

TEST_CASE("platform: sdl_window_platform_lifecycle_and_synthetic_events") {
#if defined(ENGINE_HAS_SDL3)
    SdlWindowPlatform platform;
    WindowDesc desc{};
    desc.title = "Engine Platform Test";
    desc.width = 640u;
    desc.height = 360u;
    desc.headless = false;

    REQUIRE(platform.initialize(desc));
    REQUIRE(platform.native_window() != nullptr);
    CHECK(!platform.should_close());
    CHECK(platform.framebuffer_size().x == 640u);
    CHECK(platform.framebuffer_size().y == 360u);

    platform.poll_events();
    CHECK(!platform.should_close());

    // Push synthetic key down (Confirm = Return)
    SDL_Event key_ev{};
    key_ev.type = SDL_EVENT_KEY_DOWN;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = true;
    REQUIRE(SDL_PushEvent(&key_ev));

    platform.poll_events();
    CHECK(platform.is_key_down(static_cast<u32>(SDL_SCANCODE_RETURN)));
    CHECK((platform.input_mask() & InputKeyConfirm) != 0u);

    CHECK((platform.pressed_mask() & InputKeyConfirm) != 0u);
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyConfirm) == 0u);

    // Releasing one of two aliases does not cancel the other.
    key_ev.key.scancode = SDL_SCANCODE_Z;
    REQUIRE(SDL_PushEvent(&key_ev));
    key_ev.type = SDL_EVENT_KEY_UP;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = false;
    REQUIRE(SDL_PushEvent(&key_ev));
    platform.poll_events();
    CHECK((platform.input_mask() & InputKeyConfirm) != 0u);

    // A quick tap can be released before the next simulation tick.
    key_ev.key.scancode = SDL_SCANCODE_H;
    key_ev.key.down = true;
    key_ev.type = SDL_EVENT_KEY_DOWN;
    REQUIRE(SDL_PushEvent(&key_ev));
    key_ev.type = SDL_EVENT_KEY_UP;
    key_ev.key.down = false;
    REQUIRE(SDL_PushEvent(&key_ev));
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyAuxWest) != 0u);
    CHECK((platform.pressed_mask() & InputKeyEscape) == 0u);
    CHECK((platform.input_mask() & InputKeyAuxWest) == 0u);

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = -1;
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    SDL_Event click{};
    click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    click.button.button = SDL_BUTTON_RIGHT;
    click.button.down = true;
    REQUIRE(SDL_PushEvent(&click));
    REQUIRE(SDL_PushEvent(&wheel));
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyUp) != 0u);
    CHECK((platform.input_mask() & InputKeyCancel) != 0u);
    CHECK((platform.input_mask() & InputKeyUp) == 0u);
    REQUIRE(SDL_PushEvent(&wheel));
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyUp) != 0u);

    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost));
    platform.poll_events();
    CHECK((platform.input_mask() & (InputKeyConfirm | InputKeyCancel)) == 0u);

    // Push synthetic quit event
    SDL_Event quit_ev{};
    quit_ev.type = SDL_EVENT_QUIT;
    REQUIRE(SDL_PushEvent(&quit_ev));

    platform.poll_events();
    CHECK(platform.should_close());

    platform.shutdown();
    CHECK(platform.native_window() == nullptr);
#else
    CHECK(true);
#endif
}

#if defined(ENGINE_HAS_SDL3)
TEST_CASE("platform: gamepad hotplug, stick dead zone, button hold and disconnect") {
    SdlWindowPlatform platform;
    REQUIRE(platform.initialize({}));
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    const auto id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(id != 0);
    platform.poll_events();
    auto* pad = SDL_GetGamepadFromID(id);
    REQUIRE(pad != nullptr);
    auto* stick = SDL_GetGamepadJoystick(pad);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 30000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -500));
    platform.poll_events();
    constexpr u32 active = InputKeyConfirm | InputKeyRight;
    CHECK((platform.pressed_mask() & active) == active);
    CHECK((platform.input_mask() & InputKeyUp) == 0u);
    platform.poll_events();
    CHECK((platform.pressed_mask() & active) == 0u);
    CHECK((platform.input_mask() & active) == active);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_BACK, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 8000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -8000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHTX, -20000));
    platform.poll_events();
    constexpr u32 clicks = InputKeyLeftStick | InputKeyRightStick | InputKeySelect;
    constexpr u32 diagonal = InputKeyRight | InputKeyUp | InputKeyPrevious;
    CHECK((platform.input_mask() & clicks) == clicks);
    CHECK((platform.input_mask() & diagonal) == diagonal);
    CHECK((platform.input_mask() & (InputKeyAction | InputKeyLeader)) == 0u);

    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767));
    platform.poll_events();
    constexpr u32 triggers = InputKeyLeftTrigger | InputKeyRightTrigger;
    CHECK((platform.input_mask() & triggers) == triggers);
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost));
    platform.poll_events();
    CHECK(platform.input_mask() == 0u);
    CHECK(platform.pressed_mask() == 0u);
    lost.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    REQUIRE(SDL_PushEvent(&lost));
    platform.poll_events();
    CHECK((platform.input_mask() & triggers) == triggers);

    REQUIRE(SDL_DetachVirtualJoystick(id));
    platform.poll_events();
    CHECK((platform.input_mask() & active) == 0u);
}
#endif

TEST_CASE("platform: input action map rebind, collision eviction, and TOML round-trip") {
    InputActionMap map;
    CHECK((map.action_mask_for_key(40u) & InputKeyConfirm) != 0u); // Return
    CHECK((map.action_mask_for_key(9u) & InputKeyAction) != 0u);   // F

    map.rebind_primary_key(InputKeyConfirm, 13u); // J
    CHECK((map.action_mask_for_key(13u) & InputKeyConfirm) != 0u);
    CHECK((map.action_mask_for_key(40u) & InputKeyConfirm) == 0u);

    // Rebinding Action onto J evicts Confirm from J cleanly.
    map.rebind_primary_key(InputKeyAction, 13u);
    CHECK((map.action_mask_for_key(13u) & InputKeyAction) != 0u);
    CHECK((map.action_mask_for_key(13u) & InputKeyConfirm) == 0u);

    map.rebind_primary_key(InputKeyCancel, 49u); // Backslash needs escaping in TOML.
    const Str toml = map.serialize_toml();
    InputActionMap restored;
    REQUIRE(restored.load_toml(toml));
    CHECK(restored.action_mask_for_key(49u) == InputKeyCancel);
    CHECK(restored.action_mask_for_key(13u) == map.action_mask_for_key(13u));

    CHECK_FALSE(restored.load_toml("[keyboard]\nconfirm = []\nconfirm = [\"Z\"]"));
    CHECK(restored.action_mask_for_key(13u) == InputKeyAction);
    restored.reset_defaults();
    CHECK((restored.action_mask_for_key(40u) & InputKeyConfirm) != 0u);
}

TEST_CASE("platform: host-only playback controls are optional rebindable bindings") {
    InputActionMap map;
    CHECK(InputKeyPause == (1u << 25u));
    CHECK(InputKeyFrameStep == (1u << 26u));
    CHECK(InputKeyFastForward == (1u << 27u));
    CHECK(InputKeyScreenshot == (1u << 28u));
    CHECK(map.action_name(InputKeyPause) == "pause");
    CHECK(map.action_name(InputKeyFrameStep) == "frame_step");
    CHECK(map.action_name(InputKeyFastForward) == "fast_forward");
    CHECK(map.action_name(InputKeyScreenshot) == "screenshot");
    CHECK((map.action_mask_for_key(19u) & InputKeyPause) != 0u);
    CHECK((map.action_mask_for_key(55u) & InputKeyFrameStep) != 0u);
    CHECK((map.action_mask_for_key(225u) & InputKeyFastForward) != 0u);
    CHECK((map.action_mask_for_key(69u) & InputKeyScreenshot) != 0u);

    // Partial TOML preserves defaults for omitted host controls.
    REQUIRE(map.load_toml("[keyboard]\nconfirm = [\"Key#40\"]\n"));
    CHECK((map.action_mask_for_key(19u) & InputKeyPause) != 0u);

    REQUIRE(map.load_toml("[keyboard]\npause = [\"Key#70\"]\nframe_step = []\n"
                          "fast_forward = [\"Key#71\"]\nscreenshot = [\"Key#72\"]\n"));
    CHECK(map.action_mask_for_key(70u) == InputKeyPause);
    CHECK(map.action_mask_for_key(71u) == InputKeyFastForward);
    CHECK(map.action_mask_for_key(72u) == InputKeyScreenshot);
    CHECK(map.action_mask_for_key(19u) == InputKeyNone);
    CHECK(map.action_mask_for_key(55u) == InputKeyNone);

    map.rebind_primary_key(InputKeyPause, 73u);
    CHECK(map.action_mask_for_key(73u) == InputKeyPause);
    CHECK(map.action_mask_for_key(70u) == InputKeyNone);
}

} // namespace
