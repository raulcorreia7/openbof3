#pragma once

#include <engine/client/render/presentation.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <optional>
#include <vector>

#ifndef DEFAULT_GAME_PATH
  #define DEFAULT_GAME_PATH ""
#endif
#ifndef DEFAULT_ADAPTER_PATH
  #define DEFAULT_ADAPTER_PATH ""
#endif

namespace client {

using core::i32;
using core::Str;
using core::StrView;
using core::u32;
using core::UVec2;

struct Options : sim::GameplayCliOptions {
    PresentationFilter filter = PresentationFilter::Nearest;
    DisplayConfig display{};
    Str game = DEFAULT_GAME_PATH;
    Str adapter = DEFAULT_ADAPTER_PATH;
    Str disc, disc_url, vfs_url, profile, config, pcm_out, log_file,
        log_level = "info", movie, font, lang, shader_dir, cook_pack, compare_golden, ui_backend, ui_document,
        watch_game, renderer = "auto", preset, vsync = "adaptive", trace_file, frametime_log, update_dir;
    Str input_script, record_input, mcr_file, load_save, load_snapshot, save_snapshot, digest_log, crash_dir,
        replay_crash_dir, dev_script, dev_report;
    std::vector<Str> packs;
    std::vector<Str> mods;
    std::vector<Str> asset_dirs;
    UVec2 size{1280, 720};
    bool fullscreen = false;
    bool mute_audio = false;
    bool verbose = false;
    bool quiet = false;
    bool offscreen = false;
    bool capture_only = false;
    bool fluid = false;
    bool dev_mode = false;
    bool hot_reload = false;
    bool dev_ipc = false;
    bool editor = false;
    bool gpu_debug = false;
    bool log_level_explicit = false;
    bool standalone = false;
    bool game_explicit = false;
    bool adapter_explicit = false;
    u32 present_hz = 60u;
    std::optional<u32> fast_forward;
    u32 rewind_frames = 0u;
    u32 max_frames = 0u;
    bool help = false;
    bool help_all = false;
    bool version = false;
    sim::EffectiveLaunchPolicy launch_policy{};
};

Options ParseOptions(int argc, char** argv);

} // namespace client
