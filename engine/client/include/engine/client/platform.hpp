#pragma once

// Platform window seams (HeadlessPlatform + SdlWindowPlatform) and polling IFileWatcher for shader/asset hot reload.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs.hpp>
#include <engine/sim/host_bridge.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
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
    InputKeyLeftTrigger = 1u << 20u,
    InputKeyRightTrigger = 1u << 21u,
};

[[nodiscard]] bool save_png_rgba8(cstr path, u32 width, u32 height, MutByteSpan pixels);

// Returns detected physical system RAM in MiB via SDL_GetSystemRAM() (0 when unavailable).
[[nodiscard]] u64 query_system_ram_mb() noexcept;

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
    [[nodiscard]] u32 input_mask() const noexcept { return input_mask_; }
    // Includes wheel steps and taps released before the end of the last poll.
    [[nodiscard]] u32 pressed_mask() const noexcept { return pressed_mask_; }

private:
    static constexpr usize kMaxScancodes = 512u;

    void* window_ = nullptr;
    UVec2 size_{1280, 720};
    bool should_close_ = false;
    bool video_inited_ = false;
    bool gamepad_inited_ = false;
    std::vector<void*> gamepads_;
    u32 input_mask_ = InputKeyNone;
    u32 pressed_mask_ = InputKeyNone;
    u32 mouse_mask_ = InputKeyNone;
    std::array<u8, kMaxScancodes> key_down_{};
};

// Portable polling file watcher implementing core::IFileWatcher for shader/asset hot reload.
class PollFileWatcher final : public core::IFileWatcher {
public:
    bool watch_directory(StrView directory) override;
    [[nodiscard]] std::vector<core::FileChangeEvent> poll_changes() override;
    void stop() override;

private:
    std::vector<Str> directories_;
    ankerl::unordered_dense::map<Str, i64> mtimes_;
};

} // namespace engine::client
