#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include "../presentation.hpp"

#include <vector>

namespace engine::client::app {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

struct Options {
    PresentationFilter filter = PresentationFilter::Nearest;
    Str game = DEFAULT_GAME_PATH;
    Str adapter = DEFAULT_ADAPTER_PATH;
    Str disc, profile, config, pcm_out, log_file, log_level = "info", movie, font, core, shader_dir;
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
    bool vanilla = false;
    bool dev_mode = false;
    bool log_level_explicit = false;
    bool standalone = false;
    bool game_explicit = false;
    bool adapter_explicit = false;
    u32 present_hz = 60u;
    u32 fast_forward = 3u;
    bool help = false;
    bool help_all = false;
    bool version = false;
};

Options parse_options(int argc, char** argv);

} // namespace engine::client::app
