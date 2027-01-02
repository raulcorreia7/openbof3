#pragma once

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <atomic>
#include <vector>

namespace platform {

using core::cstr;
using core::f32;
using core::i32;
using core::MutByteSpan;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;

inline constexpr u32 kDefaultWindowWidth = 1280u;
inline constexpr u32 kDefaultWindowHeight = 720u;
inline constexpr u8 kMouseButtonLeft = 1u << 0u;
inline constexpr u8 kMouseButtonRight = 1u << 1u;
inline constexpr u8 kMouseButtonMiddle = 1u << 2u;

// Modifier bits live above USB scancodes. Each press keeps its original chord until key-up.
inline constexpr usize kMaxScancodes = 512u;
inline constexpr u32 kKeyCtrl = 1u << 16u;
inline constexpr u32 kKeyAlt = 1u << 17u;
inline constexpr u32 kKeyShift = 1u << 18u;
inline constexpr u32 kKeyMeta = 1u << 19u;
inline constexpr u32 kKeyModifiers = kKeyCtrl | kKeyAlt | kKeyShift | kKeyMeta;

enum class GamepadLabel : u8 { Unknown, A, B, X, Y, Cross, Circle, Square, Triangle };

enum class GamepadButton : u8 {
    South = 0,
    East = 1,
    West = 2,
    North = 3,
    Back = 4,
    Guide = 5,
    Start = 6,
    LeftStick = 7,
    RightStick = 8,
    LeftShoulder = 9,
    RightShoulder = 10,
    DpadUp = 11,
    DpadDown = 12,
    DpadLeft = 13,
    DpadRight = 14,
};

[[nodiscard]] Str ScancodeName(u32 scancode);
[[nodiscard]] u32 ScancodeFromName(StrView name);

enum class VSyncMode : u8 {
    Adaptive = 0,
    On,
    Off,
};

struct WindowDesc {
    Str title = "Engine";
    u32 width = kDefaultWindowWidth;
    u32 height = kDefaultWindowHeight;
    bool headless = true;
    bool fullscreen = false;
};

struct DisplayMetrics {
    i32 drawable_width = static_cast<i32>(kDefaultWindowWidth);
    i32 drawable_height = static_cast<i32>(kDefaultWindowHeight);
    i32 logical_width = static_cast<i32>(kDefaultWindowWidth);
    i32 logical_height = static_cast<i32>(kDefaultWindowHeight);
    i32 safe_x = 0;
    i32 safe_y = 0;
    i32 safe_w = static_cast<i32>(kDefaultWindowWidth);
    i32 safe_h = static_cast<i32>(kDefaultWindowHeight);
    f32 display_scale = 1.0f;
};

struct RawGamepadState {
    u64 buttons_down_mask = 0u;
    Vec2 left_stick{0.0f, 0.0f};
    Vec2 right_stick{0.0f, 0.0f};
    f32 left_trigger = 0.0f;
    f32 right_trigger = 0.0f;
};

struct MouseState {
    Vec2 normalized_pos{0.5f, 0.5f};
    u8 held_buttons = 0u;
    u8 pressed_buttons = 0u;
    i32 wheel_y = 0;
};

class HeadlessWindowHost final {
public:
    bool Initialize(const WindowDesc& desc);
    void PollEvents();
    [[nodiscard]] bool ShouldClose() const noexcept { return m_closed; }
    [[nodiscard]] UVec2 FramebufferSize() const noexcept { return m_size; }
    [[nodiscard]] DisplayMetrics CurrentDisplayMetrics() const noexcept { return m_metrics; }
    void Shutdown();

private:
    UVec2 m_size{kDefaultWindowWidth, kDefaultWindowHeight};
    DisplayMetrics m_metrics{};
    bool m_closed = false;
};

// SDL3 window + event + keyboard/gamepad host (header stays 100% SDL-free).
class SdlWindowHost final {
public:
    SdlWindowHost() = default;
    ~SdlWindowHost();

    SdlWindowHost(const SdlWindowHost&) = delete;
    SdlWindowHost& operator=(const SdlWindowHost&) = delete;

    bool Initialize(const WindowDesc& desc);
    void PollEvents();
    void WaitEventTimeoutMs(i32 timeout_ms);
    [[nodiscard]] bool ShouldClose() const noexcept { return m_should_close; }
    [[nodiscard]] UVec2 FramebufferSize() const noexcept { return m_size; }
    [[nodiscard]] DisplayMetrics CurrentDisplayMetrics() const noexcept { return m_metrics; }
    void Shutdown();

    [[nodiscard]] void* NativeWindow() const noexcept { return m_window; }
    [[nodiscard]] bool IsKeyDown(u32 scancode) const noexcept;
    [[nodiscard]] bool IsChordDown(u32 chord) const noexcept;
    [[nodiscard]] bool ToggleFullscreen() noexcept;
    [[nodiscard]] core::Opt<GamepadLabel> SouthButtonLabel() const noexcept {
        if (!m_using_gamepad) return {};
        return m_south_label;
    }
    [[nodiscard]] bool HasFocus() const noexcept;
    [[nodiscard]] f32 DisplayRefreshHz() const noexcept { return m_refresh_hz; }
    void SetVSyncMode(VSyncMode mode) noexcept;
    [[nodiscard]] VSyncMode CurrentVSyncMode() const noexcept {
        return static_cast<VSyncMode>(m_vsync_mode.load(std::memory_order_acquire));
    }
    [[nodiscard]] u32 LastPressedScancode() const noexcept { return m_last_pressed_scancode; }
    void SetTextInputEnabled(bool enabled) noexcept;
    [[nodiscard]] bool TextInputEnabled() const noexcept { return m_text_input_enabled; }
    [[nodiscard]] Str TakeTextInput();
    [[nodiscard]] bool SetClipboardText(StrView text) const noexcept;
    [[nodiscard]] core::Opt<Str> GetClipboardText() const;
    [[nodiscard]] std::vector<u32> DrainPressedScancodes();
    void Rumble(f32 low_frequency, f32 high_frequency, u32 duration_ms) noexcept;
    [[nodiscard]] MouseState CurrentMouseState() const noexcept { return m_mouse_state; }
    [[nodiscard]] const std::vector<u32>& FramePressedKeys() const noexcept { return m_frame_pressed_keys; }
    [[nodiscard]] const std::vector<u32>& FramePressedGamepadButtons() const noexcept {
        return m_frame_pressed_gamepad_buttons;
    }
    [[nodiscard]] RawGamepadState CurrentGamepadState() const noexcept { return m_gamepad_state; }
    [[nodiscard]] u32 GamepadGeneration() const noexcept { return m_gamepad_generation; }

private:
    struct EventPump;

    void RefreshWindowMetrics() noexcept;
    void SetDrawableSize(i32 width, i32 height) noexcept;
    void OpenGamepads();
    void UpdateGamepads();
    void ClearInput() noexcept;

    void* m_window = nullptr;
    UVec2 m_size{kDefaultWindowWidth, kDefaultWindowHeight};
    DisplayMetrics m_metrics{};
    f32 m_refresh_hz = 60.0f;
    std::atomic<u8> m_vsync_mode{static_cast<u8>(VSyncMode::On)};
    bool m_should_close = false;
    bool m_has_focus = true;
    bool m_video_inited = false;
    bool m_gamepad_inited = false;
    bool m_text_input_enabled = false;
    std::vector<void*> m_gamepads;
    u32 m_gamepad_generation = 0u;
    bool m_using_gamepad = false;
    u32 m_last_pressed_scancode = 0u;
    MouseState m_mouse_state{};
    RawGamepadState m_gamepad_state{};
    std::array<u32, kMaxScancodes> m_key_down{};
    void* m_active_pad = nullptr;
    GamepadLabel m_south_label = GamepadLabel::Unknown;
    Str m_text_input_buffer;
    std::vector<u32> m_pressed_scancodes;
    std::vector<u32> m_frame_pressed_keys;
    std::vector<u32> m_frame_pressed_gamepad_buttons;
};

} // namespace platform
