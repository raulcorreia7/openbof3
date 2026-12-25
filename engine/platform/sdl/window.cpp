#include <engine/core/format_adapters.hpp>
#include <engine/core/raii/unique_resource.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <platform/input_controller.hpp>
#include <platform/window.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace platform {

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;

constexpr u32 kRgbaBytesPerPixel = 4u;
constexpr u32 kMaxGamepadButtonBits = 64u;
constexpr f32 kMaxRumbleScale = 65535.0f;
constexpr f32 kAxisNegativeFullScale = 32768.0f;
constexpr f32 kAxisPositiveFullScale = 32767.0f;

#if defined(ENGINE_HAS_SDL3)
void RefreshWindowMetrics(void* window, UVec2& size, DisplayMetrics& metrics) noexcept {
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
        metrics.drawable_width = px_w;
        metrics.drawable_height = px_h;
    } else if (has_log) {
        size = UVec2{static_cast<u32>(log_w), static_cast<u32>(log_h)};
        metrics.drawable_width = log_w;
        metrics.drawable_height = log_h;
    }
    if (has_log) {
        metrics.logical_width = log_w;
        metrics.logical_height = log_h;
    } else if (has_px) {
        metrics.logical_width = px_w;
        metrics.logical_height = px_h;
    }
    SDL_Rect safe{};
    if (SDL_GetWindowSafeArea(win, &safe) && safe.w > 0 && safe.h > 0) {
        metrics.safe_x = safe.x;
        metrics.safe_y = safe.y;
        metrics.safe_w = safe.w;
        metrics.safe_h = safe.h;
    } else {
        metrics.safe_x = 0;
        metrics.safe_y = 0;
        metrics.safe_w = metrics.logical_width;
        metrics.safe_h = metrics.logical_height;
    }
    const f32 scale = SDL_GetWindowDisplayScale(win);
    metrics.display_scale = (scale > 0.0f) ? scale : 1.0f;
}

void OpenGamepadById(std::vector<void*>& pads, SDL_JoystickID id) {
    const auto matches = [id](void* value) { return SDL_GetGamepadID(static_cast<SDL_Gamepad*>(value)) == id; };
    if (std::ranges::any_of(pads, matches)) return;
    if (auto* pad = SDL_OpenGamepad(id)) pads.push_back(pad);
}

void RemoveGamepadById(std::vector<void*>& pads, SDL_JoystickID id) {
    std::erase_if(pads, [id](void* value) {
        auto* pad = static_cast<SDL_Gamepad*>(value);
        if (SDL_GetGamepadID(pad) != id) return false;
        SDL_CloseGamepad(pad);
        return true;
    });
}

void OpenAllGamepads(std::vector<void*>& pads) {
    int count = 0;
    auto* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) OpenGamepadById(pads, ids[i]);
    SDL_free(ids);
}

f32 ReadGamepadAxis(SDL_Gamepad* pad, SDL_GamepadAxis axis) noexcept {
    const auto raw = SDL_GetGamepadAxis(pad, axis);
    return static_cast<f32>(raw) / (raw < 0 ? kAxisNegativeFullScale : kAxisPositiveFullScale);
}

u8 TranslateMouseButton(u8 button) noexcept {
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

Vec2 NormalizeMouseCoords(void* window, f32 x, f32 y, UVec2 size) noexcept {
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
    return Vec2{nx, ny};
}

RawGamepadState SampleGamepads(const std::vector<void*>& pads) noexcept {
    RawGamepadState out{};
    constexpr int kMaxButtons = std::min<int>(SDL_GAMEPAD_BUTTON_COUNT, static_cast<int>(kMaxGamepadButtonBits));
    for (void* raw : pads) {
        auto* pad = static_cast<SDL_Gamepad*>(raw);
        for (int b = 0; b < kMaxButtons; ++b) {
            if (SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(b))) {
                out.buttons_down_mask |= (u64{1u} << static_cast<u32>(b));
            }
        }
        const Vec2 left{ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY)};
        const Vec2 right{ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY)};
        if (std::hypot(left.x, left.y) > std::hypot(out.left_stick.x, out.left_stick.y)) out.left_stick = left;
        if (std::hypot(right.x, right.y) > std::hypot(out.right_stick.x, out.right_stick.y)) out.right_stick = right;
        out.left_trigger = std::max(out.left_trigger, ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        out.right_trigger = std::max(out.right_trigger, ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    }
    return out;
}

void FeedGamepadsToController(const RawGamepadState& state, InputController& controller) noexcept {
    for (const auto& [button, action] : controller.GamepadBindings()) {
        (void)action;
        const bool down = button < kMaxGamepadButtonBits && (state.buttons_down_mask & (u64{1u} << button)) != 0u;
        controller.SetGamepadButtonState(button, down);
    }
    controller.SetAnalogAxes(state.left_stick, state.right_stick, state.left_trigger, state.right_trigger);
}

void HandleFocusLost(bool& has_focus, std::span<u8> key_down, MouseState& mouse_state, RawGamepadState& gamepad_state,
                     Str& text_buf, std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys,
                     std::vector<u32>& frame_pressed_gamepad_buttons, InputController& controller) noexcept {
    has_focus = false;
    std::ranges::fill(key_down, static_cast<u8>(0u));
    mouse_state.held_buttons = 0u;
    mouse_state.pressed_buttons = 0u;
    mouse_state.wheel_y = 0;
    gamepad_state = RawGamepadState{};
    text_buf.clear();
    pressed_scancodes.clear();
    frame_pressed_keys.clear();
    frame_pressed_gamepad_buttons.clear();
    controller.ClearAllInputs();
}

void HandleKeyEventSdl(const SDL_Event& ev, bool has_focus, bool text_enabled, std::span<u8> key_down,
                       u32& last_scancode, std::vector<u32>& pressed_scancodes, std::vector<u32>& frame_pressed_keys,
                       InputController& controller) {
    const auto sc = static_cast<usize>(ev.key.scancode);
    if (!has_focus || sc >= key_down.size()) return;
    if (ev.key.down && (!ev.key.repeat || text_enabled)) pressed_scancodes.push_back(static_cast<u32>(sc));
    controller.SetKeyState(static_cast<u32>(sc), ev.key.down, ev.key.repeat);
    if (ev.key.repeat) return;
    key_down[sc] = ev.key.down ? 1u : 0u;
    if (ev.key.down) {
        last_scancode = static_cast<u32>(sc);
        frame_pressed_keys.push_back(static_cast<u32>(sc));
    }
}

void HandleMouseEventSdl(const SDL_Event& ev, void* window, UVec2 size, MouseState& mouse_state) noexcept {
    if (ev.type == SDL_EVENT_MOUSE_MOTION) {
        mouse_state.normalized_pos = NormalizeMouseCoords(window, ev.motion.x, ev.motion.y, size);
        return;
    }
    if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
        const f32 y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
        mouse_state.wheel_y += static_cast<i32>(std::lround(y));
        return;
    }
    mouse_state.normalized_pos = NormalizeMouseCoords(window, ev.button.x, ev.button.y, size);
    const u8 bit = TranslateMouseButton(ev.button.button);
    if (bit == 0u) return;
    if (ev.button.down) {
        mouse_state.held_buttons |= bit;
        mouse_state.pressed_buttons |= bit;
    } else {
        mouse_state.held_buttons &= static_cast<u8>(~bit);
    }
}

bool HandleWindowSdlEvent(const SDL_Event& ev, void* window, UVec2& size, DisplayMetrics& metrics, bool& should_close,
                          bool& has_focus, std::span<u8> key_down, MouseState& mouse_state,
                          RawGamepadState& gamepad_state, Str& text_buf, std::vector<u32>& pressed_scancodes,
                          std::vector<u32>& frame_pressed_keys, std::vector<u32>& frame_pressed_gamepad_buttons,
                          InputController& controller) noexcept {
    if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        should_close = true;
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_RESIZED || ev.type == SDL_EVENT_WINDOW_SAFE_AREA_CHANGED ||
        ev.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || ev.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED ||
        ev.type == SDL_EVENT_DISPLAY_ORIENTATION) {
        RefreshWindowMetrics(window, size, metrics);
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        RefreshWindowMetrics(window, size, metrics);
        if (ev.window.data1 > 0 && ev.window.data2 > 0) {
            size = UVec2{static_cast<u32>(ev.window.data1), static_cast<u32>(ev.window.data2)};
            metrics.drawable_width = ev.window.data1;
            metrics.drawable_height = ev.window.data2;
        }
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        HandleFocusLost(has_focus, key_down, mouse_state, gamepad_state, text_buf, pressed_scancodes,
                        frame_pressed_keys, frame_pressed_gamepad_buttons, controller);
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        has_focus = true;
        return true;
    }
    return false;
}

bool IsMouseEventType(u32 type) noexcept {
    return type == SDL_EVENT_MOUSE_MOTION || type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP ||
           type == SDL_EVENT_MOUSE_WHEEL;
}

void HandleInputSdlEvent(const SDL_Event& ev, void* window, UVec2 size, bool has_focus, bool text_enabled,
                         std::vector<void*>& gamepads, std::span<u8> key_down, u32& last_scancode,
                         MouseState& mouse_state, Str& text_buf, std::vector<u32>& pressed_scancodes,
                         std::vector<u32>& frame_pressed_keys, std::vector<u32>& frame_pressed_gamepad_buttons,
                         InputController& controller) {
    if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
        OpenGamepadById(gamepads, ev.gdevice.which);
    } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
        RemoveGamepadById(gamepads, ev.gdevice.which);
    } else if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        if (has_focus) frame_pressed_gamepad_buttons.push_back(static_cast<u32>(ev.gbutton.button));
    } else if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) {
        HandleKeyEventSdl(ev, has_focus, text_enabled, key_down, last_scancode, pressed_scancodes, frame_pressed_keys,
                          controller);
    } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
        if (has_focus && text_enabled && ev.text.text != nullptr) text_buf += ev.text.text;
    } else if (has_focus && IsMouseEventType(ev.type)) {
        HandleMouseEventSdl(ev, window, size, mouse_state);
    }
}
#endif

bool WriteBytesFile(cstr path, core::ByteSpan bytes) {
    const auto fs_path = PathFromUtf8(path);
    if (fs_path.empty()) return false;
    std::error_code ec;
    if (const auto parent = fs_path.parent_path(); !parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream out(fs_path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

} // namespace

bool SavePngRgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
    if (path == nullptr || path[0] == '\0' || width == 0u || height == 0u ||
        static_cast<u64>(width) * height * kRgbaBytesPerPixel != pixels.size()) {
        return false;
    }
#if defined(ENGINE_HAS_SDL3)
  #if SDL_VERSION_ATLEAST(3, 4, 0)
    if (width <= static_cast<u32>(std::numeric_limits<int>::max()) / kRgbaBytesPerPixel &&
        height <= static_cast<u32>(std::numeric_limits<int>::max())) {
        auto surface = core::raii::MakeUniqueResourceChecked(
            SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
                                  pixels.data(), static_cast<int>(width * kRgbaBytesPerPixel)),
            static_cast<SDL_Surface*>(nullptr), [](SDL_Surface* s) noexcept { SDL_DestroySurface(s); });
        if (surface && SDL_SavePNG(surface.Get(), path)) return true;
    }
  #endif
#endif
    const auto encoded = core::EncodePNG(width, height, core::ByteSpan{pixels});
    return encoded && WriteBytesFile(path, core::ByteSpan{*encoded});
}

u64 QuerySystemRamMb() noexcept {
#if defined(ENGINE_HAS_SDL3)
    const int ram_mb = SDL_GetSystemRAM();
    return ram_mb > 0 ? static_cast<u64>(ram_mb) : 0u;
#else
    return 0u;
#endif
}

Str ResolveDefaultModulePath(StrView compiled, StrView argv0) {
    if (compiled.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path module = PathFromUtf8(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return Str{compiled};

    fs::path base;
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir != nullptr && *dir != '\0') base = PathFromUtf8(dir);
#endif
    if (base.empty()) {
        const fs::path argv_path = PathFromUtf8(argv0.empty() ? StrView{"openbof"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return Str{compiled};
    }
    return PathToUtf8((base / ".." / "lib" / module).lexically_normal());
}

bool HeadlessWindowHost::Initialize(const WindowDesc& desc) {
    m_size = UVec2{desc.width, desc.height};
    const auto w = static_cast<i32>(desc.width);
    const auto h = static_cast<i32>(desc.height);
    m_metrics = DisplayMetrics{w, h, w, h, 0, 0, w, h, 1.0f};
    m_closed = false;
    return true;
}

void HeadlessWindowHost::PollEvents() {}

void HeadlessWindowHost::Shutdown() {
    m_closed = true;
}

SdlWindowHost::~SdlWindowHost() {
    Shutdown();
}

bool SdlWindowHost::Initialize(const WindowDesc& desc) {
#if defined(ENGINE_HAS_SDL3)
    Shutdown();
    m_video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (!m_video_inited) return false;
    m_gamepad_inited = SDL_InitSubSystem(SDL_INIT_GAMEPAD);

    const int w = static_cast<int>(desc.width > 0u ? desc.width : kDefaultWindowWidth);
    const int h = static_cast<int>(desc.height > 0u ? desc.height : kDefaultWindowHeight);
    const SDL_WindowFlags flags =
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (desc.fullscreen ? SDL_WINDOW_FULLSCREEN : 0u);
    SDL_Window* win = SDL_CreateWindow(desc.title.c_str(), w, h, flags);
    if (win == nullptr) {
        Shutdown();
        return false;
    }

    m_window = win;
    if (m_gamepad_inited) OpenAllGamepads(m_gamepads);
    m_size = UVec2{static_cast<u32>(w), static_cast<u32>(h)};
    m_metrics = DisplayMetrics{w, h, w, h, 0, 0, w, h, 1.0f};
    RefreshWindowMetrics(win, m_size, m_metrics);
    m_should_close = false;
    m_has_focus = true;
    m_key_down.fill(0u);
    return true;
#else
    (void)desc;
    return false;
#endif
}

void SdlWindowHost::WaitEventTimeoutMs(i32 timeout_ms) {
#if defined(ENGINE_HAS_SDL3)
    (void)SDL_WaitEventTimeout(nullptr, std::max<i32>(0, timeout_ms));
    PollEvents();
#else
    (void)timeout_ms;
#endif
}

void SdlWindowHost::PollEvents() {
    InputController dummy;
    PollEventsInto(dummy, 0.0);
}

void SdlWindowHost::PollEventsInto(InputController& controller, core::f64 dt_sec) {
    controller.BeginFrame();
#if defined(ENGINE_HAS_SDL3)
    m_last_pressed_scancode = 0u;
    m_mouse_state.pressed_buttons = 0u;
    m_mouse_state.wheel_y = 0;
    m_frame_pressed_keys.clear();
    m_frame_pressed_gamepad_buttons.clear();

    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        if (HandleWindowSdlEvent(ev, m_window, m_size, m_metrics, m_should_close, m_has_focus, m_key_down,
                                 m_mouse_state, m_gamepad_state, m_text_input_buffer, m_pressed_scancodes,
                                 m_frame_pressed_keys, m_frame_pressed_gamepad_buttons, controller)) {
            continue;
        }
        HandleInputSdlEvent(ev, m_window, m_size, m_has_focus, m_text_input_enabled, m_gamepads, m_key_down,
                            m_last_pressed_scancode, m_mouse_state, m_text_input_buffer, m_pressed_scancodes,
                            m_frame_pressed_keys, m_frame_pressed_gamepad_buttons, controller);
    }

    if (m_has_focus) {
        m_gamepad_state = SampleGamepads(m_gamepads);
        FeedGamepadsToController(m_gamepad_state, controller);
    } else {
        m_gamepad_state = RawGamepadState{};
    }
#else
    (void)kAxisNegativeFullScale;
    (void)kAxisPositiveFullScale;
#endif
    controller.EndFrame(dt_sec);
}

void SdlWindowHost::SetTextInputEnabled(bool enabled) noexcept {
    m_text_input_enabled = enabled;
    if (!enabled) m_text_input_buffer.clear();
#if defined(ENGINE_HAS_SDL3)
    if (m_window == nullptr) return;
    auto* win = static_cast<SDL_Window*>(m_window);
    if (enabled) {
        (void)SDL_StartTextInput(win);
    } else {
        (void)SDL_StopTextInput(win);
    }
#endif
}

Str SdlWindowHost::TakeTextInput() {
    Str out;
    out.swap(m_text_input_buffer);
    return out;
}

std::vector<u32> SdlWindowHost::DrainPressedScancodes() {
    std::vector<u32> out;
    out.swap(m_pressed_scancodes);
    return out;
}

void SdlWindowHost::Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (duration_ms == 0u || m_gamepads.empty()) return;
    const auto low = static_cast<u16>(std::clamp(low_frequency, 0.0f, 1.0f) * kMaxRumbleScale);
    const auto high = static_cast<u16>(std::clamp(high_frequency, 0.0f, 1.0f) * kMaxRumbleScale);
    for (void* pad : m_gamepads) {
        (void)SDL_RumbleGamepad(static_cast<SDL_Gamepad*>(pad), low, high, duration_ms);
    }
#else
    (void)low_frequency;
    (void)high_frequency;
    (void)duration_ms;
    (void)kMaxRumbleScale;
#endif
}

void SdlWindowHost::Shutdown() {
#if defined(ENGINE_HAS_SDL3)
    for (void* pad : m_gamepads) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
    m_gamepads.clear();
    if (m_window != nullptr) {
        if (m_text_input_enabled) (void)SDL_StopTextInput(static_cast<SDL_Window*>(m_window));
        SDL_DestroyWindow(static_cast<SDL_Window*>(m_window));
        m_window = nullptr;
    }
    if (m_gamepad_inited) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        m_gamepad_inited = false;
    }
    if (m_video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        m_video_inited = false;
    }
#endif
    m_should_close = true;
    m_text_input_enabled = false;
    m_last_pressed_scancode = 0u;
    m_mouse_state = MouseState{};
    m_gamepad_state = RawGamepadState{};
    m_key_down.fill(0u);
    m_text_input_buffer.clear();
    m_pressed_scancodes.clear();
    m_frame_pressed_keys.clear();
    m_frame_pressed_gamepad_buttons.clear();
}

bool SdlWindowHost::IsKeyDown(u32 scancode) const noexcept {
    if (scancode >= m_key_down.size()) return false;
    return m_key_down[scancode] != 0u;
}

bool SdlWindowHost::HasFocus() const noexcept {
#if defined(ENGINE_HAS_SDL3)
    if (m_window != nullptr) {
        return (SDL_GetWindowFlags(static_cast<SDL_Window*>(m_window)) & SDL_WINDOW_INPUT_FOCUS) != 0u;
    }
#endif
    return m_has_focus;
}

f32 SdlWindowHost::DisplayRefreshHz() const noexcept {
    constexpr f32 kDefaultRefreshHz = 60.0f;
#if defined(ENGINE_HAS_SDL3)
    if (m_window != nullptr) {
        const SDL_DisplayID display_id = SDL_GetDisplayForWindow(static_cast<SDL_Window*>(m_window));
        if (display_id != 0u) {
            const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display_id);
            if (mode != nullptr && mode->refresh_rate > 0.0f) return mode->refresh_rate;
        }
    }
#endif
    return kDefaultRefreshHz;
}

} // namespace platform
