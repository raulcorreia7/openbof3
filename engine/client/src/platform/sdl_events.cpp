#include "sdl_events.hpp"

#include <algorithm>
#include <cmath>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace client::detail {

#if defined(ENGINE_HAS_SDL3)
namespace {

void OpenGamepad(std::vector<void*>& pads, SDL_JoystickID id) {
    const auto existing = [id](void* value) { return SDL_GetGamepadID(static_cast<SDL_Gamepad*>(value)) == id; };
    if (std::ranges::any_of(pads, existing)) return;
    if (auto* pad = SDL_OpenGamepad(id)) pads.push_back(pad);
}

u32 GamepadMask(SDL_Gamepad* pad, const InputActionMap& map, Vec2& analog_out) {
    constexpr f32 kAxisNegativeFullScale = 32768.0f;
    constexpr f32 kAxisPositiveFullScale = 32767.0f;
    constexpr f32 kTriggerPressThreshold = 0.25f;
    constexpr f32 kLeftStickDeadzone = 0.25f;
    constexpr f32 kLeftStickDirectionRatio = 0.35f;
    constexpr f32 kRightStickThreshold = 0.35f;
    u32 mask = InputKeyNone;
    for (const auto& [button, bit] : map.GamepadBindings()) {
        if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(button))) mask |= bit;
    }
    const auto axis = [pad](SDL_GamepadAxis id) {
        const auto raw = SDL_GetGamepadAxis(pad, id);
        return static_cast<f32>(raw) / (raw < 0 ? kAxisNegativeFullScale : kAxisPositiveFullScale);
    };
    if (axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >= kTriggerPressThreshold) mask |= InputKeyLeftTrigger;
    if (axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >= kTriggerPressThreshold) mask |= InputKeyRightTrigger;
    const Vec2 stick{axis(SDL_GAMEPAD_AXIS_LEFTX), axis(SDL_GAMEPAD_AXIS_LEFTY)};
    const f32 length = std::hypot(stick.x, stick.y);
    if (length >= kLeftStickDeadzone) {
        if (length > std::hypot(analog_out.x, analog_out.y)) analog_out = stick;
        // A radial dead zone preserves diagonals even near the edge of the dead zone.
        if (std::abs(stick.x) >= kLeftStickDirectionRatio * length) mask |= stick.x < 0 ? InputKeyLeft : InputKeyRight;
        if (std::abs(stick.y) >= kLeftStickDirectionRatio * length) mask |= stick.y < 0 ? InputKeyUp : InputKeyDown;
    }
    const Vec2 camera{axis(SDL_GAMEPAD_AXIS_RIGHTX), axis(SDL_GAMEPAD_AXIS_RIGHTY)};
    if (std::hypot(camera.x, camera.y) >= kRightStickThreshold && std::abs(camera.x) >= std::abs(camera.y))
        mask |= camera.x < 0 ? InputKeyPrevious : InputKeyNext;
    return mask;
}

void RemoveGamepad(std::vector<void*>& pads, SDL_JoystickID id) {
    std::erase_if(pads, [id](void* value) {
        auto* pad = static_cast<SDL_Gamepad*>(value);
        if (SDL_GetGamepadID(pad) != id) return false;
        SDL_CloseGamepad(pad);
        return true;
    });
}

void HandleKeyEvent(const SDL_Event& ev, PollState& state) {
    const auto sc = static_cast<usize>(ev.key.scancode);
    if (!state.has_focus || sc >= state.key_down_size) return;
    if (ev.key.down && (!ev.key.repeat || state.text_input_enabled)) {
        state.pressed_scancodes.push_back(static_cast<u32>(sc));
    }
    if (ev.key.repeat) return;
    state.key_down[sc] = ev.key.down ? 1u : 0u;
    if (!ev.key.down) return;
    state.last_pressed_scancode = static_cast<u32>(sc);
    if (ev.key.scancode == SDL_SCANCODE_F12) state.editor_toggle_pressed = true;
    state.pressed_mask |= state.action_map.ActionMaskForKey(state.last_pressed_scancode);
}

Vec2 NormalizeMousePos(void* window, f32 x, f32 y, UVec2 size) noexcept {
    f32 w = static_cast<f32>(size.x);
    f32 h = static_cast<f32>(size.y);
    if (window != nullptr) {
        int log_w = 0;
        int log_h = 0;
        if (SDL_GetWindowSize(static_cast<SDL_Window*>(window), &log_w, &log_h) && log_w > 0 && log_h > 0) {
            w = static_cast<f32>(log_w);
            h = static_cast<f32>(log_h);
        }
    }
    const f32 nx = w > 0.0f ? std::clamp(x / w, 0.0f, 1.0f) : 0.5f;
    const f32 ny = h > 0.0f ? std::clamp(y / h, 0.0f, 1.0f) : 0.5f;
    return {nx, ny};
}

u8 MouseButtonBit(u8 button) noexcept {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return kMouseButtonLeft;
    case SDL_BUTTON_RIGHT:
        return kMouseButtonRight;
    case SDL_BUTTON_MIDDLE:
        return kMouseButtonMiddle;
    default:
        return 0u;
    }
}

void HandleMouseMotionEvent(const SDL_Event& ev, PollState& state) noexcept {
    if (!state.has_focus) return;
    state.mouse_state.normalized_pos = NormalizeMousePos(state.window, ev.motion.x, ev.motion.y, state.size);
}

void HandleMouseButtonEvent(const SDL_Event& ev, PollState& state) {
    if (!state.has_focus) return;
    state.mouse_state.normalized_pos = NormalizeMousePos(state.window, ev.button.x, ev.button.y, state.size);
    const u8 mouse_bit = MouseButtonBit(ev.button.button);
    if (mouse_bit != 0u) {
        if (ev.button.down) {
            state.mouse_state.held_buttons |= mouse_bit;
            state.mouse_state.pressed_buttons |= mouse_bit;
        } else {
            state.mouse_state.held_buttons &= static_cast<u8>(~mouse_bit);
        }
    }
    if (ev.button.button != SDL_BUTTON_LEFT && ev.button.button != SDL_BUTTON_RIGHT) return;
    const u32 bit = ev.button.button == SDL_BUTTON_LEFT ? InputKeyConfirm : InputKeyCancel;
    if (ev.button.down) {
        state.mouse_mask |= bit;
        state.pressed_mask |= bit;
    } else {
        state.mouse_mask &= ~bit;
    }
}

void HandleMouseWheelEvent(const SDL_Event& ev, PollState& state) {
    if (!state.has_focus) return;
    const f32 y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
    state.mouse_state.wheel_y += static_cast<i32>(std::lround(y));
    if (y > 0.0f) state.pressed_mask |= InputKeyUp;
    if (y < 0.0f) state.pressed_mask |= InputKeyDown;
}

bool HandleGamepadEvent(const SDL_Event& ev, PollState& state) {
    switch (ev.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        OpenGamepad(state.gamepads, ev.gdevice.which);
        return true;
    case SDL_EVENT_GAMEPAD_REMOVED:
        RemoveGamepad(state.gamepads, ev.gdevice.which);
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (state.has_focus) {
            state.pressed_mask |= state.action_map.ActionMaskForGamepadButton(static_cast<u32>(ev.gbutton.button));
        }
        return true;
    default:
        return false;
    }
}

bool HandleWindowEvent(const SDL_Event& ev, PollState& state) {
    switch (ev.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        state.should_close = true;
        return true;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_DISPLAY_ORIENTATION:
        RefreshWindowDisplayMetrics(state.window, state.size, state.display_input, state.display_layout);
        return true;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        RefreshWindowDisplayMetrics(state.window, state.size, state.display_input, state.display_layout);
        if (ev.window.data1 > 0 && ev.window.data2 > 0) {
            state.size = UVec2{static_cast<u32>(ev.window.data1), static_cast<u32>(ev.window.data2)};
            state.display_input.drawable_width = ev.window.data1;
            state.display_input.drawable_height = ev.window.data2;
            state.display_layout = DetectWidescreenLayout(state.display_input);
        }
        return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        state.has_focus = false;
        std::fill_n(state.key_down, state.key_down_size, static_cast<u8>(0u));
        state.mouse_mask = state.pressed_mask = InputKeyNone;
        state.analog_move = Vec2{0.0f, 0.0f};
        state.mouse_state.held_buttons = 0u;
        state.mouse_state.pressed_buttons = 0u;
        state.mouse_state.wheel_y = 0;
        state.editor_toggle_pressed = false;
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

void HandleSdlEvent(const SDL_Event& ev, PollState& state) {
    if (HandleGamepadEvent(ev, state) || HandleWindowEvent(ev, state)) return;
    switch (ev.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        HandleKeyEvent(ev, state);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (state.has_focus && state.text_input_enabled && ev.text.text != nullptr) {
            state.text_input_buffer += ev.text.text;
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        HandleMouseMotionEvent(ev, state);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        HandleMouseButtonEvent(ev, state);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        HandleMouseWheelEvent(ev, state);
        break;
    default:
        break;
    }
}

u32 MergeHeldInputs(u32 mouse_mask, const u8* key_down, usize key_down_size, const InputActionMap& action_map,
                    bool has_focus, const std::vector<void*>& gamepads, Vec2& analog_move) {
    u32 held = mouse_mask;
    for (const auto& [key, bit] : action_map.KeyBindings()) {
        if (key < key_down_size && key_down[key] != 0u) held |= bit;
    }
    analog_move = Vec2{0.0f, 0.0f};
    if (has_focus) {
        for (auto* pad : gamepads) held |= GamepadMask(static_cast<SDL_Gamepad*>(pad), action_map, analog_move);
    }
    return held;
}

} // namespace
#endif

void RefreshWindowDisplayMetrics(void* window, UVec2& size, DisplayInput& display_input,
                                 WidescreenLayout& display_layout) noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (window == nullptr) return;
    auto* win = static_cast<SDL_Window*>(window);
    int log_w = 0;
    int log_h = 0;
    const bool has_log = SDL_GetWindowSize(win, &log_w, &log_h) && log_w > 0 && log_h > 0;
    int px_w = 0;
    int px_h = 0;
    const bool has_px = SDL_GetWindowSizeInPixels(win, &px_w, &px_h) && px_w > 0 && px_h > 0;
    if (has_px) {
        size = UVec2{static_cast<u32>(px_w), static_cast<u32>(px_h)};
        display_input.drawable_width = px_w;
        display_input.drawable_height = px_h;
    } else if (has_log) {
        size = UVec2{static_cast<u32>(log_w), static_cast<u32>(log_h)};
        display_input.drawable_width = log_w;
        display_input.drawable_height = log_h;
    }
    if (has_log) {
        display_input.logical_width = log_w;
        display_input.logical_height = log_h;
    } else if (has_px) {
        display_input.logical_width = px_w;
        display_input.logical_height = px_h;
    }
    SDL_Rect safe{};
    if (SDL_GetWindowSafeArea(win, &safe) && safe.w > 0 && safe.h > 0) {
        display_input.safe_area_logical = DisplayRectPx{safe.x, safe.y, safe.w, safe.h};
    } else {
        display_input.safe_area_logical =
            DisplayRectPx{0, 0, display_input.logical_width, display_input.logical_height};
    }
    const float scale = SDL_GetWindowDisplayScale(win);
    display_input.display_scale = (scale > 0.0f) ? scale : 1.0f;
    display_layout = DetectWidescreenLayout(display_input);
#else
    (void)window;
    (void)size;
    (void)display_input;
    (void)display_layout;
#endif
}

void OpenConnectedGamepads(std::vector<void*>& gamepads) {
#if defined(ENGINE_HAS_SDL3)
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) OpenGamepad(gamepads, ids[i]);
    SDL_free(ids);
#else
    (void)gamepads;
#endif
}

void PollSdlEvents(PollState& state, u32& input_mask) {
#if defined(ENGINE_HAS_SDL3)
    state.pressed_mask = InputKeyNone;
    state.last_pressed_scancode = 0u;
    state.mouse_state.pressed_buttons = 0u;
    state.mouse_state.wheel_y = 0;
    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) HandleSdlEvent(ev, state);

    // Merge devices after processing releases. Two controls can hold the same action.
    const u32 held = MergeHeldInputs(state.mouse_mask, state.key_down, state.key_down_size, state.action_map,
                                     state.has_focus, state.gamepads, state.analog_move);
    state.pressed_mask |= held & ~input_mask;
    input_mask = held;
#else
    (void)state;
    (void)input_mask;
#endif
}

void CloseAllGamepads(std::vector<void*>& gamepads) noexcept {
#if defined(ENGINE_HAS_SDL3)
    for (auto* pad : gamepads) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
#endif
    gamepads.clear();
}

void RumbleGamepads(const std::vector<void*>& gamepads, f32 low_frequency, f32 high_frequency,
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
