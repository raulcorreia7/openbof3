#pragma once

#include <engine/client/editor_workspace.hpp>
#include <engine/client/feedback_world.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/nextgen_pipeline.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/platform.hpp>
#include <engine/client/renderer.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/core/io/async_vfs.hpp>
#include <engine/core/io/dev_overlay.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/rng.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../dev_overlay.hpp"
#include "../media.hpp"
#include "../mod_overlay.hpp"
#include "command.hpp"
#include "options.hpp"

#include <chrono>
#include <fstream>
#include <memory>
#include <vector>

namespace client {

using namespace core;
using core::DynLib;
using core::Str;
using core::StrView;
using sim::GameHost;
using sim::HostBridge;
using sim::InputSnapshot;
using sim::SimWorld;

class Client {
public:
    explicit Client(const Options& opts);

    void Open();
    void OpenGame();
    void Report(StrView reason) const;
    void Screenshot() const;
    void Step(Command cmd);
    void TickGame(const InputSnapshot& input, f64 dt, bool fast, bool extract);
    void PrintFrame() const;
    void Close();
    void Run();

private:
    void ConfigureBridgeAndPerf();
    void ConfigureCleanroomServices();
    void OpenRuntimeModule();
    void OpenStreamAndMedia();
    void HandleHostCommands(Command& cmd);
    void ReloadHotSwapMods(bool& all_ok, Str& error_detail);
    void ReloadHotSwapShaders(bool& all_ok, Str& error_detail);
    void ReloadHotSwapUiDocs(bool& all_ok, Str& error_detail);
    void PerformAtomicHotSwap();
    void PresentFrameWithOverlay(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg);
    void PresentSingleFrame(const Command& cmd, bool last, bool snapshot, std::chrono::steady_clock::time_point start);
    void RunSingleFrame(Command& cmd, bool last, bool fast, bool snapshot);
    void RunCommandFrames(Command& cmd, bool fast, bool snapshot);
    void ProcessPlaybackStream(bool fast);
    void ApplyResetBindings();
    void HandleRebinding();
    void PollLiveInput(bool mod_live_reload, u32& suppressed);
    void PresentDecoupledFrame(FixedTimestepClock& fixed_clock, f64 elapsed);
    bool StepOffscreenCommand(Str& line);
    void StepPacedFrame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                        bool decoupled_present, f64& elapsed_out);
    void DrawOverlays();
    void ReclaimOverlays() noexcept;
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

    struct CoreServices {
        core::JobSystem jobs{2u};
        io::AsyncVFS vfs{jobs};
        core::AssetSystem assets{vfs};
        core::RNGHub rng{kDefaultRngSeed};
        io::Vfs dev_vfs{};
        io::DevOverlay vfs_dev_overlay{};
    };

    struct CleanRoomServices {
        VisualRegistry visuals{};
        FeedbackWorld feedback{};
        NextGenPipeline nextgen{};
        NotificationCenter notifications{};
        std::shared_ptr<NativeOverlayBackend> overlay_ui{};
        std::shared_ptr<RmlUiBackend> rml_ui{};
        std::shared_ptr<IUIBackend> ui_backend{};
        std::vector<Str> mounted_screens{};
        core::VirtualArena ui_arena{};
        usize lent_ui_quads = 0u;
        usize lent_ui_labels = 0u;
    };

    struct SimulationState {
        SimWorld world{};
        const Options& options;
        HostBridge& bridge;
        GameHost host;
        LateLatchInput late_input{};

        SimulationState(const Options& opts, CoreServices& core)
            : options(opts), bridge(world.Registry().ctx().emplace<HostBridge>()),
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
        std::vector<Str> editor_log_cache{};
        std::array<FrameGraphPassTiming, 5u> frame_graph_passes{};
        std::vector<VmOpcodeWatch> vm_opcodes{};
        std::vector<FlagWatchEntry> flag_watches{};
        std::vector<Str> flag_name_storage{};
        GoldenDiffStats golden_diff{};
        std::vector<byte> golden_rgba{};
        u32 golden_w = 0u;
        u32 golden_h = 0u;
        Str last_editor_output{};
        std::vector<std::unique_ptr<io::IFileWatcher>> mod_watchers{};
    };

    struct SessionState {
        std::ofstream pcm{};
        f64 tick_seconds = FrameSchedule::kSeconds;
        u64 shares = 0;
        u32 pending_dev_steps = 0;
        bool paused = false;
        bool dev_console_was_open = false;
        bool dev_mod_reload_pending = false;
    };

    static constexpr u64 kDefaultRngSeed = 0xB0F3'0001ULL;
    // The adapter outlives decoded content, media, and the game host.
    DynLib m_adapter;
    CoreServices m_core{};
    CleanRoomServices m_services{};
    SimulationState m_sim;
    PresentationState m_present{};
    OverlayState m_overlays{};
    SessionState m_session{};
};

} // namespace client
