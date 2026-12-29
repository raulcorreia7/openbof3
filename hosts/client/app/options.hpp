#pragma once

#include <engine/client/render/presentation.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>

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

struct Options {
    PresentationFilter filter = PresentationFilter::Nearest;
    DisplayConfig display{};
    Str game = DEFAULT_GAME_PATH;
    Str adapter = DEFAULT_ADAPTER_PATH;
    Str disc, profile, config, pcm_out, log_file,
        log_level = "info", movie, font, shader_dir, cook_pack, compare_golden, ui_backend = "overlay", ui_document,
        precision = "retail", renderer = "auto", preset, difficulty, vsync = "adaptive", trace_file, frametime_log,
        update_dir;
    std::vector<Str> packs;
    std::vector<Str> mods;
    std::vector<Str> providers;
    std::vector<Str> asset_dirs;
    UVec2 size{1280, 720};
    bool fullscreen = false;
    bool mute_audio = false;
    bool verbose = false;
    bool quiet = false;
    bool offscreen = false;
    bool capture_only = false;
    bool fluid = false;
    bool vanilla = false;
    bool auto_battle = false;
    bool no_autosave = false;
    bool diorama = false;
    bool reduced_motion = false;
    bool flash_reduction = false;
    bool dev_mode = false;
    bool editor = false;
    bool gpu_debug = false;
    bool log_level_explicit = false;
    bool standalone = false;
    bool game_explicit = false;
    bool adapter_explicit = false;
    i32 dragon_tier = -1;
    i32 party_limit = -1;
    i32 encounter_rate = -1;
    i32 exp_mult = -1;
    i32 currency_mult = -1;
    u32 present_hz = 60u;
    u32 fast_forward = 3u;
    u32 rewind_frames = 0u;
    bool help = false;
    bool help_all = false;
    bool version = false;
};

Options ParseOptions(int argc, char** argv);

} // namespace client
