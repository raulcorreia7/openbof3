#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <platform/input_controller.hpp>
#include <platform/window.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace platform {

namespace {

constexpr u32 kRgbaBytesPerPixel = 4u;
constexpr f32 kMaxRumbleScale = 65535.0f;
constexpr f32 kAxisNegativeFullScale = 32768.0f;
constexpr f32 kAxisPositiveFullScale = 32767.0f;

std::filesystem::path PathFromUtf8Local(StrView text) {
    const std::u8string u8s(reinterpret_cast<const char8_t*>(text.data()), text.size());
    return {u8s};
}

Str PathToUtf8Local(const std::filesystem::path& path) {
    const auto u8s = path.u8string();
    return {reinterpret_cast<const char*>(u8s.data()), u8s.size()};
}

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

void FeedGamepadsToController(const std::vector<void*>& pads, InputController& controller) noexcept {
    Vec2 best_left{0.0f, 0.0f};
    Vec2 best_right{0.0f, 0.0f};
    f32 max_lt = 0.0f;
    f32 max_rt = 0.0f;

    for (const auto& [button, action] : controller.GamepadBindings()) {
        (void)action;
        bool down = false;
        for (void* raw : pads) {
            if (SDL_GetGamepadButton(static_cast<SDL_Gamepad*>(raw), static_cast<SDL_GamepadButton>(button))) {
                down = true;
                break;
            }
        }
        controller.SetGamepadButtonState(button, down);
    }

    for (void* raw : pads) {
        auto* pad = static_cast<SDL_Gamepad*>(raw);
        const Vec2 left{ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY)};
        const Vec2 right{ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY)};
        if (std::hypot(left.x, left.y) > std::hypot(best_left.x, best_left.y)) best_left = left;
        if (std::hypot(right.x, right.y) > std::hypot(best_right.x, best_right.y)) best_right = right;
        max_lt = std::max(max_lt, ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
        max_rt = std::max(max_rt, ReadGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    }
    controller.SetAnalogAxes(best_left, best_right, max_lt, max_rt);
}
void HandleFocusLost(bool& has_focus, std::span<u8> key_down, MouseState& mouse_state, Str& text_buf,
                     std::vector<u32>& pressed_scancodes, InputController& controller) noexcept {
    has_focus = false;
    std::ranges::fill(key_down, static_cast<u8>(0u));
    mouse_state.held_buttons = 0u;
    mouse_state.pressed_buttons = 0u;
    mouse_state.wheel_y = 0;
    text_buf.clear();
    pressed_scancodes.clear();
    controller.ClearAllInputs();
}

void HandleKeyEventSdl(const SDL_Event& ev, bool has_focus, bool text_enabled, std::span<u8> key_down,
                       u32& last_scancode, std::vector<u32>& pressed_scancodes, InputController& controller) {
    const auto sc = static_cast<usize>(ev.key.scancode);
    if (!has_focus || sc >= key_down.size()) return;
    if (ev.key.down && (!ev.key.repeat || text_enabled)) pressed_scancodes.push_back(static_cast<u32>(sc));
    key_down[sc] = ev.key.down ? 1u : 0u;
    if (ev.key.down && !ev.key.repeat) last_scancode = static_cast<u32>(sc);
    controller.SetKeyState(static_cast<u32>(sc), ev.key.down, ev.key.repeat);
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
                          bool& has_focus, std::span<u8> key_down, MouseState& mouse_state, Str& text_buf,
                          std::vector<u32>& pressed_scancodes, InputController& controller) noexcept {
    if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        should_close = true;
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_RESIZED || ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
        ev.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
        RefreshWindowMetrics(window, size, metrics);
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        HandleFocusLost(has_focus, key_down, mouse_state, text_buf, pressed_scancodes, controller);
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
#endif

} // namespace

bool SavePngRgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
#if defined(ENGINE_HAS_SDL3)
  #if SDL_VERSION_ATLEAST(3, 4, 0)
    if (path == nullptr || width == 0u || height == 0u ||
        width > static_cast<u32>(std::numeric_limits<int>::max()) / kRgbaBytesPerPixel ||
        height > static_cast<u32>(std::numeric_limits<int>::max()) ||
        static_cast<u64>(width) * height * kRgbaBytesPerPixel != pixels.size()) {
        return false;
    }
    SDL_Surface* surface =
        SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32, pixels.data(),
                              static_cast<int>(width * kRgbaBytesPerPixel));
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
    (void)kRgbaBytesPerPixel;
    return false;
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
    const fs::path module = PathFromUtf8Local(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return Str{compiled};

    fs::path base;
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir != nullptr && *dir != '\0') base = PathFromUtf8Local(dir);
#endif
    if (base.empty()) {
        const fs::path argv_path = PathFromUtf8Local(argv0.empty() ? StrView{"openbof"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return Str{compiled};
    }
    return PathToUtf8Local((base / ".." / "lib" / module).lexically_normal());
}

bool HeadlessWindowHost::Initialize(const WindowDesc& desc) {
    m_size = UVec2{desc.width, desc.height};
    const auto w = static_cast<i32>(desc.width);
    const auto h = static_cast<i32>(desc.height);
    m_metrics = DisplayMetrics{w, h, w, h, 1.0f};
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
    m_metrics = DisplayMetrics{w, h, w, h, 1.0f};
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

    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        if (HandleWindowSdlEvent(ev, m_window, m_size, m_metrics, m_should_close, m_has_focus, m_key_down,
                                 m_mouse_state, m_text_input_buffer, m_pressed_scancodes, controller)) {
            continue;
        }
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
            OpenGamepadById(m_gamepads, ev.gdevice.which);
        } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
            RemoveGamepadById(m_gamepads, ev.gdevice.which);
        } else if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) {
            HandleKeyEventSdl(ev, m_has_focus, m_text_input_enabled, m_key_down, m_last_pressed_scancode,
                              m_pressed_scancodes, controller);
        } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
            if (m_has_focus && m_text_input_enabled && ev.text.text != nullptr) m_text_input_buffer += ev.text.text;
        } else if (m_has_focus && IsMouseEventType(ev.type)) {
            HandleMouseEventSdl(ev, m_window, m_size, m_mouse_state);
        }
    }

    if (m_has_focus) FeedGamepadsToController(m_gamepads, controller);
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
    m_key_down.fill(0u);
    m_text_input_buffer.clear();
    m_pressed_scancodes.clear();
}

bool SdlWindowHost::IsKeyDown(u32 scancode) const noexcept {
    if (scancode >= m_key_down.size()) return false;
    return m_key_down[scancode] != 0u;
}

} // namespace platform
