#pragma once

#include <engine/base/asset_store.hpp>
#include <engine/base/dynlib.hpp>
#include <engine/base/io/async_vfs.hpp>
#include <engine/base/io/dev_overlay.hpp>
#include <engine/base/jobs.hpp>
#include <engine/base/rng.hpp>
#include <engine/client/feedback_world.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/platform.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include "../dev_overlay.hpp"
#include "../media.hpp"
#include "../mod_overlay.hpp"
#include "../renderer.hpp"
#include "../retro.hpp"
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

    void open();
    void open_game();
    void report(StrView reason) const;
    void screenshot() const;
    void step(Command cmd);
    void tick_game(const InputSnapshot& input, f64 dt, bool fast, bool extract);
    void print_frame() const;
    void close();
    void run();

private:
    void configure_bridge_and_perf();
    void configure_cleanroom_services();
    void open_runtime_module();
    void open_stream_and_media();
    void handle_host_commands(Command& cmd);
    void present_frame_with_overlay(const Command& cmd, bool extract_game, bool take_screenshot, cstr error_msg);
    void present_single_frame(const Command& cmd, bool last, bool snapshot,
                              std::chrono::steady_clock::time_point start);
    void run_single_frame(Command& cmd, bool last, bool fast, bool snapshot);
    void run_command_frames(Command& cmd, bool fast, bool snapshot);
    void process_playback_stream(bool fast);
    void apply_reset_bindings();
    void handle_rebinding();
    void poll_live_input(bool mod_live_reload, u32& suppressed);
    void present_decoupled_frame(FixedTimestepClock& fixed_clock, f64 elapsed);
    bool step_offscreen_command(Str& line);
    void step_paced_frame(FrameSchedule& schedule, FrameSchedule& present_schedule, FixedTimestepClock& fixed_clock,
                          bool decoupled_present, f64& elapsed_out);
    void draw_overlays();
    void reclaim_overlays() noexcept;
    void handle_dev_command(Command& cmd);
    void sync_dev_console_input();
    void reset_input_bindings();
    void load_input_bindings();
    void save_input_bindings();

    struct CoreServices {
        core::JobSystem jobs{2u};
        io::AsyncVFS vfs{jobs};
        core::AssetSystem assets{vfs};
        core::RNGHub rng{kDefaultRngSeed};
        io::vfs dev_vfs{};
        io::DevOverlay vfs_dev_overlay{};
    };

    struct CleanRoomServices {
        VisualRegistry visuals{};
        FeedbackWorld feedback{};
        NotificationCenter notifications{};
        std::shared_ptr<NativeOverlayBackend> overlay_ui{};
        std::shared_ptr<RmlUiBackend> rml_ui{};
        std::shared_ptr<IUIBackend> ui_backend{};
    };

    struct SimulationState {
        SimWorld world{};
        const Options& options;
        HostBridge& bridge;
        GameHost host;
        LateLatchInput late_input{};

        SimulationState(const Options& opts, CoreServices& core)
            : options(opts), bridge(world.registry().ctx().emplace<HostBridge>()),
              host(world, &core.jobs, &core.assets, nullptr, &core.rng) {}
    };

    struct PresentationState {
        Media media{};
        SDLWindowPlatform window{};
        Renderer renderer{};
        Opt<Retro> retro{};
    };

    struct OverlayState {
        ModOverlay mod_overlay{};
        DevOverlay dev_overlay{};
        std::vector<std::unique_ptr<io::IFileWatcher>> mod_watchers{};
    };

    struct SessionState {
        std::ofstream pcm{};
        f64 tick_seconds = FrameSchedule::seconds;
        u64 shares = 0;
        u32 pending_dev_steps = 0;
        bool paused = false;
        bool dev_console_was_open = false;
        bool dev_mod_reload_pending = false;
    };

    static constexpr u64 kDefaultRngSeed = 0xB0F3'0001ULL;
    // The adapter outlives decoded content, media, and the game host.
    DynLib adapter;
    CoreServices core_{};
    CleanRoomServices services_{};
    SimulationState sim_;
    PresentationState present_{};
    OverlayState overlays_{};
    SessionState session_{};
};

} // namespace client
