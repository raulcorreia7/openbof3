#include <engine/client/platform.hpp>

#include <doctest/doctest.h>

#if defined(ENGINE_HAS_SDL3)
#include <SDL3/SDL.h>
#endif

namespace {

using namespace engine::client;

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

} // namespace
