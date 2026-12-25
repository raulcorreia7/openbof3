#pragma once

#include <engine/client/editor_workspace.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/renderer.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/sim/game_host.hpp>

#include "../dev_overlay.hpp"
#include "../media.hpp"
#include "../mod_overlay.hpp"
#include "client_services.hpp"
#include "command.hpp"
#include "options.hpp"

#include <chrono>

namespace client {

class Client {
public:
    explicit Client(const Options& opts);
    ~Client();

    void Open();
    void OpenGame();
    void Report(core::StrView reason) const;
    void Screenshot() const;
    void Step(Command cmd);
    void TickGame(const sim::InputSnapshot& input, core::f64 dt, bool fast, bool extract);
    void PrintFrame() const;
    void Close();
    void Run();

private:
    void ConfigureBridgeAndPerf();
    void ConfigureCleanroomServices();
    void OpenRuntimeModule();
    void OpenStreamAndMedia();
    void OpenPcmCapture(const core::Str& pcm_out, bool has_stream);
    [[nodiscard]] bool IsPcmCaptureOpen() const noexcept;
    void WritePcmCapture(core::Span<const core::i16> samples);
    void FlushPcmCapture();
    void HandleHostCommands(Command& cmd);
    void ReloadHotSwapMods(bool& all_ok, core::Str& error_detail);
    void ReloadHotSwapShaders(bool& all_ok, core::Str& error_detail);
    void ReloadHotSwapUiDocs(bool& all_ok, core::Str& error_detail);
    void PerformAtomicHotSwap();
    void PresentFrameWithOverlay(const Command& cmd, bool extract_game, bool take_screenshot, core::cstr error_msg);
    void PresentSingleFrame(const Command& cmd, bool last, bool snapshot, std::chrono::steady_clock::time_point start);
    void RunSingleFrame(Command& cmd, bool last, bool fast, bool snapshot);
    void RunCommandFrames(Command& cmd, bool fast, bool snapshot);
    void ProcessPlaybackStream(bool fast);
    void ApplyResetBindings();
    void HandleRebinding();
    void PollLiveInput(bool mod_live_reload, core::u32& suppressed);
    void PresentDecoupledFrame(FixedTimestepClock& fixed_clock, core::f64 elapsed);
    bool StepOffscreenCommand(core::Str& line);
    void StepPacedFrame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                        bool decoupled_present, core::f64& elapsed_out);
    void DrawOverlays();
    void ReclaimOverlays() noexcept;
    void SyncViewportForFrame() noexcept;
    void HandleDevCommand(Command& cmd);
    void HandleEditorCommand(Command& cmd);
    void PopulateEditorDevLogs(EditorSnapshot& snap);
    void PopulateEditorTelemetry(EditorSnapshot& snap);
    void PopulateEditorGoldenDiff(EditorSnapshot& snap);
    [[nodiscard]] EditorSnapshot BuildEditorSnapshot();
    [[nodiscard]] EditorActions BuildEditorActions();
    void SyncDevConsoleInput();
    void ResetInputBindings();
    void LoadInputBindings();
    void SaveInputBindings();

    using CoreServices = ClientCoreServices;
    using CleanRoomServices = ClientCleanRoomServices;

    struct SimulationState {
        sim::SimWorld world{};
        const Options& options;
        sim::HostBridge& bridge;
        sim::GameHost host;
        LateLatchInput late_input{};

        SimulationState(const Options& opts, CoreServices& core)
            : options(opts), bridge(world.Registry().ctx().emplace<sim::HostBridge>()),
              host(world, &core.jobs, &core.assets, nullptr, &core.rng) {}
    };

    struct PresentationState {
        Media media{};
        SDLWindowPlatform window{};
        Renderer renderer{};
    };

    struct OverlayState {
        ModOverlay mod_overlay{};
        DevOverlay dev_overlay{};
        EditorWorkspace editor_workspace{};
        std::vector<core::Str> editor_log_cache{};
        std::array<FrameGraphPassTiming, 5u> frame_graph_passes{};
        std::vector<VmOpcodeWatch> vm_opcodes{};
        std::vector<FlagWatchEntry> flag_watches{};
        std::vector<core::Str> flag_name_storage{};
        GoldenDiffStats golden_diff{};
        std::vector<core::byte> golden_rgba{};
        core::u32 golden_w = 0u;
        core::u32 golden_h = 0u;
        core::Str last_editor_output{};
        std::vector<std::unique_ptr<io::IFileWatcher>> mod_watchers{};
    };

    struct PcmCapture;

    struct SessionState {
        SessionState();
        ~SessionState();

        core::HeapBox<PcmCapture> pcm{};
        core::UVec2 window_size{1280u, 720u};
        core::f64 tick_seconds = FrameSchedule::kSeconds;
        core::u64 shares = 0;
        core::u32 pending_dev_steps = 0;
        bool paused = false;
        bool dev_console_was_open = false;
        bool dev_mod_reload_pending = false;
    };

    // Declaration order guarantees reverse-order teardown:
    // overlays, game host / sim world, and services destroy BEFORE PresentationState (renderer/media/window).
    core::DynLib m_adapter;
    PresentationState m_present{};
    CoreServices m_core{};
    CleanRoomServices m_services{};
    SimulationState m_sim;
    OverlayState m_overlays{};
    SessionState m_session{};
};

} // namespace client
