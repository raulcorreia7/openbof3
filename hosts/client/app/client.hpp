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
#include <engine/sim/game_host.hpp>
#include <engine/sim/mod_gui.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include "../media.hpp"
#include "client_services.hpp"
#include "command.hpp"
#include "options.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <vector>

namespace sim {
class DevCommandRegistry;
}

namespace client {

struct HotReloadDispatch {
    bool reload_shaders = false;
    bool reload_mods_and_assets = false;
    bool reload_game_module = false;
    std::vector<core::Str> changed_paths{};

    [[nodiscard]] bool Any() const noexcept { return reload_shaders || reload_mods_and_assets || reload_game_module; }
};

class LiveHotReloadWatcher {
public:
    using WatcherFactory = std::function<std::unique_ptr<io::IFileWatcher>(core::u64)>;

    explicit LiveHotReloadWatcher(core::u64 debounce_ms = platform::kDefaultFileWatcherDebounceMs,
                                  WatcherFactory factory = nullptr)
        : m_debounce_ms(debounce_ms),
          m_factory(factory ? std::move(factory)
                            : WatcherFactory{[](core::u64 ms) { return platform::MakeNativeFileWatcher(ms); }}) {}

    bool WatchShaderDir(core::StrView dir) {
        if (dir.empty()) return false;
        if (!m_shader_watcher) m_shader_watcher = m_factory(m_debounce_ms);
        return m_shader_watcher && m_shader_watcher->WatchDirectory(dir);
    }

    bool WatchModOrAssetPath(core::StrView path, bool is_file = false) {
        if (path.empty()) return false;
        if (!is_file) {
            if (!m_mod_dir_watcher) m_mod_dir_watcher = m_factory(m_debounce_ms);
            return m_mod_dir_watcher && m_mod_dir_watcher->WatchDirectory(path);
        }
        const core::StrView name = WatchParentDirectory(m_mod_file_watcher, path);
        if (name.empty()) return false;
        if (std::ranges::find(m_watched_mod_files, name) == m_watched_mod_files.end()) {
            m_watched_mod_files.emplace_back(name);
        }
        return true;
    }

    bool WatchGameModule(core::StrView module_path) {
        const core::StrView name = WatchParentDirectory(m_game_watcher, module_path);
        if (name.empty()) return false;
        m_game_filename = core::Str{name};
        return true;
    }

    [[nodiscard]] HotReloadDispatch PollEvents() {
        HotReloadDispatch dispatch{};
        if (m_shader_watcher) {
            for (const auto& ev : m_shader_watcher->PollChanges()) {
                dispatch.reload_shaders = true;
                dispatch.changed_paths.push_back(ev.path);
            }
        }
        if (m_mod_dir_watcher) {
            for (const auto& ev : m_mod_dir_watcher->PollChanges()) {
                dispatch.reload_mods_and_assets = true;
                if (IsShaderFilename(ev.path)) dispatch.reload_shaders = true;
                dispatch.changed_paths.push_back(ev.path);
            }
        }
        if (m_mod_file_watcher) {
            for (const auto& ev : m_mod_file_watcher->PollChanges()) {
                const core::StrView base = Basename(ev.path);
                if (std::ranges::find(m_watched_mod_files, base) != m_watched_mod_files.end()) {
                    dispatch.reload_mods_and_assets = true;
                    dispatch.changed_paths.push_back(ev.path);
                }
            }
        }
        if (m_game_watcher && !m_game_filename.empty()) {
            for (const auto& ev : m_game_watcher->PollChanges()) {
                if (Basename(ev.path) == m_game_filename) {
                    dispatch.reload_game_module = true;
                    dispatch.changed_paths.push_back(ev.path);
                }
            }
        }
        return dispatch;
    }

    void Stop() {
        if (m_shader_watcher) m_shader_watcher->Stop();
        if (m_mod_dir_watcher) m_mod_dir_watcher->Stop();
        if (m_mod_file_watcher) m_mod_file_watcher->Stop();
        if (m_game_watcher) m_game_watcher->Stop();
        m_shader_watcher.reset();
        m_mod_dir_watcher.reset();
        m_mod_file_watcher.reset();
        m_game_watcher.reset();
        m_watched_mod_files.clear();
        m_game_filename.clear();
    }

    [[nodiscard]] bool Active() const noexcept {
        return m_shader_watcher != nullptr || m_mod_dir_watcher != nullptr || m_mod_file_watcher != nullptr ||
               m_game_watcher != nullptr;
    }

private:
    // Offset of the filename after the last '/' or '\\'; 0 for a bare filename.
    [[nodiscard]] static core::usize FilenameOffset(core::StrView path) noexcept {
        const core::usize sep = path.find_last_of("/\\");
        return sep == core::StrView::npos ? 0u : sep + 1u;
    }

    [[nodiscard]] static core::StrView Basename(core::StrView path) noexcept {
        return path.substr(FilenameOffset(path));
    }

    // Watches the directory holding `path` ("." for a bare filename, "/" at the root) and returns the
    // filename to match against change events, or an empty view when nothing can be watched.
    [[nodiscard]] core::StrView WatchParentDirectory(std::unique_ptr<io::IFileWatcher>& watcher, core::StrView path) {
        const core::usize name_at = FilenameOffset(path);
        const core::StrView name = path.substr(name_at);
        if (name.empty()) return {};
        core::StrView dir{"."};
        if (name_at == 1u) {
            dir = "/";
        } else if (name_at > 1u) {
            dir = path.substr(0u, name_at - 1u);
        }
        if (!watcher) watcher = m_factory(m_debounce_ms);
        if (!watcher || !watcher->WatchDirectory(dir)) return {};
        return name;
    }

    [[nodiscard]] static bool IsShaderFilename(core::StrView path) noexcept {
        return path.ends_with(".slang") || path.ends_with(".glsl") || path.ends_with(".vert") ||
               path.ends_with(".frag") || path.ends_with(".comp") || path.ends_with(".spv");
    }

    core::u64 m_debounce_ms = platform::kDefaultFileWatcherDebounceMs;
    WatcherFactory m_factory{};
    std::unique_ptr<io::IFileWatcher> m_shader_watcher{};
    std::unique_ptr<io::IFileWatcher> m_mod_dir_watcher{};
    std::unique_ptr<io::IFileWatcher> m_mod_file_watcher{};
    std::unique_ptr<io::IFileWatcher> m_game_watcher{};
    std::vector<core::Str> m_watched_mod_files{};
    core::Str m_game_filename{};
};

[[nodiscard]] io::Vfs StageAndPublishHostMounts(io::AsyncVFS& vfs, const Options& options);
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
    void RecordFrameTime(std::chrono::steady_clock::time_point start) const;
    void CloseTelemetry();
    void OpenPresentation();
    void OpenOverlay();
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
    void ReloadModsAndShaders();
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

    struct SessionState {
        SessionState();
        ~SessionState();

        core::HeapBox<PcmCapture> pcm{};
        core::HeapBox<Telemetry> telemetry{};
        core::cook::StartupAssetCooker cooker{};
        core::cook::CookRunSummary last_cook_summary{};
        bool cooker_initialized = false;
        LiveHotReloadWatcher hot_reload_watcher{};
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
