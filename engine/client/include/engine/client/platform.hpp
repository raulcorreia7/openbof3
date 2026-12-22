#pragma once

// Platform window seams (HeadlessPlatform + SdlWindowPlatform) and polling IFileWatcher for shader/asset hot reload.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs.hpp>
#include <engine/sim/host_bridge.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

enum InputKeyBits : u32 {
    InputKeyNone = sim::HostInputNone,
    InputKeyUp = sim::HostInputUp,
    InputKeyDown = sim::HostInputDown,
    InputKeyLeft = sim::HostInputLeft,
    InputKeyRight = sim::HostInputRight,
    InputKeyConfirm = sim::HostInputConfirm,
    InputKeyCancel = sim::HostInputCancel,
    InputKeyMenu = sim::HostInputMenu,
    InputKeyAction = sim::HostInputAction,
    InputKeyLeader = sim::HostInputLeader,
    InputKeyAuxWest = sim::HostInputAuxWest,
    InputKeyAuxNorth = sim::HostInputAuxNorth,
    InputKeySave = sim::HostInputSave,
    InputKeyLoad = sim::HostInputLoad,
    InputKeyRewind = sim::HostInputRewind,
    InputKeyReload = sim::HostInputReload,
    InputKeyNext = sim::HostInputNext,
    InputKeyPrevious = sim::HostInputPrevious,
    InputKeyReloadGame = 1u << 15u,
    InputKeyShare = 1u << 16u,
    InputKeyEscape = 1u << 7u,
    InputKeyLeftTrigger = sim::HostInputLeftTrigger,
    InputKeyRightTrigger = sim::HostInputRightTrigger,
    InputKeySelect = sim::HostInputSelect,
    InputKeyLeftStick = sim::HostInputLeftStick,
    InputKeyRightStick = sim::HostInputRightStick,
    InputKeyPause = 1u << 25u,
    InputKeyFrameStep = 1u << 26u,
    InputKeyFastForward = 1u << 27u,
    InputKeyScreenshot = 1u << 28u,
    InputKeyMods = 1u << 29u,
    InputKeyDevOverlay = 1u << 30u,
    InputKeyDevConsole = 1u << 31u,
};

[[nodiscard]] bool save_png_rgba8(cstr path, u32 width, u32 height, MutByteSpan pixels);

// Returns detected physical system RAM in MiB via SDL_GetSystemRAM() (0 when unavailable).
[[nodiscard]] u64 query_system_ram_mb() noexcept;

// Relative module defaults live in lib/ beside the executable's bin/ directory.
[[nodiscard]] Str resolve_default_module_path(StrView compiled, StrView argv0);

struct WindowDesc {
    Str title = "Engine";
    u32 width = 1280;
    u32 height = 720;
    bool headless = true;
    bool fullscreen = false;
};

class IWindowPlatform {
public:
    virtual ~IWindowPlatform() = default;
    [[nodiscard]] virtual bool initialize(const WindowDesc& desc) = 0;
    virtual void poll_events() = 0;
    [[nodiscard]] virtual bool should_close() const noexcept = 0;
    [[nodiscard]] virtual UVec2 framebuffer_size() const noexcept = 0;
    virtual void shutdown() = 0;
};

// Deterministic headless platform driver (zero host display or audio usage).
class HeadlessPlatform final : public IWindowPlatform {
public:
    bool initialize(const WindowDesc& desc) override;
    void poll_events() override;
    [[nodiscard]] bool should_close() const noexcept override { return closed_; }
    [[nodiscard]] UVec2 framebuffer_size() const noexcept override { return size_; }
    void shutdown() override;

private:
    UVec2 size_{1280, 720};
    bool closed_ = false;
};

// Rebindable keyboard-scancode & gamepad-button map (100% platform-header-free; persisted in input.toml).
class InputActionMap {
public:
    InputActionMap() { reset_defaults(); }

    void reset_defaults();
    // Replaces the primary keyboard binding for `action_bit` while keeping secondary aliases unless they collide.
    void rebind_primary_key(u32 action_bit, u32 scancode);
    void clear_key_bindings(u32 action_bit);
    void add_key_binding(u32 scancode, u32 action_bit);
    [[nodiscard]] u32 action_mask_for_key(u32 scancode) const noexcept;
    [[nodiscard]] u32 action_mask_for_gamepad_button(u32 button) const noexcept;
    [[nodiscard]] Str format_action_keys(u32 action_bit) const;
    [[nodiscard]] std::vector<std::pair<u32, Str>> summary_labels() const;
    [[nodiscard]] Str serialize_toml() const;
    bool load_toml(StrView content);

    [[nodiscard]] const std::vector<std::pair<u32, u32>>& key_bindings() const noexcept { return key_bindings_; }
    [[nodiscard]] const std::vector<std::pair<u32, u32>>& gamepad_bindings() const noexcept {
        return gamepad_bindings_;
    }

    [[nodiscard]] static StrView action_name(u32 action_bit) noexcept;
    [[nodiscard]] static u32 action_bit_from_name(StrView name) noexcept;
    [[nodiscard]] static Str scancode_name(u32 scancode);
    [[nodiscard]] static u32 scancode_from_name(StrView name);

private:
    std::vector<std::pair<u32, u32>> key_bindings_;     // (scancode, action_bit)
    std::vector<std::pair<u32, u32>> gamepad_bindings_; // (button, action_bit)
};

// Real SDL3 window + event + keyboard/gamepad platform driver (header remains 100% SDL-free).
class SdlWindowPlatform final : public IWindowPlatform {
public:
    SdlWindowPlatform() = default;
    ~SdlWindowPlatform() override;

    SdlWindowPlatform(const SdlWindowPlatform&) = delete;
    SdlWindowPlatform& operator=(const SdlWindowPlatform&) = delete;

    bool initialize(const WindowDesc& desc) override;
    void poll_events() override;
    // Blocks in the OS event queue for up to timeout_ms (zero spin-wait when minimized/idle), then processes events.
    void wait_event_timeout_ms(i32 timeout_ms);
    [[nodiscard]] bool should_close() const noexcept override { return should_close_; }
    [[nodiscard]] UVec2 framebuffer_size() const noexcept override { return size_; }
    void shutdown() override;

    [[nodiscard]] void* native_window() const noexcept { return window_; }
    [[nodiscard]] bool is_key_down(u32 scancode) const noexcept;
    [[nodiscard]] bool has_focus() const noexcept { return has_focus_; }
    [[nodiscard]] u32 input_mask() const noexcept { return input_mask_; }
    // Includes wheel steps and taps released before the end of the last poll.
    [[nodiscard]] u32 pressed_mask() const noexcept { return pressed_mask_; }
    // Normalized [-1, 1] left-stick analog movement vector (0 inside deadzone).
    [[nodiscard]] Vec2 analog_move() const noexcept { return analog_move_; }
    // Most recent non-repeat keyboard scancode pressed during the last poll (0 if none).
    [[nodiscard]] u32 last_pressed_scancode() const noexcept { return last_pressed_scancode_; }
    // Enables or disables OS text input events for developer consoles without exposing SDL headers.
    void set_text_input_enabled(bool enabled) noexcept;
    [[nodiscard]] bool text_input_enabled() const noexcept { return text_input_enabled_; }
    // Drains accumulated UTF-8 text input received during poll_events().
    [[nodiscard]] Str take_text_input();
    // Drains scancodes pressed during poll_events() (includes key repeats while text input is enabled).
    [[nodiscard]] std::vector<u32> drain_pressed_scancodes();
    // Triggers controller rumble on all connected gamepads (frequencies in [0, 1]).
    void rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept;

    [[nodiscard]] InputActionMap& action_map() noexcept { return action_map_; }
    [[nodiscard]] const InputActionMap& action_map() const noexcept { return action_map_; }

private:
    static constexpr usize kMaxScancodes = 512u;

    void* window_ = nullptr;
    UVec2 size_{1280, 720};
    bool should_close_ = false;
    bool has_focus_ = true;
    bool video_inited_ = false;
    bool gamepad_inited_ = false;
    bool text_input_enabled_ = false;
    std::vector<void*> gamepads_;
    InputActionMap action_map_{};
    u32 input_mask_ = InputKeyNone;
    u32 pressed_mask_ = InputKeyNone;
    u32 mouse_mask_ = InputKeyNone;
    u32 last_pressed_scancode_ = 0u;
    Vec2 analog_move_{0.0f, 0.0f};
    std::array<u8, kMaxScancodes> key_down_{};
    Str text_input_buffer_;
    std::vector<u32> pressed_scancodes_;
};

// Portable recursive directory polling watcher implementing core::IFileWatcher for mod/asset hot reload.
class PollFileWatcher final : public core::IFileWatcher {
public:
    enum class PathMode : u8 { Relative, Full };

    // Direct construction preserves the original multi-root full-path watcher with no debounce.
    PollFileWatcher() noexcept;
    explicit PollFileWatcher(u64 debounce_ms, PathMode path_mode = PathMode::Full) noexcept;

    bool watch_directory(StrView directory) override;
    [[nodiscard]] std::vector<core::FileChangeEvent> poll_changes() override;
    void stop() override;

private:
    struct FileStamp {
        i64 mtime_ticks = 0;
        u64 size = 0;
    };

    using Snapshot = ankerl::unordered_dense::map<Str, FileStamp>;
    struct WatchedRoot {
        Str root;
        Str key;
        Snapshot snapshot;
        Snapshot scratch;
    };

    [[nodiscard]] static u64 now_ns() noexcept;
    static bool scan_snapshot(StrView root, Snapshot& out);

    u64 debounce_ns_ = 0u;
    u64 last_poll_ns_ = 0u;
    PathMode path_mode_ = PathMode::Full;
    std::vector<WatchedRoot> roots_;
};

// Portable recursive directory polling watcher for live hot-reload of scripts, textures, and locales.
[[nodiscard]] std::unique_ptr<core::IFileWatcher> make_polling_file_watcher(u64 debounce_ms = 50u);

} // namespace engine::client
