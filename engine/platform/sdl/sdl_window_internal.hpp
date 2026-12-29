#pragma once

#include <engine/platform/sdl/window.hpp>

#include <span>
#include <vector>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace platform::detail {

#if defined(ENGINE_HAS_SDL3)
[[nodiscard]] Str ResolveGamepadName(SDL_Gamepad* pad);
void OpenAllGamepads(std::vector<void*>& pads, Str& active_gamepad_name);
[[nodiscard]] RawGamepadState SampleGamepads(const std::vector<void*>& pads) noexcept;
void HandleFocusLost(bool& has_focus, std::span<u8> key_down, MouseState& mouse_state, RawGamepadState& gamepad_state,
                     Str& text_buf, std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys,
                     std::vector<u32>& frame_pressed_gamepad_buttons) noexcept;
void HandleInputSdlEvent(const SDL_Event& ev, const DisplayMetrics& metrics, UVec2 size, bool has_focus,
                         bool text_enabled, std::vector<void*>& gamepads, Str& active_gamepad_name, bool& using_gamepad,
                         std::span<u8> key_down, u32& last_scancode, MouseState& mouse_state, Str& text_buf,
                         std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys,
                         std::vector<u32>& frame_pressed_gamepad_buttons);
#endif

} // namespace platform::detail
