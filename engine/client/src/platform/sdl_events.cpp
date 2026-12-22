#include "sdl_events.hpp"

#include <algorithm>
#include <cmath>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace client::detail {

#if defined(ENGINE_HAS_SDL3)
namespace {

void open_gamepad(std::vector<void*>& pads, SDL_JoystickID id) {
    const auto existing = [id](void* value) { return SDL_GetGamepadID(static_cast<SDL_Gamepad*>(value)) == id; };
    if (std::ranges::any_of(pads, existing)) return;
    if (auto* pad = SDL_OpenGamepad(id)) pads.push_back(pad);
}

u32 gamepad_mask(SDL_Gamepad* pad, const InputActionMap& map, Vec2& analog_out) {
    u32 mask = InputKeyNone;
    for (const auto& [button, bit] : map.gamepad_bindings()) {
        if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(button))) mask |= bit;
    }
    const auto axis = [pad](SDL_GamepadAxis id) {
        const auto raw = SDL_GetGamepadAxis(pad, id);
        return static_cast<f32>(raw) / (raw < 0 ? 32768.0f : 32767.0f);
    };
    if (axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >= 0.25f) mask |= InputKeyLeftTrigger;
    if (axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >= 0.25f) mask |= InputKeyRightTrigger;
    const Vec2 stick{axis(SDL_GAMEPAD_AXIS_LEFTX), axis(SDL_GAMEPAD_AXIS_LEFTY)};
    const f32 length = std::hypot(stick.x, stick.y);
    if (length >= 0.25f) {
        if (length > std::hypot(analog_out.x, analog_out.y)) analog_out = stick;
        // A radial dead zone preserves diagonals even near the edge of the dead zone.
        if (std::abs(stick.x) >= 0.35f * length) mask |= stick.x < 0 ? InputKeyLeft : InputKeyRight;
        if (std::abs(stick.y) >= 0.35f * length) mask |= stick.y < 0 ? InputKeyUp : InputKeyDown;
    }
    const Vec2 camera{axis(SDL_GAMEPAD_AXIS_RIGHTX), axis(SDL_GAMEPAD_AXIS_RIGHTY)};
    if (std::hypot(camera.x, camera.y) >= 0.35f && std::abs(camera.x) >= std::abs(camera.y))
        mask |= camera.x < 0 ? InputKeyPrevious : InputKeyNext;
    return mask;
}

void remove_gamepad(std::vector<void*>& pads, SDL_JoystickID id) {
    std::erase_if(pads, [id](void* value) {
        auto* pad = static_cast<SDL_Gamepad*>(value);
        if (SDL_GetGamepadID(pad) != id) return false;
        SDL_CloseGamepad(pad);
        return true;
    });
}

void handle_key_event(const SDL_Event& ev, PollState& state) {
    const auto sc = static_cast<usize>(ev.key.scancode);
    if (!state.has_focus || sc >= state.key_down_size) return;
    if (ev.key.down && (!ev.key.repeat || state.text_input_enabled)) {
        state.pressed_scancodes.push_back(static_cast<u32>(sc));
    }
    if (ev.key.repeat) return;
    state.key_down[sc] = ev.key.down ? 1u : 0u;
    if (!ev.key.down) return;
    state.last_pressed_scancode = static_cast<u32>(sc);
    state.pressed_mask |= state.action_map.action_mask_for_key(state.last_pressed_scancode);
}

void handle_mouse_button_event(const SDL_Event& ev, PollState& state) {
    if (!state.has_focus) return;
    if (ev.button.button != SDL_BUTTON_LEFT && ev.button.button != SDL_BUTTON_RIGHT) return;
    const u32 bit = ev.button.button == SDL_BUTTON_LEFT ? InputKeyConfirm : InputKeyCancel;
    if (ev.button.down) {
        state.mouse_mask |= bit;
        state.pressed_mask |= bit;
    } else {
        state.mouse_mask &= ~bit;
    }
}

void handle_mouse_wheel_event(const SDL_Event& ev, PollState& state) {
    if (!state.has_focus) return;
    const auto y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
    if (y > 0) state.pressed_mask |= InputKeyUp;
    if (y < 0) state.pressed_mask |= InputKeyDown;
}

bool handle_gamepad_event(const SDL_Event& ev, PollState& state) {
    switch (ev.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        open_gamepad(state.gamepads, ev.gdevice.which);
        return true;
    case SDL_EVENT_GAMEPAD_REMOVED:
        remove_gamepad(state.gamepads, ev.gdevice.which);
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (state.has_focus) {
            state.pressed_mask |= state.action_map.action_mask_for_gamepad_button(static_cast<u32>(ev.gbutton.button));
        }
        return true;
    default:
        return false;
    }
}

bool handle_window_event(const SDL_Event& ev, PollState& state) {
    switch (ev.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        state.should_close = true;
        return true;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        if (ev.window.data1 > 0 && ev.window.data2 > 0) {
            state.size = UVec2{static_cast<u32>(ev.window.data1), static_cast<u32>(ev.window.data2)};
        }
        return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        state.has_focus = false;
        std::fill_n(state.key_down, state.key_down_size, static_cast<u8>(0u));
        state.mouse_mask = state.pressed_mask = InputKeyNone;
        state.analog_move = Vec2{0.0f, 0.0f};
        state.text_input_buffer.clear();
        state.pressed_scancodes.clear();
        return true;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        state.has_focus = true;
        return true;
    default:
        return false;
    }
}

void handle_sdl_event(const SDL_Event& ev, PollState& state) {
    if (handle_gamepad_event(ev, state) || handle_window_event(ev, state)) return;
    switch (ev.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        handle_key_event(ev, state);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (state.has_focus && state.text_input_enabled && ev.text.text != nullptr) {
            state.text_input_buffer += ev.text.text;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        handle_mouse_button_event(ev, state);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        handle_mouse_wheel_event(ev, state);
        break;
    default:
        break;
    }
}

u32 merge_held_inputs(u32 mouse_mask, const u8* key_down, usize key_down_size, const InputActionMap& action_map,
                      bool has_focus, const std::vector<void*>& gamepads, Vec2& analog_move) {
    u32 held = mouse_mask;
    for (const auto& [key, bit] : action_map.key_bindings()) {
        if (key < key_down_size && key_down[key] != 0u) held |= bit;
    }
    analog_move = Vec2{0.0f, 0.0f};
    if (has_focus) {
        for (auto* pad : gamepads) held |= gamepad_mask(static_cast<SDL_Gamepad*>(pad), action_map, analog_move);
    }
    return held;
}

} // namespace
#endif

void open_connected_gamepads(std::vector<void*>& gamepads) {
#if defined(ENGINE_HAS_SDL3)
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) open_gamepad(gamepads, ids[i]);
    SDL_free(ids);
#else
    (void)gamepads;
#endif
}

void poll_sdl_events(PollState& state, u32& input_mask) {
#if defined(ENGINE_HAS_SDL3)
    state.pressed_mask = InputKeyNone;
    state.last_pressed_scancode = 0u;
    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) handle_sdl_event(ev, state);

    // Merge devices after processing releases. Two controls can hold the same action.
    const u32 held = merge_held_inputs(state.mouse_mask, state.key_down, state.key_down_size, state.action_map,
                                       state.has_focus, state.gamepads, state.analog_move);
    state.pressed_mask |= held & ~input_mask;
    input_mask = held;
#else
    (void)state;
    (void)input_mask;
#endif
}

void close_all_gamepads(std::vector<void*>& gamepads) noexcept {
#if defined(ENGINE_HAS_SDL3)
    for (auto* pad : gamepads) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
#endif
    gamepads.clear();
}

void rumble_gamepads(const std::vector<void*>& gamepads, f32 low_frequency, f32 high_frequency,
                     u32 duration_ms) noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (duration_ms == 0u || gamepads.empty()) return;
    const auto low = static_cast<u16>(std::clamp(low_frequency, 0.0f, 1.0f) * 65535.0f);
    const auto high = static_cast<u16>(std::clamp(high_frequency, 0.0f, 1.0f) * 65535.0f);
    for (auto* pad : gamepads) {
        (void)SDL_RumbleGamepad(static_cast<SDL_Gamepad*>(pad), low, high, duration_ms);
    }
#else
    (void)gamepads;
    (void)low_frequency;
    (void)high_frequency;
    (void)duration_ms;
#endif
}

} // namespace client::detail
