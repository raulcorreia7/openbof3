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

} // namespace

Options parse_options(int argc, char** argv) {
    Options opts;
    bool end_of_flags = false;
    for (int i = 1; i < argc; ++i) {
        const StrView arg(argv[i]);
        if (!end_of_flags && arg == "--") {
            end_of_flags = true;
            continue;
        }
        if (end_of_flags || arg.empty() || arg.front() != '-') {
            if (!opts.disc.empty()) throw std::invalid_argument("unexpected extra positional argument " + Str(arg));
            opts.disc = arg;
            continue;
        }
        if (arg == "--help" || arg == "-h") {
            opts.help = true;
            return opts;
        }
        if (arg == "--help-all") {
            opts.help_all = true;
            return opts;
        }
        if (arg == "--version" || arg == "-V") {
            opts.version = true;
            return opts;
        }
        if (arg == "--fullscreen") {
            opts.fullscreen = true;
            continue;
        }
        if (arg == "--windowed") {
            opts.fullscreen = false;
            continue;
        }
        if (arg == "--verbose" || arg == "-v") {
            opts.verbose = true;
            opts.quiet = false;
            opts.log_level = "debug";
            continue;
        }
        if (arg == "--quiet" || arg == "-q") {
            opts.quiet = true;
            opts.verbose = false;
            opts.log_level = "error";
            continue;
        }
        if (arg == "--mute-audio") {
            opts.mute_audio = true;
            continue;
        }
        if (arg == "--capture-only") {
            opts.capture_only = true;
            continue;
        }
        if (arg == "--offscreen") {
            opts.offscreen = true;
            continue;
        }
        if (arg == "--standalone") {
            opts.standalone = true;
            continue;
        }
        if (arg == "--fluid") {
            opts.fluid = true;
            if (opts.present_hz == 60u) opts.present_hz = 120u;
            continue;
        }
        if (arg == "--vanilla" || arg == "--deterministic") {
            opts.vanilla = true;
            opts.fluid = false;
            continue;
        }
        if (arg.starts_with("--disc=")) {
            const StrView value = arg.substr(7u);
            if (value.empty()) throw std::invalid_argument("missing value for --disc");
            opts.disc = value;
            continue;
        }
        if (arg.starts_with("--source=")) {
            const StrView value = arg.substr(9u);
            if (value.empty()) throw std::invalid_argument("missing value for --source");
            opts.disc = value;
            continue;
        }
        if (++i == argc) throw std::invalid_argument("missing value for " + Str(arg));
        if (arg == "--fast-forward") {
            const StrView speed(argv[i]);
            if (speed.size() != 1 || speed.front() < '2' || speed.front() > '4')
                throw std::invalid_argument("expected --fast-forward 2, 3 or 4");
            opts.fast_forward = static_cast<u32>(speed.front() - '0');
        } else if (arg == "--present-hz") {
            const long hz = std::strtol(argv[i], nullptr, 10);
            if (hz < 30 || hz > 1000) throw std::invalid_argument("expected --present-hz in [30, 1000]");
            opts.present_hz = static_cast<u32>(hz);
            opts.fluid = opts.present_hz > 60u;
        } else if (arg == "--disc" || arg == "--source") {
            opts.disc = argv[i];
        } else if (arg == "--config") {
            opts.config = argv[i];
            if (opts.profile.empty()) opts.profile = argv[i];
        } else if (arg == "--pcm-out") {
            opts.pcm_out = argv[i];
        } else if (arg == "--log-file") {
            opts.log_file = argv[i];
        } else if (arg == "--log-level") {
            const StrView lvl(argv[i]);
            if (!engine::core::parse_log_level(lvl) && !lvl.contains('=') && !lvl.contains(',') && !lvl.contains(';'))
                throw std::invalid_argument(
                    "invalid --log-level (expected error|warn|info|debug|trace or channel=level)");
            opts.log_level = lvl;
        } else if (arg == "--size") {
            std::istringstream dims{argv[i]};
            char separator = 0;
            if (!(dims >> opts.size.x >> separator >> opts.size.y) || separator != 'x' || !dims.eof() || !opts.size.x ||
                !opts.size.y || static_cast<u64>(opts.size.x) * opts.size.y > std::numeric_limits<u32>::max() / 4) {
                throw std::invalid_argument("expected --size WIDTHxHEIGHT");
            }
        } else if (arg == "--game") {
            if (!*argv[i]) throw std::invalid_argument("missing value for --game");
            opts.game = argv[i];
            opts.game_explicit = true;
        } else if (arg == "--core") {
            opts.core = argv[i];
        } else if (arg == "--adapter") {
            if (!*argv[i]) throw std::invalid_argument("missing value for --adapter");
            opts.adapter = argv[i];
            opts.adapter_explicit = true;
        } else if (arg == "--profile") {
            opts.profile = argv[i];
        } else if (arg == "--mod") {
            if (!*argv[i]) throw std::invalid_argument("missing value for --mod");
            opts.mods.emplace_back(argv[i]);
        } else if (arg == "--movie") {
            opts.movie = argv[i];
        } else if (arg == "--filter") {
            opts.filter = presentation_filter(argv[i]);
        } else if (arg == "--font") {
            opts.font = argv[i];
        } else {
            throw std::invalid_argument("unknown option " + Str(arg));
        }
    }
    const StrView argv0 = argc > 0 && argv[0] ? argv[0] : "";
    if (!opts.game_explicit) opts.game = resolve_default_module_path(DEFAULT_GAME_PATH, argv0);
    if (!opts.adapter_explicit) opts.adapter = resolve_default_module_path(DEFAULT_ADAPTER_PATH, argv0);
    if (opts.standalone) {
        if (!opts.game_explicit || opts.game.empty()) throw std::invalid_argument("--standalone requires --game FILE");
        if (!opts.disc.empty())
            throw std::invalid_argument("--standalone is incompatible with a disc, --disc, or --source");
        if (opts.adapter_explicit) throw std::invalid_argument("--standalone is incompatible with --adapter");
        if (!opts.movie.empty()) throw std::invalid_argument("--standalone is incompatible with --movie");
        if (!opts.core.empty()) throw std::invalid_argument("--standalone is incompatible with --core");
    } else {
        if (opts.disc.empty())
            throw std::invalid_argument(
                "game disc is required: pass [DISC] or --disc PATH (.cue/.bin/.iso/.img or folder; see --help)");
        if (opts.core.empty()) {
            if (opts.game.empty())
                throw std::invalid_argument(
                    "game module is required: pass --game FILE (no default game was configured)");
            if (opts.adapter.empty())
                throw std::invalid_argument(
                    "content adapter is required: pass --adapter FILE (no default content adapter was configured)");
        }
    }
    if (!opts.core.empty() && (!opts.movie.empty() || !opts.mods.empty()))
        throw std::invalid_argument("--core is incompatible with --movie and --mod");
    if (opts.profile.empty()) {
        const char* home = std::getenv("HOME");
        if (!home) throw std::invalid_argument("specify --config or --profile DIRECTORY");
        const fs::path profile_name =
            opts.game_explicit ? path_from_utf8(opts.game).stem() : path_from_utf8(DEFAULT_PROFILE_NAME);
        opts.profile = path_to_utf8(path_from_utf8(home) / ".local/share" / profile_name);
    }
    return opts;
}

} // namespace engine::client::app
