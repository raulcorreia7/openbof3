#include <engine/client/platform.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <sstream>
#include <toml++/toml.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace engine::client {

namespace {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;

Str generic_path_to_utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return Str{text.begin(), text.end()};
}

constexpr std::pair<u32, StrView> kActionNames[] = {
    {InputKeyUp, "up"},
    {InputKeyDown, "down"},
    {InputKeyLeft, "left"},
    {InputKeyRight, "right"},
    {InputKeyConfirm, "confirm"},
    {InputKeyCancel, "cancel"},
    {InputKeyMenu, "menu"},
    {InputKeySelect, "select"},
    {InputKeyLeftStick, "left_stick"},
    {InputKeyRightStick, "right_stick"},
    {InputKeyAction, "action"},
    {InputKeyLeader, "leader"},
    {InputKeyPrevious, "rotate_left"},
    {InputKeyNext, "rotate_right"},
    {InputKeyAuxNorth, "aux_north"},
    {InputKeyAuxWest, "aux_west"},
    {InputKeySave, "quick_save"},
    {InputKeyLoad, "quick_load"},
    {InputKeyRewind, "rewind"},
    {InputKeyReload, "reload_mods"},
    {InputKeyReloadGame, "reload_module"},
    {InputKeyShare, "diagnostic"},
    {InputKeyEscape, "escape"},
    {InputKeyPause, "pause"},
    {InputKeyFrameStep, "frame_step"},
    {InputKeyFastForward, "fast_forward"},
    {InputKeyScreenshot, "screenshot"},
    {InputKeyMods, "mods"},
};

constexpr std::pair<u32, u32> kDefaultKeyBindings[] = {
    // USB HID / SDL3 scancode constants (identical even when ENGINE_HAS_SDL3 is off).
    {82u, InputKeyUp},      {26u, InputKeyUp},        {81u, InputKeyDown},         {22u, InputKeyDown},
    {80u, InputKeyLeft},    {4u, InputKeyLeft},       {79u, InputKeyRight},        {7u, InputKeyRight},
    {40u, InputKeyConfirm}, {44u, InputKeyConfirm},   {29u, InputKeyConfirm},      {42u, InputKeyCancel},
    {27u, InputKeyCancel},  {43u, InputKeyMenu},      {16u, InputKeyMenu},         {41u, InputKeyEscape},
    {11u, InputKeyAuxWest}, {5u, InputKeyAuxNorth},   {62u, InputKeySave},         {66u, InputKeyLoad},
    {21u, InputKeyRewind},  {63u, InputKeyReload},    {8u, InputKeyNext},          {20u, InputKeyPrevious},
    {9u, InputKeyAction},   {15u, InputKeyLeader},    {64u, InputKeyReloadGame},   {65u, InputKeyShare},
    {19u, InputKeyPause},   {55u, InputKeyFrameStep}, {225u, InputKeyFastForward}, {69u, InputKeyScreenshot},
    {67u, InputKeyMods},
};

#if defined(ENGINE_HAS_SDL3)
constexpr std::pair<SDL_GamepadButton, InputKeyBits> kDefaultGamepadButtons[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, InputKeyUp},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, InputKeyDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, InputKeyLeft},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, InputKeyRight},
    {SDL_GAMEPAD_BUTTON_SOUTH, InputKeyConfirm},
    {SDL_GAMEPAD_BUTTON_EAST, InputKeyCancel},
    {SDL_GAMEPAD_BUTTON_WEST, InputKeyAuxWest},
    {SDL_GAMEPAD_BUTTON_NORTH, InputKeyAuxNorth},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, InputKeyLeftStick},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, InputKeyRightStick},
    {SDL_GAMEPAD_BUTTON_START, InputKeyMenu},
    {SDL_GAMEPAD_BUTTON_BACK, InputKeySelect},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, InputKeyPrevious},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, InputKeyNext},
};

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
#endif

} // namespace

void InputActionMap::reset_defaults() {
    key_bindings_.assign(std::begin(kDefaultKeyBindings), std::end(kDefaultKeyBindings));
    gamepad_bindings_.clear();
#if defined(ENGINE_HAS_SDL3)
    for (const auto& [button, bit] : kDefaultGamepadButtons) {
        gamepad_bindings_.emplace_back(static_cast<u32>(button), static_cast<u32>(bit));
    }
#endif
}

void InputActionMap::rebind_primary_key(u32 action_bit, u32 scancode) {
    if (action_bit == 0u || scancode == 0u) return;
    // Remove colliding binding for this scancode on other actions so one key maps cleanly.
    std::erase_if(key_bindings_, [&](const auto& pair) { return pair.first == scancode || pair.second == action_bit; });
    key_bindings_.emplace_back(scancode, action_bit);
}

void InputActionMap::clear_key_bindings(u32 action_bit) {
    std::erase_if(key_bindings_, [&](const auto& pair) { return pair.second == action_bit; });
}

void InputActionMap::add_key_binding(u32 scancode, u32 action_bit) {
    if (scancode == 0u || action_bit == 0u) return;
    for (const auto& pair : key_bindings_) {
        if (pair.first == scancode && pair.second == action_bit) return;
    }
    key_bindings_.emplace_back(scancode, action_bit);
}

u32 InputActionMap::action_mask_for_key(u32 scancode) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [sc, bit] : key_bindings_) {
        if (sc == scancode) mask |= bit;
    }
    return mask;
}

u32 InputActionMap::action_mask_for_gamepad_button(u32 button) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [btn, bit] : gamepad_bindings_) {
        if (btn == button) mask |= bit;
    }
    return mask;
}

StrView InputActionMap::action_name(u32 action_bit) noexcept {
    for (const auto& [bit, name] : kActionNames) {
        if (bit == action_bit) return name;
    }
    return {};
}

u32 InputActionMap::action_bit_from_name(StrView name) noexcept {
    for (const auto& [bit, label] : kActionNames) {
        if (label == name) return bit;
    }
    return 0u;
}

Str InputActionMap::scancode_name(u32 scancode) {
#if defined(ENGINE_HAS_SDL3)
    if (const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode)); name && *name) {
        return Str{name};
    }
#endif
    return "Key#" + std::to_string(scancode);
}

u32 InputActionMap::scancode_from_name(StrView name) {
    if (name.empty()) return 0u;
    if (name.starts_with("Key#")) {
        u32 value = 0u;
        for (char c : name.substr(4u)) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return 0u;
            value = value * 10u + static_cast<u32>(c - '0');
        }
        return value;
    }
#if defined(ENGINE_HAS_SDL3)
    const Str owned{name};
    const SDL_Scancode sc = SDL_GetScancodeFromName(owned.c_str());
    if (sc != SDL_SCANCODE_UNKNOWN) return static_cast<u32>(sc);
#endif
    return 0u;
}

Str InputActionMap::format_action_keys(u32 action_bit) const {
    Str out;
    for (const auto& [sc, bit] : key_bindings_) {
        if (bit != action_bit) continue;
        if (!out.empty()) out += ", ";
        out += scancode_name(sc);
    }
    return out.empty() ? Str{"Unbound"} : out;
}

std::vector<std::pair<u32, Str>> InputActionMap::summary_labels() const {
    std::vector<std::pair<u32, Str>> out;
    out.reserve(std::size(kActionNames));
    for (const auto& [bit, name] : kActionNames) {
        (void)name;
        if (bit == InputKeyEscape || bit == InputKeyReloadGame || bit == InputKeyShare || bit == InputKeyPause ||
            bit == InputKeyFrameStep || bit == InputKeyFastForward || bit == InputKeyScreenshot ||
            bit == InputKeyMods) {
            continue;
        }
        out.emplace_back(bit, format_action_keys(bit));
    }
    return out;
}

Str InputActionMap::serialize_toml() const {
    std::ostringstream out;
    out << "[keyboard]\n";
    for (const auto& [bit, name] : kActionNames) {
        out << name << " = [";
        bool first = true;
        for (const auto& [sc, b] : key_bindings_) {
            if (b != bit) continue;
            if (!first) out << ", ";
            first = false;
            out << std::quoted(scancode_name(sc));
        }
        out << "]\n";
    }
    return out.str();
}

bool InputActionMap::load_toml(StrView content) {
    try {
        const auto document = toml::parse(content);
        const auto* keyboard = document["keyboard"].as_table();
        if (!keyboard) return false;
        auto updated = *this;
        bool changed = false;
        for (const auto& [key, value] : *keyboard) {
            const u32 bit = action_bit_from_name(key.str());
            if (!bit) continue;
            const auto* codes = value.as_array();
            if (!codes) return false;
            updated.clear_key_bindings(bit);
            for (const auto& entry : *codes) {
                const auto name = entry.value<StrView>();
                if (!name) return false;
                const auto code = scancode_from_name(*name);
                if (!code) return false;
                updated.add_key_binding(code, bit);
            }
            changed = true;
        }
        if (changed) *this = std::move(updated);
        return changed;
    } catch (const toml::parse_error&) {
        return false;
    }
}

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
            has_focus_ = false;
            key_down_.fill(0u);
            mouse_mask_ = pressed_mask_ = InputKeyNone;
            analog_move_ = Vec2{0.0f, 0.0f};
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            has_focus_ = true;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const auto sc = static_cast<usize>(ev.key.scancode);
            if (!has_focus_ || sc >= key_down_.size() || ev.key.repeat) break;
            key_down_[sc] = ev.key.down ? 1u : 0u;
            if (!ev.key.down) break;
            last_pressed_scancode_ = static_cast<u32>(sc);
            pressed_mask_ |= action_map_.action_mask_for_key(last_pressed_scancode_);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (!has_focus_) break;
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
            if (!has_focus_) break;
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
            if (has_focus_) {
                pressed_mask_ |= action_map_.action_mask_for_gamepad_button(static_cast<u32>(ev.gbutton.button));
            }
            break;
        default:
            break;
        }
    }

    // Merge devices after processing releases. Two controls can hold the same action.
    u32 held = mouse_mask_;
    for (const auto& [key, bit] : action_map_.key_bindings()) {
        if (key < key_down_.size() && key_down_[key] != 0u) held |= bit;
    }
    analog_move_ = Vec2{0.0f, 0.0f};
    if (has_focus_) {
        for (auto* pad : gamepads_) held |= gamepad_mask(static_cast<SDL_Gamepad*>(pad), action_map_, analog_move_);
    }
    pressed_mask_ |= held & ~input_mask_;
    input_mask_ = held;
#endif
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
    mouse_mask_ = pressed_mask_ = input_mask_ = last_pressed_scancode_ = InputKeyNone;
    analog_move_ = Vec2{0.0f, 0.0f};
    key_down_.fill(0u);
}

bool SdlWindowPlatform::is_key_down(u32 scancode) const noexcept {
    if (scancode >= key_down_.size()) return false;
    return key_down_[scancode] != 0u;
}

namespace {

constexpr u64 kNsPerMs = 1'000'000ull;

constexpr u64 saturating_debounce_ns(u64 debounce_ms) noexcept {
    constexpr u64 max_ms = std::numeric_limits<u64>::max() / kNsPerMs;
    return debounce_ms > max_ms ? std::numeric_limits<u64>::max() : debounce_ms * kNsPerMs;
}

} // namespace

PollFileWatcher::PollFileWatcher() noexcept : PollFileWatcher(0u, PathMode::Full) {}

PollFileWatcher::PollFileWatcher(u64 debounce_ms, PathMode path_mode) noexcept
    : debounce_ns_(saturating_debounce_ns(debounce_ms)), path_mode_(path_mode) {}

u64 PollFileWatcher::now_ns() noexcept {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool PollFileWatcher::watch_directory(StrView directory) {
    namespace fs = std::filesystem;
    if (directory.empty()) return false;

    const fs::path root = path_from_utf8(directory);
    if (root.empty()) return false;
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) return false;

    std::error_code canon_ec;
    const fs::path canonical = fs::weakly_canonical(root, canon_ec);
    WatchedRoot entry;
    entry.root = path_to_utf8(root);
    entry.key = generic_path_to_utf8(canon_ec ? root.lexically_normal() : canonical);
    scan_snapshot(entry.root, entry.snapshot);

    const auto existing = std::ranges::find(roots_, entry.key, &WatchedRoot::key);
    if (existing != roots_.end()) {
        *existing = std::move(entry);
    } else {
        roots_.push_back(std::move(entry));
    }
    last_poll_ns_ = now_ns();
    return true;
}

std::vector<core::FileChangeEvent> PollFileWatcher::poll_changes() {
    std::vector<core::FileChangeEvent> events;
    if (roots_.empty()) return events;

    const u64 now = now_ns();
    if (debounce_ns_ > 0u) {
        const u64 elapsed = now >= last_poll_ns_ ? now - last_poll_ns_ : 0u;
        if (elapsed < debounce_ns_) return events;
    }
    last_poll_ns_ = now;

    for (auto& root : roots_) {
        if (!scan_snapshot(root.root, root.scratch)) continue;

        const auto emit = [&](StrView relative, bool removed) {
            Str path = path_mode_ == PathMode::Relative
                           ? Str{relative}
                           : path_to_utf8(path_from_utf8(root.root) / path_from_utf8(relative));
            events.push_back(
                core::FileChangeEvent{std::move(path), now, core::classify_watched_path(relative), removed});
        };

        for (const auto& [relative, stamp] : root.scratch) {
            const auto it = root.snapshot.find(relative);
            if (it == root.snapshot.end() || it->second.mtime_ticks != stamp.mtime_ticks ||
                it->second.size != stamp.size) {
                emit(relative, false);
            }
        }
        for (const auto& [relative, _] : root.snapshot) {
            if (!root.scratch.contains(relative)) emit(relative, true);
        }
        root.snapshot.swap(root.scratch);
    }

    std::ranges::sort(events, [](const core::FileChangeEvent& a, const core::FileChangeEvent& b) {
        if (a.path != b.path) return a.path < b.path;
        if (a.removed != b.removed) return a.removed < b.removed;
        return a.kind < b.kind;
    });
    return events;
}

void PollFileWatcher::stop() {
    roots_.clear();
    last_poll_ns_ = 0u;
}

bool PollFileWatcher::scan_snapshot(StrView root, Snapshot& out) {
    namespace fs = std::filesystem;
    out.clear();

    const fs::path root_path = path_from_utf8(root);
    if (root_path.empty()) return false;
    std::error_code ec;
    const bool is_dir = fs::is_directory(root_path, ec);
    if (ec) return false;
    if (!is_dir) return true;

    for (fs::recursive_directory_iterator it(root_path, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) return false;

        std::error_code entry_ec;
        const auto status = it->symlink_status(entry_ec);
        if (entry_ec || fs::is_symlink(status) || !fs::is_regular_file(status)) continue;

        const fs::path relative = it->path().lexically_relative(root_path);
        if (relative.empty() || relative.is_absolute()) continue;
        bool escapes_root = false;
        for (const auto& part : relative) {
            if (part == "..") {
                escapes_root = true;
                break;
            }
        }
        if (escapes_root) continue;

        const auto ftime = it->last_write_time(entry_ec);
        if (entry_ec) continue;
        const auto fsize = it->file_size(entry_ec);
        if (entry_ec) continue;

        const i64 ticks = static_cast<i64>(ftime.time_since_epoch().count());
        out.insert_or_assign(generic_path_to_utf8(relative), FileStamp{ticks, static_cast<u64>(fsize)});
    }
    return !ec;
}

std::unique_ptr<core::IFileWatcher> make_polling_file_watcher(u64 debounce_ms) {
    return std::make_unique<PollFileWatcher>(debounce_ms, PollFileWatcher::PathMode::Relative);
}

} // namespace engine::client
