#pragma once

#include <engine/client/platform.hpp>

#include <vector>

namespace client::detail {

struct PollState {
    void* window;
    bool& should_close;
    UVec2& size;
    DisplayInput& display_input;
    WidescreenLayout& display_layout;
    bool& has_focus;
    std::vector<void*>& gamepads;
    const InputActionMap& action_map;
    u32& pressed_mask;
    u32& mouse_mask;
    u32& last_pressed_scancode;
    Vec2& analog_move;
    MouseState& mouse_state;
    bool& editor_toggle_pressed;
    u8* key_down;
    usize key_down_size;
    bool& text_input_enabled;
    Str& text_input_buffer;
    std::vector<u32>& pressed_scancodes;
};

void RefreshWindowDisplayMetrics(void* window, UVec2& size, DisplayInput& display_input,
                                 WidescreenLayout& display_layout) noexcept;
void OpenConnectedGamepads(std::vector<void*>& gamepads);
void PollSdlEvents(PollState& state, u32& input_mask);
void CloseAllGamepads(std::vector<void*>& gamepads) noexcept;
void RumbleGamepads(const std::vector<void*>& gamepads, f32 low_frequency, f32 high_frequency,
                    u32 duration_ms) noexcept;

} // namespace client::detail
