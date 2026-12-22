#pragma once

#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/vfs.hpp>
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

namespace engine::client::app {

using namespace engine::types;
using engine::core::DynLib;
using engine::core::Str;
using engine::core::StrView;
using engine::sim::GameHost;
using engine::sim::HostBridge;
using engine::sim::InputSnapshot;
using engine::sim::SimWorld;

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

    static constexpr u64 kDefaultRngSeed = 0xB0F3'0001ULL;
    // The adapter outlives decoded content and media. The game host releases
    // its callbacks before the world and its registry are destroyed.
    DynLib adapter;
    engine::core::JobSystem jobs{2u};
    engine::vfs::AsyncVfs vfs{jobs};
    engine::core::AssetStore assets{vfs};
    engine::core::RngHub rng{kDefaultRngSeed};
    SimWorld world;
    Media media;
    ModOverlay mod_overlay;
    DevOverlay dev_overlay;
    const Options& options;
    HostBridge& bridge;
    GameHost host;
    SdlWindowPlatform window;
    Renderer renderer;
    Opt<Retro> retro;
    LateLatchInput late_input;
    std::vector<std::unique_ptr<engine::vfs::IFileWatcher>> mod_watchers;
    std::ofstream pcm;
    f64 tick_seconds = FrameSchedule::seconds;
    u64 shares = 0;
    u32 pending_dev_steps = 0;
    bool paused = false;
    bool dev_console_was_open = false;
    bool dev_mod_reload_pending = false;
};

} // namespace engine::client::app
