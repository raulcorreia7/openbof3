#include <engine/client/platform.hpp>

#include <chrono>
#include <filesystem>

#if defined(ENGINE_HAS_SDL3)
#include <SDL3/SDL.h>
#endif

namespace engine::client {

namespace {

#if defined(ENGINE_HAS_SDL3)
[[nodiscard]] u32 scancode_to_input_bit(SDL_Scancode sc) noexcept {
    switch (sc) {
    case SDL_SCANCODE_UP:
    case SDL_SCANCODE_W:
        return InputKeyUp;
    case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_S:
        return InputKeyDown;
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_A:
        return InputKeyLeft;
    case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_D:
        return InputKeyRight;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_SPACE:
    case SDL_SCANCODE_Z:
        return InputKeyConfirm;
    case SDL_SCANCODE_BACKSPACE:
    case SDL_SCANCODE_X:
        return InputKeyCancel;
    case SDL_SCANCODE_TAB:
    case SDL_SCANCODE_M:
        return InputKeyMenu;
    case SDL_SCANCODE_ESCAPE:
        return InputKeyEscape;
    default:
        return InputKeyNone;
    }
}
#endif

} // namespace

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
    SDL_Window* win = SDL_CreateWindow(desc.title.c_str(), w, h, SDL_WINDOW_RESIZABLE);
    if (win == nullptr) {
        shutdown();
        return false;
    }

    window_ = win;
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

void SdlWindowPlatform::poll_events() {
#if defined(ENGINE_HAS_SDL3)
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
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const bool is_down = (ev.type == SDL_EVENT_KEY_DOWN);
            const auto sc = static_cast<usize>(ev.key.scancode);
            if (sc < key_down_.size()) {
                key_down_[sc] = is_down ? 1u : 0u;
            }
            const u32 bit = scancode_to_input_bit(ev.key.scancode);
            if (is_down) {
                input_mask_ |= bit;
            } else {
                input_mask_ &= ~bit;
            }
            break;
        }
        default:
            break;
        }
    }
#endif
}

void SdlWindowPlatform::shutdown() {
#if defined(ENGINE_HAS_SDL3)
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
    input_mask_ = InputKeyNone;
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
