#include "options.hpp"

#include <engine/client/platform.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/utf8.hpp>

#include <cstdlib>
#include <filesystem>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace client {

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;
namespace fs = std::filesystem;

PresentationFilter PresentationFilter(StrView name) {
    if (name == "nearest") return PresentationFilter::Nearest;
    if (name == "linear") return PresentationFilter::Linear;
    if (name == "sharp") return PresentationFilter::Sharp;
    if (name == "cubic") return PresentationFilter::Cubic;
    if (name == "crt") return PresentationFilter::Crt;
    if (name == "scale2x") return PresentationFilter::Scale2x;
    throw std::invalid_argument("expected --filter nearest, linear, sharp, cubic, crt or scale2x");
}

DisplayAspectMode ParseAspectMode(StrView name) {
    if (name == "auto") return DisplayAspectMode::Auto;
    if (name == "4:3" || name == "classic") return DisplayAspectMode::Classic4x3;
    if (name == "16:10") return DisplayAspectMode::Wide16x10;
    if (name == "16:9") return DisplayAspectMode::Wide16x9;
    if (name == "21:9") return DisplayAspectMode::Ultrawide21x9;
    if (name == "32:9") return DisplayAspectMode::SuperWide32x9;
    throw std::invalid_argument("expected --aspect auto, 4:3, 16:10, 16:9, 21:9 or 32:9");
}

DisplayAspectMode ParseWidescreenMode(StrView name) {
    if (name == "on" || name == "true" || name == "1") return DisplayAspectMode::Wide16x9;
    if (name == "off" || name == "false" || name == "0") return DisplayAspectMode::Classic4x3;
    return ParseAspectMode(name);
}

DisplayScaleMode ParseScaleMode(StrView name) {
    if (name == "fit") return DisplayScaleMode::Fit;
    if (name == "integer") return DisplayScaleMode::Integer;
    if (name == "fill") return DisplayScaleMode::Fill;
    throw std::invalid_argument("expected --scale fit, integer or fill");
}

bool TryParseInfoFlag(StrView arg, Options& opts) noexcept {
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

bool TryParseModeFlag(StrView arg, Options& opts) {
    if (arg == "--mute-audio" || arg == "--mute") {
        opts.mute_audio = true;
    } else if (arg == "--gpu-debug") {
        opts.gpu_debug = true;
    } else if (arg == "--capture-only") {
        opts.capture_only = true;
    } else if (arg == "--offscreen") {
        opts.offscreen = true;
    } else if (arg == "--standalone") {
        opts.standalone = true;
    } else if (arg == "--fluid") {
        constexpr u32 kBasePresentHz = 60u;
        constexpr u32 kFluidPresentHz = 120u;
        opts.fluid = true;
        if (opts.present_hz == kBasePresentHz) opts.present_hz = kFluidPresentHz;
    } else if (arg == "--vanilla" || arg == "--deterministic") {
        opts.vanilla = true;
        opts.fluid = false;
    } else if (arg == "--auto-battle") {
        opts.auto_battle = true;
    } else if (arg == "--no-autosave") {
        opts.no_autosave = true;
    } else if (arg == "--diorama") {
        opts.diorama = true;
    } else if (arg == "--reduced-motion") {
        opts.reduced_motion = true;
    } else if (arg == "--flash-reduction") {
        opts.flash_reduction = true;
    } else {
        return false;
    }
    return true;
}

bool TryParseToggleFlag(StrView arg, Options& opts) {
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
    } else if (arg == "--editor") {
        opts.editor = true;
        opts.dev_mode = true;
    } else {
        return TryParseModeFlag(arg, opts);
    }
    return true;
}

bool TryParseInlineSource(StrView arg, Options& opts) {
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

u32 ParseFastForward(StrView speed) {
    if (speed.size() != 1 || speed.front() < '2' || speed.front() > '4')
        throw std::invalid_argument("expected --fast-forward 2, 3 or 4");
    return static_cast<u32>(speed.front() - '0');
}

u32 ParsePresentHz(const char* value, bool& fluid) {
    constexpr long kMinPresentHz = 30;
    constexpr long kMaxPresentHz = 1000;
    constexpr long kBasePresentHz = 60;
    const long hz = std::strtol(value, nullptr, 10);
    if (hz < kMinPresentHz || hz > kMaxPresentHz) throw std::invalid_argument("expected --present-hz in [30, 1000]");
    fluid = hz > kBasePresentHz;
    return static_cast<u32>(hz);
}

u32 ParseRewindFrames(const char* value) {
    constexpr long kMaxRewindFrames = 3600;
    if (value == nullptr || *value == '\0') {
        throw std::invalid_argument("expected --rewind-frames in [0, 3600]");
    }
    char* end = nullptr;
    const long frames = std::strtol(value, &end, 10);
    if (end == value || (end != nullptr && *end != '\0') || frames < 0 || frames > kMaxRewindFrames) {
        throw std::invalid_argument("expected --rewind-frames in [0, 3600]");
    }
    return static_cast<u32>(frames);
}

i32 ParseIntRange(const char* value, long min_val, long max_val, const char* err_msg) {
    if (value == nullptr || *value == '\0') throw std::invalid_argument(err_msg);
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value || (end != nullptr && *end != '\0') || parsed < min_val || parsed > max_val) {
        throw std::invalid_argument(err_msg);
    }
    return static_cast<i32>(parsed);
}

i32 ParseDragonTier(const char* value) {
    constexpr long kMaxDragonTier = 20;
    return ParseIntRange(value, 0, kMaxDragonTier, "expected --dragon-tier in [0, 20]");
}

Str ValidateLogLevel(StrView lvl) {
    if (!core::ParseLogLevel(lvl) && !lvl.contains('=') && !lvl.contains(',') && !lvl.contains(';'))
        throw std::invalid_argument("invalid --log-level (expected error|warn|info|debug|trace or channel=level)");
    return Str(lvl);
}

UVec2 ParseSize(const char* value) {
    constexpr u32 kRgbaBytesPerPixel = 4u;
    UVec2 size{};
    std::istringstream dims{value};
    char separator = 0;
    if (!(dims >> size.x >> separator >> size.y) || separator != 'x' || !dims.eof() || !size.x || !size.y ||
        static_cast<u64>(size.x) * size.y > std::numeric_limits<u32>::max() / kRgbaBytesPerPixel) {
        throw std::invalid_argument("expected --size WIDTHxHEIGHT");
    }
    return size;
}

Str RequireNonEmpty(const char* value, StrView flag) {
    if (!value || !*value) throw std::invalid_argument("missing value for " + Str(flag));
    return {value};
}

InternalResolution ParseInternalRes(const char* value) {
    const StrView text = value ? StrView{value} : StrView{};
    if (text == "native" || text == "auto") return InternalResolution{};
    if (text.size() == 1u && text[0] >= '1' && text[0] <= '8') {
        return InternalResolution{static_cast<u32>(text[0] - '0'), 0u, 0u};
    }
    if (text.size() == 2u && text[1] == 'x' && text[0] >= '1' && text[0] <= '8') {
        return InternalResolution{static_cast<u32>(text[0] - '0'), 0u, 0u};
    }
    const UVec2 custom = ParseSize(value);
    return InternalResolution{0u, custom.x, custom.y};
}

bool TryApplyDisplayOption(StrView arg, const char* value, Options& opts) {
    if (arg == "--aspect") {
        opts.display.aspect_mode = ParseAspectMode(value);
        return true;
    }
    if (arg == "--widescreen") {
        opts.display.aspect_mode = ParseWidescreenMode(RequireNonEmpty(value, arg));
        return true;
    }
    if (arg == "--scale") {
        opts.display.scale_mode = ParseScaleMode(value);
        return true;
    }
    if (arg == "--internal-res") {
        opts.display.internal_res = ParseInternalRes(value);
        return true;
    }
    return false;
}

void ApplyNumericOrLogOption(StrView arg, const char* value, Options& opts, bool& handled) {
    handled = true;
    if (TryApplyDisplayOption(arg, value, opts)) {
        return;
    }
    if (arg == "--fast-forward") {
        opts.fast_forward = ParseFastForward(value);
    } else if (arg == "--present-hz" || arg == "--fps") {
        opts.present_hz = ParsePresentHz(value, opts.fluid);
    } else if (arg == "--dragon-tier") {
        opts.dragon_tier = ParseDragonTier(value);
    } else if (arg == "--party-limit") {
        constexpr long kMaxPartyLimit = 32;
        opts.party_limit = ParseIntRange(value, 0, kMaxPartyLimit, "expected --party-limit in [0, 32]");
    } else if (arg == "--encounter-rate") {
        constexpr long kMaxEncounterRate = 400;
        opts.encounter_rate = ParseIntRange(value, 0, kMaxEncounterRate, "expected --encounter-rate in [0, 400]");
    } else if (arg == "--exp-mult") {
        constexpr long kMinMult = 25;
        constexpr long kMaxMult = 1000;
        opts.exp_mult = ParseIntRange(value, kMinMult, kMaxMult, "expected --exp-mult in [25, 1000]");
    } else if (arg == "--currency-mult") {
        constexpr long kMinMult = 25;
        constexpr long kMaxMult = 1000;
        opts.currency_mult = ParseIntRange(value, kMinMult, kMaxMult, "expected --currency-mult in [25, 1000]");
    } else if (arg == "--rewind-frames") {
        opts.rewind_frames = ParseRewindFrames(value);
    } else if (arg == "--size") {
        opts.size = ParseSize(value);
    } else if (arg == "--log-level") {
        opts.log_level = ValidateLogLevel(value);
        opts.log_level_explicit = true;
    } else if (arg == "--filter") {
        opts.filter = PresentationFilter(value);
    } else {
        handled = false;
    }
}

bool TryApplyGameplayEnumOption(StrView arg, const char* value, Options& opts) {
    if (arg == "--renderer") {
        const Str val = RequireNonEmpty(value, arg);
        if (val != "auto" && val != "vulkan" && val != "metal" && val != "d3d12" && val != "software") {
            throw std::invalid_argument("expected --renderer auto, vulkan, metal, d3d12 or software");
        }
        opts.renderer = val;
        return true;
    }
    if (arg == "--preset") {
        const Str val = RequireNonEmpty(value, arg);
        if (val != "classic" && val != "balanced" && val != "hd2d" && val != "handheld" && val != "diorama") {
            throw std::invalid_argument("expected --preset classic, balanced, hd2d, diorama or handheld");
        }
        opts.preset = val;
        return true;
    }
    if (arg == "--difficulty") {
        const Str val = RequireNonEmpty(value, arg);
        if (val != "off" && val != "classic" && val != "balanced" && val != "dynamic" && val != "challenge" &&
            val != "overdrive") {
            throw std::invalid_argument(
                "expected --difficulty off, classic, balanced, dynamic, challenge or overdrive");
        }
        opts.difficulty = val;
        return true;
    }
    if (arg == "--vsync") {
        const Str val = RequireNonEmpty(value, arg);
        if (val != "adaptive" && val != "on" && val != "off") {
            throw std::invalid_argument("expected --vsync adaptive, on or off");
        }
        opts.vsync = val;
        return true;
    }
    return false;
}

bool TryApplyEnumOption(StrView arg, const char* value, Options& opts) {
    if (TryApplyGameplayEnumOption(arg, value, opts)) return true;
    if (arg == "--ui-backend") {
        const Str val = RequireNonEmpty(value, arg);
        if (val != "overlay" && val != "rml") {
            throw std::invalid_argument("expected --ui-backend overlay or rml");
        }
        opts.ui_backend = val;
        return true;
    }
    if (arg == "--precision") {
        const Str val = RequireNonEmpty(value, arg);
        if (val != "retail" && val != "modern") {
            throw std::invalid_argument("expected --precision retail or modern");
        }
        opts.precision = val;
        return true;
    }
    return false;
}

bool TryApplyDevPathOption(StrView arg, const char* value, Options& opts) {
    if (arg == "--shader-dir") {
        opts.shader_dir = RequireNonEmpty(value, arg);
    } else if (arg == "--asset-dir") {
        opts.asset_dirs.push_back(RequireNonEmpty(value, arg));
    } else if (arg == "--trace-file") {
        opts.trace_file = RequireNonEmpty(value, arg);
    } else if (arg == "--frametime-log") {
        opts.frametime_log = RequireNonEmpty(value, arg);
    } else if (arg == "--update-dir") {
        opts.update_dir = RequireNonEmpty(value, arg);
    } else if (arg == "--movie") {
        opts.movie = value;
    } else if (arg == "--font") {
        opts.font = value;
    } else if (arg == "--ui-rml") {
        opts.ui_rml = RequireNonEmpty(value, arg);
    } else {
        return false;
    }
    return true;
}

bool TryApplyExtraPathOption(StrView arg, const char* value, Options& opts) {
    if (TryApplyEnumOption(arg, value, opts)) return true;
    if (arg == "--profile" || arg == "--save-dir") {
        opts.profile = RequireNonEmpty(value, arg);
    } else if (arg == "--pack") {
        opts.packs.push_back(RequireNonEmpty(value, arg));
    } else if (arg == "--cook-pack") {
        opts.cook_pack = RequireNonEmpty(value, arg);
    } else if (arg == "--compare-golden") {
        opts.compare_golden = RequireNonEmpty(value, arg);
    } else if (arg == "--mod") {
        opts.mods.push_back(RequireNonEmpty(value, arg));
    } else if (arg == "--provider") {
        const Str spec = RequireNonEmpty(value, arg);
        const usize eq = spec.find('=');
        if (eq == Str::npos || eq == 0u || eq + 1u >= spec.size()) {
            throw std::invalid_argument("expected --provider LIB=SOURCE");
        }
        opts.providers.push_back(spec);
    } else {
        return TryApplyDevPathOption(arg, value, opts);
    }
    return true;
}

void ApplyPathOption(StrView arg, const char* value, Options& opts) {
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
        opts.game = RequireNonEmpty(value, arg);
        opts.game_explicit = true;
    } else if (arg == "--adapter") {
        opts.adapter = RequireNonEmpty(value, arg);
        opts.adapter_explicit = true;
    } else if (!TryApplyExtraPathOption(arg, value, opts)) {
        throw std::invalid_argument("unknown option " + Str(arg));
    }
}

void ValidateStandaloneOptions(const Options& opts) {
    if (!opts.game_explicit || opts.game.empty()) throw std::invalid_argument("--standalone requires --game FILE");
    if (!opts.disc.empty())
        throw std::invalid_argument("--standalone is incompatible with a disc, --disc, or --source");
    if (opts.adapter_explicit) throw std::invalid_argument("--standalone is incompatible with --adapter");
    if (!opts.movie.empty()) throw std::invalid_argument("--standalone is incompatible with --movie");
}

void ValidateDiscOptions(const Options& opts) {
    if (opts.disc.empty())
        throw std::invalid_argument(
            "game disc is required: pass [DISC] or --disc PATH (.cue/.bin/.iso/.img or folder; see --help)");
    if (opts.game.empty())
        throw std::invalid_argument("game module is required: pass --game FILE (no default game was configured)");
    if (opts.adapter.empty())
        throw std::invalid_argument(
            "content adapter is required: pass --adapter FILE (no default content adapter was configured)");
}

void ResolveDefaultProfile(Options& opts) {
    if (!opts.profile.empty()) return;
    const fs::path profile_name =
        opts.game_explicit ? PathFromUtf8(opts.game).stem() : PathFromUtf8(DEFAULT_PROFILE_NAME);
#if defined(_WIN32)
    for (const char* env_key : {"LOCALAPPDATA", "APPDATA", "USERPROFILE", "HOME"}) {
        if (const char* base = std::getenv(env_key); base != nullptr && *base != '\0') {
            opts.profile = PathToUtf8(PathFromUtf8(base) / profile_name);
            return;
        }
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        opts.profile = PathToUtf8(PathFromUtf8(home) / "Library" / "Application Support" / profile_name);
        return;
    }
#elif defined(__ANDROID__)
    for (const char* env_key : {"XDG_DATA_HOME", "HOME", "TMPDIR"}) {
        if (const char* base = std::getenv(env_key); base != nullptr && *base != '\0') {
            opts.profile = PathToUtf8(PathFromUtf8(base) / profile_name);
            return;
        }
    }
    opts.profile = PathToUtf8(fs::path(".") / profile_name);
    return;
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && *xdg != '\0') {
        opts.profile = PathToUtf8(PathFromUtf8(xdg) / profile_name);
        return;
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        opts.profile = PathToUtf8(PathFromUtf8(home) / ".local" / "share" / profile_name);
        return;
    }
#endif
    throw std::invalid_argument("specify --config or --profile DIRECTORY");
}

bool ParseCliArg(int& i, int argc, char** argv, bool& end_of_flags, Options& opts) {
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
    if (TryParseInfoFlag(arg, opts)) return true;
    if (TryParseToggleFlag(arg, opts) || TryParseInlineSource(arg, opts)) return false;
    if (++i == argc) throw std::invalid_argument("missing value for " + Str(arg));
    bool handled = false;
    ApplyNumericOrLogOption(arg, argv[i], opts, handled);
    if (!handled) ApplyPathOption(arg, argv[i], opts);
    return false;
}

void ValidatePackOptions(const Options& opts) {
    if (opts.game.empty()) {
        throw std::invalid_argument("game module is required: pass --game FILE (no default game was configured)");
    }
    if (!opts.movie.empty() && opts.movie == "disc") {
        throw std::invalid_argument("--pack without --disc cannot use --movie disc");
    }
}

void ValidateLaunchMode(const Options& opts) {
    if (!opts.cook_pack.empty()) {
        if (opts.disc.empty()) throw std::invalid_argument("--cook-pack requires --disc PATH");
        if (opts.adapter.empty()) throw std::invalid_argument("--cook-pack requires --adapter FILE");
        return;
    }
    if (opts.standalone) {
        ValidateStandaloneOptions(opts);
        return;
    }
    if (!opts.packs.empty() && opts.disc.empty()) {
        ValidatePackOptions(opts);
        return;
    }
    ValidateDiscOptions(opts);
}

void ValidateVanillaConflicts(const Options& opts) {
    if (!opts.vanilla) return;
    if (opts.editor) throw std::invalid_argument("--editor is incompatible with --vanilla");
    if (opts.dev_mode) throw std::invalid_argument("--dev-mode is incompatible with --vanilla");
    if (opts.precision == "modern") {
        throw std::invalid_argument("--precision modern is incompatible with --vanilla");
    }
}

void FinalizeOptions(Options& opts, StrView argv0) {
    if (!opts.game_explicit) opts.game = ResolveDefaultModulePath(DEFAULT_GAME_PATH, argv0);
    if (!opts.adapter_explicit) opts.adapter = ResolveDefaultModulePath(DEFAULT_ADAPTER_PATH, argv0);
    // Quiet CI/script fallback: CLI --disc or positional [DISC] always takes precedence.
    if (!opts.standalone && opts.disc.empty() && opts.packs.empty()) {
        if (const char* env_disc = std::getenv("ENGINE_DISC"); env_disc != nullptr && *env_disc != '\0') {
            opts.disc = env_disc;
        }
    }
    ValidateLaunchMode(opts);
    ValidateVanillaConflicts(opts);
    if (opts.dev_mode && !opts.log_level_explicit) {
        opts.log_level = "debug";
    }
    ResolveDefaultProfile(opts);
}

} // namespace

Options ParseOptions(int argc, char** argv) {
    Options opts;
    bool end_of_flags = false;
    for (int i = 1; i < argc; ++i) {
        if (ParseCliArg(i, argc, argv, end_of_flags, opts)) return opts;
    }
    const StrView argv0 = argc > 0 && argv[0] ? argv[0] : "";
    FinalizeOptions(opts, argv0);
    return opts;
}

} // namespace client
