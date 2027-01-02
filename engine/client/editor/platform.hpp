#pragma once

// Platform windows and input bindings for interactive and offscreen clients.

#include <engine/client/render/display_layout.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/platform/image_io.hpp>
#include <engine/platform/paths.hpp>
#include <engine/platform/sdl/window.hpp>
#include <engine/platform/watch/file_watcher.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/input_glyphs.hpp>

#include <array>
#include <utility>
#include <vector>

namespace client {

using core::cstr;
using core::f32;
using core::f64;
using core::i32;
using core::MutByteSpan;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;
using platform::kDefaultFileWatcherDebounceMs;
using platform::kDefaultWindowHeight;
using platform::kDefaultWindowWidth;
using platform::kMouseButtonLeft;
using platform::kMouseButtonMiddle;
using platform::kMouseButtonRight;
using platform::MakeNativeFileWatcher;
using platform::MakePollingFileWatcher;
using platform::MouseState;
using platform::OpenDirectoryWatcher;
using platform::PollFileWatcher;
using platform::WindowDesc;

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
    InputKeyDash = sim::HostInputDash,
    InputKeyPartyMenu = sim::HostInputPartyMenu,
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

using platform::QuerySystemRamMb;
using platform::ResolveDefaultModulePath;
using platform::SavePngRgba8;

// Deterministic headless platform driver (zero host display or audio usage).
class HeadlessPlatform final {
public:
    bool Initialize(const WindowDesc& desc);
    void PollEvents();
    [[nodiscard]] bool ShouldClose() const noexcept { return m_host.ShouldClose(); }
    [[nodiscard]] UVec2 FramebufferSize() const noexcept { return m_host.FramebufferSize(); }
    [[nodiscard]] DisplayInput CurrentDisplayInput() const noexcept { return m_display_input; }
    [[nodiscard]] WidescreenLayout CurrentDisplayLayout() const noexcept { return m_display_layout; }
    void Shutdown();

private:
    platform::HeadlessWindowHost m_host{};
    DisplayInput m_display_input{};
    WidescreenLayout m_display_layout{};
};

enum class InputProfile : u8 {
    Default = 0,
    Classic = 1,
};

// Desktop shortcuts are edges owned by the host. They never enter replay or game masks.
enum class Shortcut : u8 {
    None,
    Report,
    Back,
    HostMenu,
    Radial,
    Controls,
    Guide,
    PreviousSlot,
    NextSlot,
    Metrics,
    Fullscreen,
    Quit,
    Profiler,
    Editor,
    ToggleTurbo,
    CycleTurbo,
    Reset,
    Station1,
    Station2,
    Station3,
    Station4,
    Station5,
    Station6,
    Station7,
    Station8,
    Station9,
};

[[nodiscard]] Shortcut ShortcutForKey(u32 chord) noexcept;

struct InputChord {
    std::vector<u32> keys{};
    std::vector<u32> gamepad_buttons{};

    [[nodiscard]] bool Empty() const noexcept { return keys.empty() && gamepad_buttons.empty(); }
    [[nodiscard]] usize Size() const noexcept { return keys.size() + gamepad_buttons.size(); }
    [[nodiscard]] bool operator==(const InputChord&) const noexcept = default;
};

enum class ChordCapturePhase : u8 {
    Idle = 0,
    WaitingForNeutral,
    Capturing,
    Committed,
    Cancelled,
};

// Captures simultaneous keyboard/gamepad chords: waits for all inputs neutral, tracks the largest
// simultaneous set held, commits on the first release, and cancels cleanly on Escape.
class ChordCaptureState {
public:
    static constexpr u32 kEscapeScancode = 41u;

    void Begin() noexcept;
    void Reset() noexcept;
    ChordCapturePhase Update(Span<const u32> held_keys, Span<const u32> held_gamepad_buttons);

    [[nodiscard]] ChordCapturePhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] bool Active() const noexcept {
        return m_phase == ChordCapturePhase::WaitingForNeutral || m_phase == ChordCapturePhase::Capturing;
    }
    [[nodiscard]] bool IsCommitted() const noexcept { return m_phase == ChordCapturePhase::Committed; }
    [[nodiscard]] bool IsCancelled() const noexcept { return m_phase == ChordCapturePhase::Cancelled; }
    [[nodiscard]] const InputChord& Captured() const noexcept { return m_peak_chord; }

private:
    ChordCapturePhase m_phase = ChordCapturePhase::Idle;
    InputChord m_peak_chord{};
    InputChord m_last_chord{};
};

// Clears opposing cardinal directions when held simultaneously (Left+Right and Up+Down).
[[nodiscard]] u32 CancelOpposingDirections(u32 mask) noexcept;

// Tracks simultaneous Start+Back hold for menu/input recovery; triggers strictly once at >= 1.0s
// and resets immediately if either button is released.
class RecoveryHoldTracker {
public:
    static constexpr f64 kTriggerDurationSec = 1.0;

    [[nodiscard]] bool Step(bool start_held, bool back_held, f64 dt_sec) noexcept;
    void Reset() noexcept {
        m_accum_sec = 0.0;
        m_triggered = false;
    }
    [[nodiscard]] f64 AccumulatedSec() const noexcept { return m_accum_sec; }

private:
    f64 m_accum_sec = 0.0;
    bool m_triggered = false;
};

// Rebindable keyboard-scancode & gamepad-button map (100% platform-header-free; persisted in input.toml).
class InputActionMap {
public:
    InputActionMap();

    void ResetDefaults(InputProfile profile = InputProfile::Default);
    // A settings rebind replaces the action's aliases and takes ownership of the chord.
    [[nodiscard]] bool BindKey(u32 action_bit, u32 scancode);
    [[nodiscard]] u32 ActionMaskForKey(u32 scancode) const noexcept;
    [[nodiscard]] u32 ActionMaskForGamepadButton(u32 button) const noexcept;
    void SetSwapConfirmCancel(bool swap) noexcept { m_swap_confirm_cancel = swap; }
    [[nodiscard]] sim::InputGlyphFamily GlyphFamily(Opt<platform::GamepadLabel> label) const noexcept;
    [[nodiscard]] Str FormatActionKeys(u32 action_bit) const;
    [[nodiscard]] std::vector<std::pair<u32, Str>> SummaryLabels() const;
    [[nodiscard]] Str SerializeToml() const;
    [[nodiscard]] core::Expected<void, Str> ApplyOverrides(StrView content);

    [[nodiscard]] const std::vector<std::pair<u32, u32>>& KeyBindings() const noexcept { return m_key_bindings; }
    [[nodiscard]] const std::vector<std::pair<u32, u32>>& GamepadBindings() const noexcept {
        return m_gamepad_bindings;
    }

    [[nodiscard]] static StrView ActionName(u32 action_bit) noexcept;
    [[nodiscard]] static u32 ActionBitFromName(StrView name) noexcept;
    [[nodiscard]] static Str ScancodeName(u32 scancode);
    [[nodiscard]] static u32 ScancodeFromName(StrView name);
    [[nodiscard]] static StrView GamepadButtonName(u32 button) noexcept;
    [[nodiscard]] static Opt<u32> GamepadButtonFromName(StrView name) noexcept;

private:
    InputProfile m_profile = InputProfile::Default;
    bool m_swap_confirm_cancel = false;
    std::vector<std::pair<u32, u32>> m_key_bindings;     // (scancode, action_bit)
    std::vector<std::pair<u32, u32>> m_gamepad_bindings; // (button, action_bit)
};

struct GamepadInput {
    u32 held = 0u;
    u32 pressed = 0u;
    Vec2 move{};
    Vec2 look{};
    f32 trigger_l = 0.0f;
    f32 trigger_r = 0.0f;
    Shortcut shortcut = Shortcut::None;
};

class GamepadSampler {
public:
    [[nodiscard]] GamepadInput Sample(const platform::RawGamepadState& pad, Span<const u32> pressed,
                                      const InputActionMap& map, f64 dt_sec) noexcept;

private:
    RecoveryHoldTracker m_recovery{};
    u64 m_suppressed = 0u;
};

// Client window + action-map adapter backed by platform::SdlWindowHost (100% SDL-free).
class ClientWindow final {
public:
    bool Initialize(const WindowDesc& desc);
    void PollEvents();
    void PollEvents(f64 dt_sec);
    // Blocks in the OS event queue for up to timeout_ms (zero spin-wait when minimized/idle), then processes events.
    void WaitEventTimeoutMs(i32 timeout_ms);
    [[nodiscard]] bool ShouldClose() const noexcept { return m_host.ShouldClose(); }
    [[nodiscard]] UVec2 FramebufferSize() const noexcept { return m_host.FramebufferSize(); }
    [[nodiscard]] DisplayInput CurrentDisplayInput() const noexcept { return m_display_input; }
    [[nodiscard]] WidescreenLayout CurrentDisplayLayout() const noexcept { return m_display_layout; }

    [[nodiscard]] void* NativeWindow() const noexcept { return m_host.NativeWindow(); }
    [[nodiscard]] bool HasFocus() const noexcept;
    [[nodiscard]] f32 DisplayRefreshHz() const noexcept { return m_host.DisplayRefreshHz(); }
    void SetVSyncMode(platform::VSyncMode mode) noexcept { m_host.SetVSyncMode(mode); }
    [[nodiscard]] platform::VSyncMode CurrentVSyncMode() const noexcept { return m_host.CurrentVSyncMode(); }
    [[nodiscard]] u32 InputMask() const noexcept { return m_input_mask; }
    // Includes wheel steps and taps released before the end of the last poll.
    [[nodiscard]] u32 PressedMask() const noexcept { return m_pressed_mask; }
    // Repeat edges firing on the 60 Hz menu cadence (0.25s initial delay, 4/60s interval).
    [[nodiscard]] u32 RepeatedMask() const noexcept { return m_repeated_mask; }
    [[nodiscard]] const GamepadInput& Pad() const noexcept { return m_pad; }
    // Most recent non-repeat keyboard scancode pressed during the last poll (0 if none).
    [[nodiscard]] u32 LastPressedScancode() const noexcept { return m_host.LastPressedScancode(); }
    // Enables or disables OS text input events for developer consoles without exposing SDL headers.
    void SetTextInputEnabled(bool enabled) noexcept { m_host.SetTextInputEnabled(enabled); }
    [[nodiscard]] bool TextInputEnabled() const noexcept { return m_host.TextInputEnabled(); }
    // Drains accumulated UTF-8 text input received during poll_events().
    [[nodiscard]] Str TakeTextInput();
    [[nodiscard]] bool SetClipboardText(StrView text) const noexcept { return m_host.SetClipboardText(text); }
    [[nodiscard]] Opt<Str> GetClipboardText() const { return m_host.GetClipboardText(); }
    // Drains scancodes pressed during poll_events() (includes key repeats while text input is enabled).
    [[nodiscard]] std::vector<u32> DrainPressedScancodes();
    // Triggers controller rumble on all connected gamepads (frequencies in [0, 1]).
    void Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept;
    [[nodiscard]] MouseState CurrentMouseState() const noexcept { return m_host.CurrentMouseState(); }
    [[nodiscard]] sim::InputGlyphFamily ActiveInputGlyphFamily() const noexcept {
        return m_action_map.GlyphFamily(m_host.SouthButtonLabel());
    }
    [[nodiscard]] u32 GamepadReconnectGeneration() const noexcept { return m_host.GamepadGeneration(); }
    [[nodiscard]] Span<const Shortcut> Shortcuts() const noexcept { return m_shortcuts; }
    [[nodiscard]] bool ToggleFullscreen() noexcept { return m_host.ToggleFullscreen(); }

    [[nodiscard]] InputActionMap& ActionMap() noexcept { return m_action_map; }
    [[nodiscard]] const InputActionMap& ActionMap() const noexcept { return m_action_map; }

private:
    void ClearInput() noexcept;
    void SyncDisplayMetrics() noexcept;
    void SyncStateFromHost(f64 dt_sec) noexcept;

    platform::SdlWindowHost m_host{};
    DisplayInput m_display_input{};
    WidescreenLayout m_display_layout{};
    InputActionMap m_action_map{};
    u32 m_input_mask = InputKeyNone;
    u32 m_pressed_mask = InputKeyNone;
    u32 m_repeated_mask = InputKeyNone;
    GamepadInput m_pad{};
    std::array<f64, 32u> m_hold_time_sec{};
    std::array<f64, 32u> m_repeat_accum_sec{};
    std::vector<Shortcut> m_shortcuts;
    GamepadSampler m_gamepad{};
};

} // namespace client
