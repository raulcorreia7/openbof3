#include <engine/client/platform.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace engine::client {

namespace {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;

#if defined(ENGINE_HAS_SDL3)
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

struct PollState {
    bool& should_close;
    UVec2& size;
    bool& has_focus;
    std::vector<void*>& gamepads;
    const InputActionMap& action_map;
    u32& pressed_mask;
    u32& mouse_mask;
    u32& last_pressed_scancode;
    Vec2& analog_move;
    u8* key_down;
    usize key_down_size;
    bool& text_input_enabled;
    Str& text_input_buffer;
    std::vector<u32>& pressed_scancodes;
};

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
#endif

} // namespace

bool save_png_rgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
#if defined(ENGINE_HAS_SDL3)
  #if SDL_VERSION_ATLEAST(3, 4, 0)
    if (path == nullptr || width == 0 || height == 0 || width > std::numeric_limits<int>::max() / 4 ||
        height > std::numeric_limits<int>::max() || static_cast<u64>(width) * height * 4 != pixels.size()) {
        return false;
    }
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height),
                                                 SDL_PIXELFORMAT_RGBA32, pixels.data(), static_cast<int>(width * 4));
    if (surface == nullptr) return false;
    const bool saved = SDL_SavePNG(surface, path);
    SDL_DestroySurface(surface);
    return saved;
  #endif
#endif
    (void)path;
    (void)width;
    (void)height;
    (void)pixels;
    return false;
}

u64 query_system_ram_mb() noexcept {
#if defined(ENGINE_HAS_SDL3)
    const int ram_mb = SDL_GetSystemRAM();
    return ram_mb > 0 ? static_cast<u64>(ram_mb) : 0u;
#else
    return 0u;
#endif
}

Str resolve_default_module_path(StrView compiled, StrView argv0) {
    if (compiled.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path module = path_from_utf8(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return Str{compiled};

    fs::path base;
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = path_from_utf8(dir);
#endif
    if (base.empty()) {
        const fs::path argv_path = path_from_utf8(argv0.empty() ? StrView{"openbof"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return Str{compiled};
    }
    return path_to_utf8((base / ".." / "lib" / module).lexically_normal());
}

bool HeadlessPlatform::initialize(const WindowDesc& desc) {
    size_ = UVec2{desc.width, desc.height};
    closed_ = false;
    return true;
}

void HeadlessPlatform::poll_events() {}

void HeadlessPlatform::shutdown() {
    closed_ = true;
}

SdlWindowPlatform::~SdlWindowPlatform() {
    shutdown();
}

bool SdlWindowPlatform::initialize(const WindowDesc& desc) {
#if defined(ENGINE_HAS_SDL3)
    shutdown();
    // Each owner holds a subsystem reference until its own shutdown.
    video_inited_ = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (!video_inited_) return false;
    gamepad_inited_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);

    const int w = static_cast<int>(desc.width > 0u ? desc.width : 1280u);
    const int h = static_cast<int>(desc.height > 0u ? desc.height : 720u);
    const SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | (desc.fullscreen ? SDL_WINDOW_FULLSCREEN : 0u);
    SDL_Window* win = SDL_CreateWindow(desc.title.c_str(), w, h, flags);
    if (win == nullptr) {
        shutdown();
        return false;
    }

    window_ = win;
    if (gamepad_inited_) {
        int count = 0;
        auto* ids = SDL_GetGamepads(&count);
        for (int i = 0; i < count; ++i) open_gamepad(gamepads_, ids[i]);
        SDL_free(ids);
    }
    int px_w = w;
    int px_h = h;
    if (SDL_GetWindowSizeInPixels(win, &px_w, &px_h) && px_w > 0 && px_h > 0) {
        size_ = UVec2{static_cast<u32>(px_w), static_cast<u32>(px_h)};
    } else {
        size_ = UVec2{static_cast<u32>(w), static_cast<u32>(h)};
    }
    should_close_ = false;
    has_focus_ = true;
    input_mask_ = InputKeyNone;
    key_down_.fill(0u);
    return true;
#else
    (void)desc;
    return false;
#endif
}

void SdlWindowPlatform::wait_event_timeout_ms(i32 timeout_ms) {
#if defined(ENGINE_HAS_SDL3)
    // A null destination waits without removing the oldest input event.
    (void)SDL_WaitEventTimeout(nullptr, std::max<i32>(0, timeout_ms));
    poll_events();
#else
    (void)timeout_ms;
#endif
}

void SdlWindowPlatform::poll_events() {
#if defined(ENGINE_HAS_SDL3)
    pressed_mask_ = InputKeyNone;
    last_pressed_scancode_ = 0u;
    PollState state{should_close_,      size_,
                    has_focus_,         gamepads_,
                    action_map_,        pressed_mask_,
                    mouse_mask_,        last_pressed_scancode_,
                    analog_move_,       key_down_.data(),
                    key_down_.size(),   text_input_enabled_,
                    text_input_buffer_, pressed_scancodes_};
    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) handle_sdl_event(ev, state);

    // Merge devices after processing releases. Two controls can hold the same action.
    const u32 held = merge_held_inputs(mouse_mask_, key_down_.data(), key_down_.size(), action_map_, has_focus_,
                                       gamepads_, analog_move_);
    pressed_mask_ |= held & ~input_mask_;
    input_mask_ = held;
#endif
}

void SdlWindowPlatform::set_text_input_enabled(bool enabled) noexcept {
    text_input_enabled_ = enabled;
    if (!enabled) text_input_buffer_.clear();
#if defined(ENGINE_HAS_SDL3)
    if (window_ == nullptr) return;
    auto* win = static_cast<SDL_Window*>(window_);
    if (enabled) {
        (void)SDL_StartTextInput(win);
    } else {
        (void)SDL_StopTextInput(win);
    }
#endif
}

Str SdlWindowPlatform::take_text_input() {
    Str out;
    out.swap(text_input_buffer_);
    return out;
}

std::vector<u32> SdlWindowPlatform::drain_pressed_scancodes() {
    std::vector<u32> out;
    out.swap(pressed_scancodes_);
    return out;
}

void SdlWindowPlatform::rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (duration_ms == 0u || gamepads_.empty()) return;
    const auto low = static_cast<u16>(std::clamp(low_frequency, 0.0f, 1.0f) * 65535.0f);
    const auto high = static_cast<u16>(std::clamp(high_frequency, 0.0f, 1.0f) * 65535.0f);
    for (auto* pad : gamepads_) {
        (void)SDL_RumbleGamepad(static_cast<SDL_Gamepad*>(pad), low, high, duration_ms);
    }
#else
    (void)low_frequency;
    (void)high_frequency;
    (void)duration_ms;
#endif
}

void SdlWindowPlatform::shutdown() {
#if defined(ENGINE_HAS_SDL3)
    for (auto* pad : gamepads_) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
    gamepads_.clear();
    if (window_ != nullptr) {
        if (text_input_enabled_) (void)SDL_StopTextInput(static_cast<SDL_Window*>(window_));
        SDL_DestroyWindow(static_cast<SDL_Window*>(window_));
        window_ = nullptr;
    }
    if (gamepad_inited_) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        gamepad_inited_ = false;
    }
    if (video_inited_) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        video_inited_ = false;
    }
#endif
    should_close_ = true;
    text_input_enabled_ = false;
    mouse_mask_ = pressed_mask_ = input_mask_ = last_pressed_scancode_ = InputKeyNone;
    analog_move_ = Vec2{0.0f, 0.0f};
    key_down_.fill(0u);
    text_input_buffer_.clear();
    pressed_scancodes_.clear();
}

bool SdlWindowPlatform::is_key_down(u32 scancode) const noexcept {
    if (scancode >= key_down_.size()) return false;
    return key_down_[scancode] != 0u;
}

} // namespace engine::client
