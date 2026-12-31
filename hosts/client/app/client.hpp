#pragma once

#include <engine/client/editor/platform.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/client/render/renderer.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/client/ui/mod_gui_renderer.hpp>
#include <engine/client/ui/ui_component_registry.hpp>
#include <engine/client/ui/ui_router.hpp>
#include <engine/client/ui/ui_screen_registry.hpp>
#include <engine/client/ui/ui_settings_controller.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/mod_gui.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include "../media.hpp"
#include "client_services.hpp"
#include "command.hpp"
#include "options.hpp"

#include <chrono>

namespace client {

void StageAndPublishHostMounts(io::AsyncVFS& vfs, const Options& options);
void RunClientStartupAssetCook(io::AsyncVFS& vfs, core::cook::StartupAssetCooker& cooker, const Options& options,
                               core::cook::CookRunSummary& out_summary);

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
    [[nodiscard]] core::u32 ActiveReplacedUiScreensMask() const noexcept;
    [[nodiscard]] std::vector<OverlayAction> DrainOverlayActions();
    void ProjectModGuiTree(const sim::ModGuiTree& tree);
    void PrintFrame() const;
    void Close();
    void Run();

private:
    void ConfigureBridgeAndPerf();
    void OpenRuntimeModule();
    void OpenTelemetry();
    void RecordFrameTime(std::chrono::steady_clock::time_point start) const;
    void CloseTelemetry();
    void OpenOverlay();
    void LoadPackOverlayScreens();
    void OpenStreamAndMedia();
    void SyncRendererActiveArea() noexcept;
    void HandleEditorCommand(core::StrView editor_cmd);
    void HandleDevCommand(const Command& cmd);
    void OpenPcmCapture(const core::Str& pcm_out, bool has_stream);
    [[nodiscard]] bool IsPcmCaptureOpen() const noexcept;
    void WritePcmCapture(core::Span<const core::i16> samples);
    void FlushPcmCapture();
    void HandleHostCommands(Command& cmd);
    void RenderOverlay(bool interpolated = false);
    void ForwardOverlayInput(sim::InputSnapshot& input);
    void ForwardOverlayPointer();
    void QueueWidgetEvent(const ui::ModWidgetEvent& event);
    void SyncOverlayCommands(core::f32 dt);
    void ApplyPreviewAction(const OverlayAction& action);
    bool HandleHostUiAction(const OverlayAction& action);
    void ApplySettingsBodyClasses();
    void UpdateHaptics(core::f32 dt);
    void RenderModWidgets();
    [[nodiscard]] bool OverlayEnabled() const noexcept;
    void PresentFrame(const Command& cmd, bool extract_game, bool take_screenshot, core::cstr error_msg);
    void PresentSingleFrame(const Command& cmd, bool last, bool snapshot, std::chrono::steady_clock::time_point start);
    void RunSingleFrame(Command& cmd, bool last, bool fast, bool snapshot);
    void RunCommandFrames(Command& cmd, bool fast, bool snapshot);
    void ProcessPlaybackStream(bool fast);
    void ApplyResetBindings();
    void HandleRebinding();
    void PollLiveInput(core::u32& suppressed);
    void PresentDecoupledFrame(FixedTimestepClock& fixed_clock, core::f64 elapsed);
    bool StepOffscreenCommand(core::Str& line);
    void StepPacedFrame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                        bool decoupled_present, core::f64& elapsed_out);
    void SyncViewportForFrame() noexcept;
    void ResetInputBindings();
    void LoadInputBindings();
    void SaveInputBindings();

    using CoreServices = ClientCoreServices;
    using CleanRoomServices = ClientCleanRoomServices;

    struct SimulationState {
        sim::SimRuntime runtime{};
        const Options& options;
        sim::HostBridge& bridge;
        sim::GameHost host;
        LateLatchInput late_input{};
        sim::RewindBuffer rewind;
        core::u64 rewind_tick = 0u;
        sim::studio::DocumentStore studio_doc{};
        sim::studio::PieCoordinator pie{};
        core::Opt<sim::InputDefaults> input_defaults{};
        core::Opt<sim::ModSources> mod_sources{};
        core::Opt<sim::PlaybackStream> playback_stream{};

        SimulationState(const Options& opts, CoreServices& core)
            : options(opts), bridge(runtime.Bridge()), host(runtime, &core.jobs, &core.assets, nullptr, &core.rng),
              rewind(sim::RewindConfig{.capacity = opts.rewind_frames}) {}
    };

    struct PresentationState {
        Media media{};
        ClientWindow window{};
        Renderer renderer{};
        std::unique_ptr<IOverlayHost> overlay_host{};
        OverlayFrameOutput overlay_frame{};
        core::UVec2 overlay_viewport{0u, 0u};
        ui::ResolutionSpaces spaces{};
        ui::ScreenRegistry screen_registry{};
        ui::ComponentRegistry component_registry{};
        ui::UiRouter ui_router{};
        ui::UiSettingsController settings_ui{};
        settings::ClientSettings settings{};
        settings::DisplayPreviewSession preview{};
        ui::StudioPreviewCompare compare{};
        HapticFeedbackMixer haptics{};
        ui::OverlayStack overlays{};
        ui::NotificationQueue notifications{};
        ui::ModGuiRenderer mod_gui{};
        std::vector<core::u64> widget_nodes{};
        std::vector<ui::ModWidgetNode> widgets{};
        std::vector<OverlayAction> widget_actions{};
        std::vector<OverlayAction> pending_actions{};
        bool document_ui_enabled = false;
        bool settings_open = false;
        core::u8 last_glyph_family = 0xFFu;
        bool pointer_down = false;
        bool mod_pointer = false;
        core::u32 pointer_edges = 0u;
        core::Vec2 pointer_position{-1.0f, -1.0f};
    };

    struct PcmCapture;
    struct Telemetry;

    struct SessionState {
        SessionState();
        ~SessionState();

        core::HeapBox<PcmCapture> pcm{};
        core::HeapBox<Telemetry> telemetry{};
        core::cook::StartupAssetCooker cooker{};
        core::cook::CookRunSummary last_cook_summary{};
        bool cooker_initialized = false;
        core::UVec2 window_size{1280u, 720u};
        core::f64 tick_seconds = FrameSchedule::kSeconds;
        core::u64 shares = 0;
        bool paused = false;
    };

    // Declaration order guarantees reverse-order teardown:
    // game host / sim world and services destroy BEFORE PresentationState (renderer/media/window)
    // and BEFORE the pinned adapter library handle.
    std::shared_ptr<platform::os::DynLib> m_adapter = std::make_shared<platform::os::DynLib>();
    PresentationState m_present{};
    CoreServices m_core{};
    CleanRoomServices m_services{};
    SimulationState m_sim;
    SessionState m_session{};
};

} // namespace client
