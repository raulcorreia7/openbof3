#include "options.hpp"

#include <engine/client/platform.hpp>
#include <engine/core/log.hpp>
#include <foundation/paths/utf8.hpp>

#include <cstdlib>
#include <filesystem>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace engine::client::app {

namespace {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;
namespace fs = std::filesystem;

PresentationFilter presentation_filter(StrView name) {
    if (name == "nearest") return PresentationFilter::Nearest;
    if (name == "linear") return PresentationFilter::Linear;
    if (name == "sharp") return PresentationFilter::Sharp;
    if (name == "cubic") return PresentationFilter::Cubic;
    if (name == "crt") return PresentationFilter::Crt;
    if (name == "scale2x") return PresentationFilter::Scale2x;
    throw std::invalid_argument("expected --filter nearest, linear, sharp, cubic, crt or scale2x");
}

bool try_parse_info_flag(StrView arg, Options& opts) noexcept {
    if (arg == "--help" || arg == "-h") {
        opts.help = true;
        return true;
    }
    if (arg == "--help-all") {
        opts.help_all = true;
        return true;
    }
    if (arg == "--version" || arg == "-V") {
        opts.version = true;
        return true;
    }
    return false;
}

bool try_parse_mode_flag(StrView arg, Options& opts) {
    if (arg == "--mute-audio") {
        opts.mute_audio = true;
    } else if (arg == "--capture-only") {
        opts.capture_only = true;
    } else if (arg == "--offscreen") {
        opts.offscreen = true;
    } else if (arg == "--standalone") {
        opts.standalone = true;
    } else if (arg == "--fluid") {
        opts.fluid = true;
        if (opts.present_hz == 60u) opts.present_hz = 120u;
    } else if (arg == "--vanilla" || arg == "--deterministic") {
        opts.vanilla = true;
        opts.fluid = false;
    } else {
        return false;
    }
    return true;
}

bool try_parse_toggle_flag(StrView arg, Options& opts) {
    if (arg == "--fullscreen") {
        opts.fullscreen = true;
    } else if (arg == "--windowed") {
        opts.fullscreen = false;
    } else if (arg == "--verbose" || arg == "-v") {
        opts.verbose = true;
        opts.quiet = false;
        opts.log_level = "debug";
        opts.log_level_explicit = true;
    } else if (arg == "--quiet" || arg == "-q") {
        opts.quiet = true;
        opts.verbose = false;
        opts.log_level = "error";
        opts.log_level_explicit = true;
    } else if (arg == "--dev-mode") {
        opts.dev_mode = true;
    } else {
        return try_parse_mode_flag(arg, opts);
    }
    return true;
}

bool try_parse_inline_source(StrView arg, Options& opts) {
    if (arg.starts_with("--disc=")) {
        const StrView value = arg.substr(7u);
        if (value.empty()) throw std::invalid_argument("missing value for --disc");
        opts.disc = value;
        return true;
    }
    if (arg.starts_with("--source=")) {
        const StrView value = arg.substr(9u);
        if (value.empty()) throw std::invalid_argument("missing value for --source");
        opts.disc = value;
        return true;
    }
    return false;
}

u32 parse_fast_forward(StrView speed) {
    if (speed.size() != 1 || speed.front() < '2' || speed.front() > '4')
        throw std::invalid_argument("expected --fast-forward 2, 3 or 4");
    return static_cast<u32>(speed.front() - '0');
}

u32 parse_present_hz(const char* value, bool& fluid) {
    const long hz = std::strtol(value, nullptr, 10);
    if (hz < 30 || hz > 1000) throw std::invalid_argument("expected --present-hz in [30, 1000]");
    fluid = hz > 60;
    return static_cast<u32>(hz);
}

Str validate_log_level(StrView lvl) {
    if (!engine::core::parse_log_level(lvl) && !lvl.contains('=') && !lvl.contains(',') && !lvl.contains(';'))
        throw std::invalid_argument("invalid --log-level (expected error|warn|info|debug|trace or channel=level)");
    return Str(lvl);
}

UVec2 parse_size(const char* value) {
    UVec2 size{};
    std::istringstream dims{value};
    char separator = 0;
    if (!(dims >> size.x >> separator >> size.y) || separator != 'x' || !dims.eof() || !size.x || !size.y ||
        static_cast<u64>(size.x) * size.y > std::numeric_limits<u32>::max() / 4) {
        throw std::invalid_argument("expected --size WIDTHxHEIGHT");
    }
    return size;
}

Str require_non_empty(const char* value, StrView flag) {
    if (!value || !*value) throw std::invalid_argument("missing value for " + Str(flag));
    return {value};
}

void apply_numeric_or_log_option(StrView arg, const char* value, Options& opts, bool& handled) {
    handled = true;
    if (arg == "--fast-forward") {
        opts.fast_forward = parse_fast_forward(value);
    } else if (arg == "--present-hz") {
        opts.present_hz = parse_present_hz(value, opts.fluid);
    } else if (arg == "--size") {
        opts.size = parse_size(value);
    } else if (arg == "--log-level") {
        opts.log_level = validate_log_level(value);
        opts.log_level_explicit = true;
    } else if (arg == "--filter") {
        opts.filter = presentation_filter(value);
    } else {
        handled = false;
    }
}

bool try_apply_extra_path_option(StrView arg, const char* value, Options& opts) {
    if (arg == "--profile") {
        opts.profile = value;
    } else if (arg == "--mod") {
        opts.mods.push_back(require_non_empty(value, arg));
    } else if (arg == "--shader-dir") {
        opts.shader_dir = require_non_empty(value, arg);
    } else if (arg == "--asset-dir") {
        opts.asset_dirs.push_back(require_non_empty(value, arg));
    } else if (arg == "--movie") {
        opts.movie = value;
    } else if (arg == "--font") {
        opts.font = value;
    } else {
        return false;
    }
    return true;
}

void apply_path_option(StrView arg, const char* value, Options& opts) {
    if (arg == "--disc" || arg == "--source") {
        opts.disc = value;
    } else if (arg == "--config") {
        opts.config = value;
        if (opts.profile.empty()) opts.profile = value;
    } else if (arg == "--pcm-out") {
        opts.pcm_out = value;
    } else if (arg == "--log-file") {
        opts.log_file = value;
    } else if (arg == "--game") {
        opts.game = require_non_empty(value, arg);
        opts.game_explicit = true;
    } else if (arg == "--core") {
        opts.core = value;
    } else if (arg == "--adapter") {
        opts.adapter = require_non_empty(value, arg);
        opts.adapter_explicit = true;
    } else if (!try_apply_extra_path_option(arg, value, opts)) {
        throw std::invalid_argument("unknown option " + Str(arg));
    }
}

void validate_standalone_options(const Options& opts) {
    if (!opts.game_explicit || opts.game.empty()) throw std::invalid_argument("--standalone requires --game FILE");
    if (!opts.disc.empty())
        throw std::invalid_argument("--standalone is incompatible with a disc, --disc, or --source");
    if (opts.adapter_explicit) throw std::invalid_argument("--standalone is incompatible with --adapter");
    if (!opts.movie.empty()) throw std::invalid_argument("--standalone is incompatible with --movie");
    if (!opts.core.empty()) throw std::invalid_argument("--standalone is incompatible with --core");
}

void validate_disc_options(const Options& opts) {
    if (opts.disc.empty())
        throw std::invalid_argument(
            "game disc is required: pass [DISC] or --disc PATH (.cue/.bin/.iso/.img or folder; see --help)");
    if (!opts.core.empty()) return;
    if (opts.game.empty())
        throw std::invalid_argument("game module is required: pass --game FILE (no default game was configured)");
    if (opts.adapter.empty())
        throw std::invalid_argument(
            "content adapter is required: pass --adapter FILE (no default content adapter was configured)");
}

void resolve_default_profile(Options& opts) {
    if (!opts.profile.empty()) return;
    const char* home = std::getenv("HOME");
    if (!home) throw std::invalid_argument("specify --config or --profile DIRECTORY");
    const fs::path profile_name =
        opts.game_explicit ? path_from_utf8(opts.game).stem() : path_from_utf8(DEFAULT_PROFILE_NAME);
    opts.profile = path_to_utf8(path_from_utf8(home) / ".local/share" / profile_name);
}

bool parse_cli_arg(int& i, int argc, char** argv, bool& end_of_flags, Options& opts) {
    const StrView arg(argv[i]);
    if (!end_of_flags && arg == "--") {
        end_of_flags = true;
        return false;
    }
    if (end_of_flags || arg.empty() || arg.front() != '-') {
        if (!opts.disc.empty()) throw std::invalid_argument("unexpected extra positional argument " + Str(arg));
        opts.disc = arg;
        return false;
    }
    if (try_parse_info_flag(arg, opts)) return true;
    if (try_parse_toggle_flag(arg, opts) || try_parse_inline_source(arg, opts)) return false;
    if (++i == argc) throw std::invalid_argument("missing value for " + Str(arg));
    bool handled = false;
    apply_numeric_or_log_option(arg, argv[i], opts, handled);
    if (!handled) apply_path_option(arg, argv[i], opts);
    return false;
}

void finalize_options(Options& opts, StrView argv0) {
    if (!opts.game_explicit) opts.game = resolve_default_module_path(DEFAULT_GAME_PATH, argv0);
    if (!opts.adapter_explicit) opts.adapter = resolve_default_module_path(DEFAULT_ADAPTER_PATH, argv0);
    if (opts.standalone) {
        validate_standalone_options(opts);
    } else {
        validate_disc_options(opts);
    }
    if (opts.dev_mode && opts.vanilla) {
        throw std::invalid_argument("--dev-mode is incompatible with --vanilla");
    }
    if (opts.dev_mode && !opts.log_level_explicit) {
        opts.log_level = "debug";
    }
    if (!opts.core.empty() && (!opts.movie.empty() || !opts.mods.empty()))
        throw std::invalid_argument("--core is incompatible with --movie and --mod");
    resolve_default_profile(opts);
}

} // namespace

Options parse_options(int argc, char** argv) {
    Options opts;
    bool end_of_flags = false;
    for (int i = 1; i < argc; ++i) {
        if (parse_cli_arg(i, argc, argv, end_of_flags, opts)) return opts;
    }
    const StrView argv0 = argc > 0 && argv[0] ? argv[0] : "";
    finalize_options(opts, argv0);
    return opts;
}

} // namespace engine::client::app
