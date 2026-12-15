#include <engine/client/platform.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>

#if defined(ENGINE_HAS_SDL3)
#  include <SDL3/SDL.h>
#endif

namespace engine::client {

namespace {

#if defined(ENGINE_HAS_SDL3)
constexpr std::pair<SDL_Scancode, InputKeyBits> keys[] = {
    {SDL_SCANCODE_UP, InputKeyUp},         {SDL_SCANCODE_W, InputKeyUp},      {SDL_SCANCODE_DOWN, InputKeyDown},
    {SDL_SCANCODE_S, InputKeyDown},        {SDL_SCANCODE_LEFT, InputKeyLeft}, {SDL_SCANCODE_A, InputKeyLeft},
    {SDL_SCANCODE_RIGHT, InputKeyRight},   {SDL_SCANCODE_D, InputKeyRight},   {SDL_SCANCODE_RETURN, InputKeyConfirm},
    {SDL_SCANCODE_SPACE, InputKeyConfirm}, {SDL_SCANCODE_Z, InputKeyConfirm}, {SDL_SCANCODE_BACKSPACE, InputKeyCancel},
    {SDL_SCANCODE_X, InputKeyCancel},      {SDL_SCANCODE_TAB, InputKeyMenu},  {SDL_SCANCODE_M, InputKeyMenu},
    {SDL_SCANCODE_ESCAPE, InputKeyEscape}, {SDL_SCANCODE_H, InputKeyAuxWest}, {SDL_SCANCODE_B, InputKeyAuxNorth},
    {SDL_SCANCODE_F5, InputKeySave},       {SDL_SCANCODE_F9, InputKeyLoad},   {SDL_SCANCODE_R, InputKeyRewind},
    {SDL_SCANCODE_F6, InputKeyReload},     {SDL_SCANCODE_E, InputKeyNext},    {SDL_SCANCODE_Q, InputKeyPrevious},
    {SDL_SCANCODE_F, InputKeyAction},      {SDL_SCANCODE_L, InputKeyLeader},  {SDL_SCANCODE_F7, InputKeyReloadGame},
    {SDL_SCANCODE_F8, InputKeyShare},
};

constexpr std::pair<SDL_GamepadButton, InputKeyBits> buttons[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, InputKeyUp},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, InputKeyDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, InputKeyLeft},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, InputKeyRight},
    {SDL_GAMEPAD_BUTTON_SOUTH, InputKeyConfirm},
    {SDL_GAMEPAD_BUTTON_EAST, InputKeyCancel},
    {SDL_GAMEPAD_BUTTON_WEST, InputKeyAuxWest},
    {SDL_GAMEPAD_BUTTON_NORTH, InputKeyAuxNorth},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, InputKeyAction},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, InputKeyLeader},
    {SDL_GAMEPAD_BUTTON_START, InputKeyMenu},
    {SDL_GAMEPAD_BUTTON_BACK, InputKeyRewind},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, InputKeyPrevious},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, InputKeyNext},
};

void open_gamepad(std::vector<void*>& pads, SDL_JoystickID id) {
    const auto existing = [id](void* value) { return SDL_GetGamepadID(static_cast<SDL_Gamepad*>(value)) == id; };
    if (std::ranges::any_of(pads, existing)) return;
    if (auto* pad = SDL_OpenGamepad(id)) pads.push_back(pad);
}

u32 gamepad_mask(SDL_Gamepad* pad) {
    u32 mask = InputKeyNone;
    for (const auto& [button, bit] : buttons) {
        if (SDL_GetGamepadButton(pad, button)) mask |= bit;
    }
    constexpr i32 deadzone = 12000;
    const auto x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    const auto y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > deadzone) mask |= InputKeyLeftTrigger;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > deadzone) mask |= InputKeyRightTrigger;
    if (x < -deadzone) mask |= InputKeyLeft;
    if (x > deadzone) mask |= InputKeyRight;
    if (y < -deadzone) mask |= InputKeyUp;
    if (y > deadzone) mask |= InputKeyDown;
    return mask;
}
#endif

} // namespace

bool save_png_rgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
#if defined(ENGINE_HAS_SDL3)
#  if SDL_VERSION_ATLEAST(3, 4, 0)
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
#  endif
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
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            return false;
        }
        video_inited_ = true;
    }
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) {
        if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            gamepad_inited_ = true;
        }
    }

    const int w = static_cast<int>(desc.width > 0u ? desc.width : 1280u);
    const int h = static_cast<int>(desc.height > 0u ? desc.height : 720u);
    const SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | (desc.fullscreen ? SDL_WINDOW_FULLSCREEN : 0u);
    SDL_Window* win = SDL_CreateWindow(desc.title.c_str(), w, h, flags);
    if (win == nullptr) {
        shutdown();
        return false;
    }

    window_ = win;
    if (SDL_WasInit(SDL_INIT_GAMEPAD)) {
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
    SDL_Event ev{};
    if (SDL_WaitEventTimeout(&ev, std::max<i32>(0, timeout_ms))) {
        (void)SDL_PushEvent(&ev);
    }
    poll_events();
#else
    (void)timeout_ms;
#endif
}

void SdlWindowPlatform::poll_events() {
#if defined(ENGINE_HAS_SDL3)
    pressed_mask_ = InputKeyNone;
    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            should_close_ = true;
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            if (ev.window.data1 > 0 && ev.window.data2 > 0) {
                size_ = UVec2{static_cast<u32>(ev.window.data1), static_cast<u32>(ev.window.data2)};
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            key_down_.fill(0u);
            mouse_mask_ = pressed_mask_ = InputKeyNone;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const auto sc = static_cast<usize>(ev.key.scancode);
            if (sc >= key_down_.size() || ev.key.repeat) break;
            key_down_[sc] = ev.key.down ? 1u : 0u;
            if (!ev.key.down) break;
            for (const auto& [key, bit] : keys) {
                if (key == ev.key.scancode) pressed_mask_ |= bit;
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (ev.button.button != SDL_BUTTON_LEFT && ev.button.button != SDL_BUTTON_RIGHT) break;
            const u32 bit = ev.button.button == SDL_BUTTON_LEFT ? InputKeyConfirm : InputKeyCancel;
            if (ev.button.down) {
                mouse_mask_ |= bit;
                pressed_mask_ |= bit;
            } else {
                mouse_mask_ &= ~bit;
            }
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            const auto y = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
            if (y > 0) pressed_mask_ |= InputKeyUp;
            if (y < 0) pressed_mask_ |= InputKeyDown;
            break;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            open_gamepad(gamepads_, ev.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            std::erase_if(gamepads_, [&ev](void* value) {
                auto* pad = static_cast<SDL_Gamepad*>(value);
                if (SDL_GetGamepadID(pad) != ev.gdevice.which) return false;
                SDL_CloseGamepad(pad);
                return true;
            });
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            for (const auto& [button, bit] : buttons) {
                if (button == ev.gbutton.button) pressed_mask_ |= bit;
            }
            break;
        default:
            break;
        }
    }

    // Merge devices after processing releases. Two controls can hold the same action.
    u32 held = mouse_mask_;
    for (const auto& [key, bit] : keys) {
        if (key_down_[key] != 0u) held |= bit;
    }
    for (auto* pad : gamepads_) held |= gamepad_mask(static_cast<SDL_Gamepad*>(pad));
    pressed_mask_ |= held & ~input_mask_;
    input_mask_ = held;
#endif
}

void SdlWindowPlatform::shutdown() {
#if defined(ENGINE_HAS_SDL3)
    for (auto* pad : gamepads_) SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad));
    gamepads_.clear();
    if (window_ != nullptr) {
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
    mouse_mask_ = pressed_mask_ = input_mask_ = InputKeyNone;
    key_down_.fill(0u);
}

bool SdlWindowPlatform::is_key_down(u32 scancode) const noexcept {
    if (scancode >= key_down_.size()) return false;
    return key_down_[scancode] != 0u;
}

bool PollFileWatcher::watch_directory(StrView directory) {
    std::error_code ec;
    const std::filesystem::path dir{Str(directory)};
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        return false;
    }
    directories_.emplace_back(directory);
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto ft = entry.last_write_time(ec);
        if (!ec) {
            mtimes_[entry.path().string()] = static_cast<i64>(ft.time_since_epoch().count());
        }
    }
    return true;
}

std::vector<core::FileChangeEvent> PollFileWatcher::poll_changes() {
    std::vector<core::FileChangeEvent> events;
    std::error_code ec;
    const u64 now_ns = static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());

    for (const Str& dir_str : directories_) {
        for (const auto& entry : std::filesystem::directory_iterator(dir_str, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const auto ft = entry.last_write_time(ec);
            if (ec) continue;
            const i64 ticks = static_cast<i64>(ft.time_since_epoch().count());
            const Str path_str = entry.path().string();
            const auto it = mtimes_.find(path_str);
            if (it == mtimes_.end() || it->second != ticks) {
                mtimes_[path_str] = ticks;
                events.push_back(core::FileChangeEvent{path_str, now_ns});
            }
        }
    }
    return events;
}

void PollFileWatcher::stop() {
    directories_.clear();
    mtimes_.clear();
}

} // namespace engine::client
