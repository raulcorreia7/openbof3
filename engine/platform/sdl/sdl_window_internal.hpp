#pragma once

#include <engine/platform/sdl/window.hpp>

#ifdef ENGINE_HAS_SDL3
  #include <SDL3/SDL.h>

namespace platform {

struct SdlWindowHost::EventPump {
    SdlWindowHost& host;

    void Dispatch(const SDL_Event& event) const;
    void HandleInput(const SDL_Event& event) const;
    void HandleKey(const SDL_KeyboardEvent& key) const;
};

} // namespace platform
#endif
