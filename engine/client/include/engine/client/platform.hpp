#pragma once

// Platform window seams (HeadlessPlatform + SDLWindowPlatform) and polling IFileWatcher for shader/asset hot reload.

#include <engine/base/io/async_vfs.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/client/display_layout.hpp>
#include <engine/sim/host_bridge.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace client {

using namespace core;
using core::Str;
using core::StrView;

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

inline constexpr u8 kMouseButtonLeft = 1u << 0u;
inline constexpr u8 kMouseButtonRight = 1u << 1u;
inline constexpr u8 kMouseButtonMiddle = 1u << 2u;

struct MouseState {
    Vec2 normalized_pos{0.5f, 0.5f};
    u8 held_buttons = 0u;
    u8 pressed_buttons = 0u;
    i32 wheel_y = 0;
};

[[nodiscard]] bool SavePngRgba8(cstr path, u32 width, u32 height, MutByteSpan pixels);

// Returns detected physical system RAM in MiB via SDL_GetSystemRAM() (0 when unavailable).
[[nodiscard]] u64 QuerySystemRamMb() noexcept;

// Relative module defaults live in lib/ beside the executable's bin/ directory.
[[nodiscard]] Str ResolveDefaultModulePath(StrView compiled, StrView argv0);

inline constexpr u32 kDefaultWindowWidth = 1280u;
inline constexpr u32 kDefaultWindowHeight = 720u;
inline constexpr u64 kDefaultFileWatcherDebounceMs = 50u;

struct WindowDesc {
    Str title = "Engine";
    u32 width = kDefaultWindowWidth;
    u32 height = kDefaultWindowHeight;
    bool headless = true;
    bool fullscreen = false;
};

class IWindowPlatform {
public:
    virtual ~IWindowPlatform() = default;
    [[nodiscard]] virtual bool Initialize(const WindowDesc& desc) = 0;
    virtual void PollEvents() = 0;
    [[nodiscard]] virtual bool ShouldClose() const noexcept = 0;
    [[nodiscard]] virtual UVec2 FramebufferSize() const noexcept = 0;
    [[nodiscard]] virtual DisplayInput CurrentDisplayInput() const noexcept = 0;
    [[nodiscard]] virtual WidescreenLayout CurrentDisplayLayout() const noexcept {
        return DetectWidescreenLayout(CurrentDisplayInput());
    }
    virtual void Shutdown() = 0;
};

// Deterministic headless platform driver (zero host display or audio usage).
class HeadlessPlatform final : public IWindowPlatform {
public:
    bool Initialize(const WindowDesc& desc) override;
    void PollEvents() override;
    [[nodiscard]] bool ShouldClose() const noexcept override { return m_closed; }
    [[nodiscard]] UVec2 FramebufferSize() const noexcept override { return m_size; }
    [[nodiscard]] DisplayInput CurrentDisplayInput() const noexcept override { return m_display_input; }
    [[nodiscard]] WidescreenLayout CurrentDisplayLayout() const noexcept override { return m_display_layout; }
    void Shutdown() override;

private:
    UVec2 m_size{kDefaultWindowWidth, kDefaultWindowHeight};
    DisplayInput m_display_input{};
    WidescreenLayout m_display_layout{};
    bool m_closed = false;
};

// Rebindable keyboard-scancode & gamepad-button map (100% platform-header-free; persisted in input.toml).
class InputActionMap {
public:
    InputActionMap() { ResetDefaults(); }

    void ResetDefaults();
    // Replaces the primary keyboard binding for `action_bit` while keeping secondary aliases unless they collide.
    void RebindPrimaryKey(u32 action_bit, u32 scancode);
    void ClearKeyBindings(u32 action_bit);
    void AddKeyBinding(u32 scancode, u32 action_bit);
    [[nodiscard]] u32 ActionMaskForKey(u32 scancode) const noexcept;
    [[nodiscard]] u32 ActionMaskForGamepadButton(u32 button) const noexcept;
    [[nodiscard]] Str FormatActionKeys(u32 action_bit) const;
    [[nodiscard]] std::vector<std::pair<u32, Str>> SummaryLabels() const;
    [[nodiscard]] Str SerializeToml() const;
    bool LoadToml(StrView content);

    [[nodiscard]] const std::vector<std::pair<u32, u32>>& KeyBindings() const noexcept { return m_key_bindings; }
    [[nodiscard]] const std::vector<std::pair<u32, u32>>& GamepadBindings() const noexcept {
        return m_gamepad_bindings;
    }

    [[nodiscard]] static StrView ActionName(u32 action_bit) noexcept;
    [[nodiscard]] static u32 ActionBitFromName(StrView name) noexcept;
    [[nodiscard]] static Str ScancodeName(u32 scancode);
    [[nodiscard]] static u32 ScancodeFromName(StrView name);

private:
    std::vector<std::pair<u32, u32>> m_key_bindings;     // (scancode, action_bit)
    std::vector<std::pair<u32, u32>> m_gamepad_bindings; // (button, action_bit)
};

// Real SDL3 window + event + keyboard/gamepad platform driver (header remains 100% SDL-free).
class SDLWindowPlatform final : public IWindowPlatform {
public:
    SDLWindowPlatform() = default;
    ~SDLWindowPlatform() override;

    SDLWindowPlatform(const SDLWindowPlatform&) = delete;
    SDLWindowPlatform& operator=(const SDLWindowPlatform&) = delete;

    bool Initialize(const WindowDesc& desc) override;
    void PollEvents() override;
    // Blocks in the OS event queue for up to timeout_ms (zero spin-wait when minimized/idle), then processes events.
    void WaitEventTimeoutMs(i32 timeout_ms);
    [[nodiscard]] bool ShouldClose() const noexcept override { return m_should_close; }
    [[nodiscard]] UVec2 FramebufferSize() const noexcept override { return m_size; }
    [[nodiscard]] DisplayInput CurrentDisplayInput() const noexcept override { return m_display_input; }
    [[nodiscard]] WidescreenLayout CurrentDisplayLayout() const noexcept override { return m_display_layout; }
    void Shutdown() override;

    [[nodiscard]] void* NativeWindow() const noexcept { return m_window; }
    [[nodiscard]] bool IsKeyDown(u32 scancode) const noexcept;
    [[nodiscard]] bool HasFocus() const noexcept { return m_has_focus; }
    [[nodiscard]] u32 InputMask() const noexcept { return m_input_mask; }
    // Includes wheel steps and taps released before the end of the last poll.
    [[nodiscard]] u32 PressedMask() const noexcept { return m_pressed_mask; }
    // Normalized [-1, 1] left-stick analog movement vector (0 inside deadzone).
    [[nodiscard]] Vec2 AnalogMove() const noexcept { return m_analog_move; }
    // Most recent non-repeat keyboard scancode pressed during the last poll (0 if none).
    [[nodiscard]] u32 LastPressedScancode() const noexcept { return m_last_pressed_scancode; }
    // Enables or disables OS text input events for developer consoles without exposing SDL headers.
    void SetTextInputEnabled(bool enabled) noexcept;
    [[nodiscard]] bool TextInputEnabled() const noexcept { return m_text_input_enabled; }
    // Drains accumulated UTF-8 text input received during poll_events().
    [[nodiscard]] Str TakeTextInput();
    // Drains scancodes pressed during poll_events() (includes key repeats while text input is enabled).
    [[nodiscard]] std::vector<u32> DrainPressedScancodes();
    // Triggers controller rumble on all connected gamepads (frequencies in [0, 1]).
    void Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept;
    [[nodiscard]] MouseState CurrentMouseState() const noexcept { return m_mouse_state; }
    [[nodiscard]] bool ConsumeEditorTogglePressed() noexcept;

    [[nodiscard]] InputActionMap& ActionMap() noexcept { return m_action_map; }
    [[nodiscard]] const InputActionMap& ActionMap() const noexcept { return m_action_map; }

private:
    static constexpr usize kMaxScancodes = 512u;

    void* m_window = nullptr;
    UVec2 m_size{kDefaultWindowWidth, kDefaultWindowHeight};
    DisplayInput m_display_input{};
    WidescreenLayout m_display_layout{};
    bool m_should_close = false;
    bool m_has_focus = true;
    bool m_video_inited = false;
    bool m_gamepad_inited = false;
    bool m_text_input_enabled = false;
    std::vector<void*> m_gamepads;
    InputActionMap m_action_map{};
    u32 m_input_mask = InputKeyNone;
    u32 m_pressed_mask = InputKeyNone;
    u32 m_mouse_mask = InputKeyNone;
    u32 m_last_pressed_scancode = 0u;
    Vec2 m_analog_move{0.0f, 0.0f};
    MouseState m_mouse_state{};
    bool m_editor_toggle_pressed = false;
    std::array<u8, kMaxScancodes> m_key_down{};
    Str m_text_input_buffer;
    std::vector<u32> m_pressed_scancodes;
};

// Portable recursive directory polling watcher implementing io::IFileWatcher for mod/asset hot reload.
class PollFileWatcher final : public io::IFileWatcher {
public:
    enum class PathMode : u8 { Relative, Full };

    // Direct construction preserves the original multi-root full-path watcher with no debounce.
    PollFileWatcher() noexcept;
    explicit PollFileWatcher(u64 debounce_ms, PathMode path_mode = PathMode::Full) noexcept;

    bool WatchDirectory(StrView directory) override;
    [[nodiscard]] std::vector<io::FileChangeEvent> PollChanges() override;
    void Stop() override;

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

    [[nodiscard]] static u64 NowNs() noexcept;
    static bool ScanSnapshot(StrView root, Snapshot& out);

    u64 m_debounce_ns = 0u;
    u64 m_last_poll_ns = 0u;
    PathMode m_path_mode = PathMode::Full;
    std::vector<WatchedRoot> m_roots;
};

// Portable recursive directory polling watcher for live hot-reload of scripts, textures, and locales.
[[nodiscard]] std::unique_ptr<io::IFileWatcher> MakePollingFileWatcher(u64 debounce_ms = kDefaultFileWatcherDebounceMs);

} // namespace client
