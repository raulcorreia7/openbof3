#pragma once

#include <engine/client/editor/platform.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/client/render/renderer.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/client/ui/mod_gui_renderer.hpp>
#include <engine/client/ui/ui_assets.hpp>
#include <engine/client/ui/ui_component_registry.hpp>
#include <engine/client/ui/ui_router.hpp>
#include <engine/client/ui/ui_screen_registry.hpp>
#include <engine/client/ui/ui_settings_controller.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/save_share.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/mod_gui.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include "../media.hpp"
#include "client_services.hpp"
#include "command.hpp"
#include "options.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <vector>

namespace hosts {
class ProfileCards;
}

namespace sim {
class DevCommandRegistry;
}

namespace client {

struct LiveCadence;

struct HotReloadDispatch {
    enum class Kind : core::u8 { Shader, Source, Content, Archive, Game };
    bool shaders = false;
    bool content = false;
    bool documents = false;
    bool game = false;
    bool build = false;

    [[nodiscard]] bool Any() const noexcept { return shaders || content || documents || game || build; }

    void Collect(Kind kind, core::StrView path) noexcept {
        constexpr core::StrView shader_extensions[]{".slang", ".glsl", ".vert", ".frag", ".comp", ".spv"};
        constexpr core::StrView sources[]{".c", ".h", ".cpp", ".hpp", ".inl", ".inc", ".cmake"};
        if (path.ends_with(".tmp") || path.ends_with(".swp") || path.ends_with('~')) return;
        const auto matches = [path](core::StrView ext) { return path.ends_with(ext); };
        switch (kind) {
        case Kind::Game:
            game = true;
            break;
        case Kind::Source:
            build |= path.ends_with("CMakeLists.txt") || std::ranges::any_of(sources, matches);
            break;
        case Kind::Archive:
        case Kind::Content:
            if (path.ends_with(".rml") || path.ends_with(".rcss")) {
                documents = true;
                break;
            }
            content = true;
            [[fallthrough]];
        case Kind::Shader:
            shaders |= std::ranges::any_of(shader_extensions, matches);
            break;
        }
    }
};

class LiveHotReloadWatcher {
    using Kind = HotReloadDispatch::Kind;

public:
    [[nodiscard]] bool Watch(core::StrView path, Kind kind,
                             core::u64 debounce_ms = platform::kDefaultFileWatcherDebounceMs) {
        if (path.empty()) return false;
        const bool file = kind == Kind::Game || kind == Kind::Archive;
        const auto slash = path.find_last_of("/\\");
        const auto name = file ? path.substr(slash + 1u) : core::StrView{};
        if (file && name.empty()) return false;
        const auto dir =
            file ? (slash == core::StrView::npos ? "." : path.substr(0u, std::max<core::usize>(1u, slash))) : path;
        auto watcher = platform::MakeNativeFileWatcher(debounce_ms);
        if (!watcher || !watcher->WatchDirectory(dir)) return false;
        m_watches.push_back({std::move(watcher), kind, core::Str{name}});
        return true;
    }

    [[nodiscard]] HotReloadDispatch PollEvents() {
        HotReloadDispatch dispatch{};
        for (auto& watch : m_watches) {
            for (const auto& event : watch.watcher->PollChanges()) {
                if (watch.file.empty() || watch.file == event.path) dispatch.Collect(watch.kind, event.path);
            }
        }
        return dispatch;
    }

    void Stop() { m_watches.clear(); }
    [[nodiscard]] bool Active() const noexcept { return !m_watches.empty(); }

private:
    struct Subscription {
        std::unique_ptr<io::IFileWatcher> watcher;
        Kind kind;
        core::Str file{};
    };

    std::vector<Subscription> m_watches;
};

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
    void OpenHotReloadWatcher();
    void PollLiveHotReload();
    void OpenTelemetry();
    void RecordFrameTime(std::chrono::steady_clock::time_point start);
    void CloseTelemetry();
    void OpenPresentation();
    void OpenOverlay();
    void BindSaveShareUi();
    void LoadSettingsTranslations();
    void SaveMenuChanges();
    void LoadPackOverlayScreens();
    void OpenStreamAndMedia();
    void SyncRendererActiveArea() noexcept;
    void HandleEditorCommand(core::StrView editor_cmd);
    void RegisterDevCommands(sim::DevCommandRegistry& registry);
    void HandleDevCommand(const Command& cmd);
    void OpenPcmCapture(const core::Str& pcm_out, bool has_stream);
    [[nodiscard]] bool IsPcmCaptureOpen() const noexcept;
    void WritePcmCapture(core::Span<const core::i16> samples);
    void FlushPcmCapture();
    void HandleHostCommands(Command& cmd);
    void HandleShortcut(Shortcut action);
    bool PollShortcuts();
    void QuickSnapshot(bool load);
    void Notify(core::Str text, bool error = false);
    void UpdateTools();
    void SyncTools();
    void SyncControlHints() const;
    void HandleConsole();
    void ShowHelp(bool guide);
    void HandleToolAction(core::StrView id);
    void HandleBack(Command& cmd);
    void QuickControls(Shortcut key);
    void SelectStation(Shortcut key);
    void NavigateRadial(core::u32 keys);
    core::Str MetricsText(bool detailed) const;
    void ExecuteConsoleLine();
    void ToggleConsole();
    bool RouteTools(Command& cmd);
    bool WantsCancel() const;
    void SoftReset();
    void Reload(HotReloadDispatch changes);
    void ReloadDocuments();
    [[nodiscard]] core::Expected<void, core::Str> ReloadContent();
    void CheckGameBuild(HotReloadDispatch& changes);
    void ResetFrameAfterRewind();
    void RecordRewindFrame(const sim::InputSnapshot& input);
    void ExtractGameFrame();
    void RenderOverlay(ScopedOverlayDraw& draw, bool interpolated = false);
    void ForwardOverlayInput(sim::InputSnapshot& input);
    void ForwardOverlayPointer();
    void QueueWidgetEvent(const ui::ModWidgetEvent& event);
    void SyncOverlayCommands(core::f32 dt);
    void ApplyPreviewAction(const OverlayAction& action);
    void SetMenuBackend(bool document_ui_enabled);
    bool OpenSettings();
    bool HandleHostUiAction(const OverlayAction& action);
    void ApplySettingsBodyClasses() const;
    void UpdateHaptics(core::f32 dt);
    void RenderModWidgets();
    [[nodiscard]] bool OverlayEnabled() const noexcept;
    [[nodiscard]] DisplayRectPx OverlayRect() const noexcept;
    void PresentFrame(const Command& cmd, bool extract_game, bool take_screenshot, core::cstr error_msg);
    void PresentSingleFrame(const Command& cmd, bool last, bool snapshot, std::chrono::steady_clock::time_point start);
    void RunSingleFrame(Command& cmd, bool last, bool fast, bool snapshot);
    void RunCommandFrames(Command& cmd, bool fast, bool snapshot);
    void ProcessPlaybackStream(bool fast);
    void ApplyResetBindings();
    void HandleRebinding();
    [[nodiscard]] bool Running() const;
    void RunReplay();
    void StepIdle();
    void RunOffscreen();
    void RunWindow();
    void PollLiveInput(LiveCadence& cadence);
    void PresentDecoupledFrame(LiveCadence& cadence);
    bool StepOffscreenCommand(core::Str& line);
    void StepPacedFrame(FrameSchedule& schedule, LiveCadence& cadence, bool interpolate);
    void SyncViewportForFrame() noexcept;
    enum class ProfileAction : core::u8 { Load, Rebind, Reset };
    void SyncInputProfile(ProfileAction action);

    using CoreServices = ClientCoreServices;
    using CleanRoomServices = ClientCleanRoomServices;

    struct SimulationState {
        sim::SimRuntime runtime{};
        const Options& options;
        sim::HostBridge& bridge;
        sim::GameHost host;
        std::shared_ptr<hosts::ProfileCards> cards{};
        LateLatchInput late_input{};
        sim::RewindBuffer rewind;
        core::u64 rewind_tick = 0u;
        sim::studio::DocumentStore studio_doc{};
        sim::studio::PieCoordinator pie{};
        core::Opt<sim::ModSources> mod_sources{};
        core::Opt<sim::PlaybackStream> playback_stream{};

        SimulationState(const Options& opts, CoreServices& core)
            : options(opts), bridge(runtime.Bridge()), host(runtime, &core.jobs, &core.assets, nullptr, &core.rng),
              rewind(sim::RewindConfig{.capacity = opts.rewind_frames}) {}
    };

    struct PresentationState {
        Media media{};
        ClientWindow window{};
        UiFonts interface_fonts{};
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
        core::Opt<settings::ClientSettings> menu_snapshot{};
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

    struct Tools {
        enum class Page : core::u8 { None, Controls, Guide, Console, Workbench, Radial };
        Page page = Page::None;
        bool metrics = false;
        bool profile = false;
        bool inspector = false;
        bool visible = false;
        core::StrView radial = "tools-close";
        core::Str station;
        core::Str line;
        core::Str result;
        core::Str toast;
        bool error = false;
        std::chrono::steady_clock::time_point expires{};
        core::f64 frame_ms = 0.0;
    } m_tools{};

    struct SessionState {
        SessionState();
        ~SessionState();

        core::HeapBox<PcmCapture> pcm{};
        core::HeapBox<Telemetry> telemetry{};
        core::cook::StartupAssetCooker cooker{};
        core::cook::CookRunSummary last_cook_summary{};
        bool cooker_initialized = false;
        LiveHotReloadWatcher hot_reload_watcher{};
        std::future<core::Expected<void, core::Str>> build;
        std::chrono::steady_clock::time_point build_start{};
        bool rebuild_pending = false;
        core::UVec2 window_size{1280u, 720u};
        core::f64 tick_seconds = FrameSchedule::kSeconds;
        core::u64 shares = 0;
        core::u32 quick_slot = 1u;
        bool turbo = false;
        bool back_pending = false;
        bool paused = false;
        core::SaveShareQrAssembler qr_assembler{};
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
