#include "options.hpp"

#include <engine/client/editor/platform.hpp>
#include <engine/core/i18n/locale_id.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/paths.hpp>

#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace client {

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;

struct ToggleFlagSpec {
    StrView name;
    void (*apply)(Options&);
    bool returns_early = false;
};

struct ValueFlagSpec {
    StrView name;
    void (*apply)(StrView flag, const char* value, Options&);
};

Str RequireNonEmpty(const char* value, StrView flag) {
    if (!value || !*value) throw std::invalid_argument("missing value for " + Str(flag));
    return {value};
}

Str ValidateChoice(StrView flag, const char* value, core::Span<const StrView> allowed, const char* err_msg) {
    const Str val = RequireNonEmpty(value, flag);
    for (const StrView item : allowed) {
        if (val == item) return val;
    }
    throw std::invalid_argument(err_msg);
}

PresentationFilter ParsePresentationFilter(StrView name) {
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

UVec2 ParseSize(const char* value) {
    constexpr u32 kRgbaBytesPerPixel = 4u;
    UVec2 size{};
    if (!value) throw std::invalid_argument("expected --size WIDTHxHEIGHT");
    StrView text{value};
    while (!text.empty() && core::IsAsciiSpace(text.front())) text.remove_prefix(1u);
    const usize x_pos = text.find('x');
    if (x_pos == StrView::npos || x_pos == 0u || x_pos + 1u >= text.size()) {
        throw std::invalid_argument("expected --size WIDTHxHEIGHT");
    }
    const StrView w_part = text.substr(0u, x_pos);
    const StrView h_part = text.substr(x_pos + 1u);
    const auto [w_end, w_ec] = std::from_chars(w_part.data(), w_part.data() + w_part.size(), size.x);
    const auto [h_end, h_ec] = std::from_chars(h_part.data(), h_part.data() + h_part.size(), size.y);
    if (w_ec != std::errc{} || w_end != w_part.data() + w_part.size() || h_ec != std::errc{} ||
        h_end != h_part.data() + h_part.size() || size.x == 0 || size.y == 0 ||
        static_cast<core::u64>(size.x) * size.y > std::numeric_limits<u32>::max() / kRgbaBytesPerPixel) {
        throw std::invalid_argument("expected --size WIDTHxHEIGHT");
    }
    return size;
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

u32 ParsePositiveFrames(const char* value, StrView flag) {
    if (value == nullptr || *value == '\0') {
        throw std::invalid_argument("expected positive integer for " + Str{flag});
    }
    const StrView sv{value};
    u32 parsed = 0u;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), parsed);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || parsed == 0u) {
        throw std::invalid_argument("expected positive integer for " + Str{flag});
    }
    return parsed;
}

Str ParseLangOption(StrView flag, const char* value) {
    const Str raw = RequireNonEmpty(value, flag);
    if (core::EqualsIgnoreCaseAscii(raw, "auto")) return {};
    const auto parsed = core::i18n::LocaleId::Parse(raw);
    if (!parsed.has_value()) {
        throw std::invalid_argument("invalid --lang BCP-47 locale tag: " + raw);
    }
    return parsed->Canonical();
}

void ApplyReplayCrashDirectory(Options& opts) {
    namespace fs = std::filesystem;
    if (opts.replay_crash_dir.empty()) return;
    const fs::path crash_dir = PathFromUtf8(opts.replay_crash_dir);
    std::error_code ec;
    if (!fs::exists(crash_dir, ec) || !fs::is_directory(crash_dir, ec)) {
        throw std::invalid_argument("crash bundle directory not found: " + opts.replay_crash_dir);
    }
    if (opts.input_script.empty()) {
        const fs::path input_path = crash_dir / "input.txt";
        if (fs::is_regular_file(input_path, ec)) opts.input_script = PathToUtf8(input_path);
    }
    if (opts.load_snapshot.empty()) {
        const fs::path snap_path = crash_dir / "snapshot.obsv";
        if (fs::is_regular_file(snap_path, ec)) opts.load_snapshot = PathToUtf8(snap_path);
    }
    const fs::path ctx_path = crash_dir / "launch_context.toml";
    if (fs::is_regular_file(ctx_path, ec)) {
        std::ifstream ifs(ctx_path, std::ios::binary);
        if (ifs) {
            Str text((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (auto parsed = core::toml::ParseText(text); parsed.has_value()) {
                const auto& tbl = *parsed;
                const bool no_source = opts.disc.empty() && opts.disc_url.empty() && opts.vfs_url.empty() &&
                                       opts.packs.empty() && !opts.standalone;
                if (no_source) {
                    if (const auto d = tbl.GetString("disc"); d.has_value() && !d->empty()) opts.disc = Str{*d};
                    if (const auto du = tbl.GetString("disc_url"); du.has_value() && !du->empty())
                        opts.disc_url = Str{*du};
                    if (const auto vu = tbl.GetString("vfs_url"); vu.has_value() && !vu->empty())
                        opts.vfs_url = Str{*vu};
                    if (const auto st = tbl.GetBool("standalone"); st.has_value() && *st) opts.standalone = true;
                }
                if (!opts.game_explicit) {
                    if (const auto g = tbl.GetString("game"); g.has_value() && !g->empty()) {
                        opts.game = Str{*g};
                        opts.game_explicit = true;
                    }
                }
                if (!opts.adapter_explicit) {
                    if (const auto a = tbl.GetString("adapter"); a.has_value() && !a->empty()) {
                        opts.adapter = Str{*a};
                        opts.adapter_explicit = true;
                    }
                }
                if (const auto van = tbl.GetBool("vanilla"); van.has_value() && *van) {
                    opts.vanilla = true;
                    opts.fluid = false;
                }
                if (opts.lang.empty() && !opts.vanilla) {
                    if (const auto l = tbl.GetString("lang"); l.has_value() && !l->empty()) {
                        if (const auto parsed_loc = core::i18n::LocaleId::Parse(*l); parsed_loc.has_value()) {
                            opts.lang = parsed_loc->Canonical();
                        }
                    }
                }
                if (opts.packs.empty()) {
                    if (const auto* arr = tbl.GetArray("packs")) {
                        for (const auto& elem : *arr) {
                            if (const auto s = elem.AsString(); s.has_value() && !s->empty())
                                opts.packs.emplace_back(*s);
                        }
                    }
                }
            }
        }
    }
}

constexpr auto kToggleFlags = std::to_array<ToggleFlagSpec>({
    {"--help", [](Options& o) noexcept { o.help = true; }, true},
    {"-h", [](Options& o) noexcept { o.help = true; }, true},
    {"--help-all", [](Options& o) noexcept { o.help_all = true; }, true},
    {"--version", [](Options& o) noexcept { o.version = true; }, true},
    {"-V", [](Options& o) noexcept { o.version = true; }, true},
    {"--fullscreen", [](Options& o) noexcept { o.fullscreen = true; }},
    {"--windowed", [](Options& o) noexcept { o.fullscreen = false; }},
    {"--verbose",
     [](Options& o) {
         o.verbose = true;
         o.quiet = false;
         o.log_level = "debug";
         o.log_level_explicit = true;
     }},
    {"-v",
     [](Options& o) {
         o.verbose = true;
         o.quiet = false;
         o.log_level = "debug";
         o.log_level_explicit = true;
     }},
    {"--quiet",
     [](Options& o) {
         o.quiet = true;
         o.verbose = false;
         o.log_level = "error";
         o.log_level_explicit = true;
     }},
    {"-q",
     [](Options& o) {
         o.quiet = true;
         o.verbose = false;
         o.log_level = "error";
         o.log_level_explicit = true;
     }},
    {"--hot-reload", [](Options& o) noexcept { o.hot_reload = true; }},
    {"--dev-mode", [](Options& o) noexcept { o.dev_mode = true; }},
    {"--dev-ipc",
     [](Options& o) noexcept {
         o.dev_ipc = true;
         o.dev_mode = true;
     }},
    {"--editor",
     [](Options& o) noexcept {
         o.editor = true;
         o.dev_mode = true;
     }},
    {"--mute-audio", [](Options& o) noexcept { o.mute_audio = true; }},
    {"--mute", [](Options& o) noexcept { o.mute_audio = true; }},
    {"--gpu-debug", [](Options& o) noexcept { o.gpu_debug = true; }},
    {"--capture-only", [](Options& o) noexcept { o.capture_only = true; }},
    {"--offscreen", [](Options& o) noexcept { o.offscreen = true; }},
    {"--standalone", [](Options& o) noexcept { o.standalone = true; }},
    {"--fluid",
     [](Options& o) noexcept {
         constexpr u32 kBasePresentHz = 60u;
         constexpr u32 kFluidPresentHz = 120u;
         o.fluid = true;
         if (o.present_hz == kBasePresentHz) o.present_hz = kFluidPresentHz;
     }},
    {"--vanilla",
     [](Options& o) noexcept {
         o.vanilla = true;
         o.fluid = false;
     }},
    {"--deterministic",
     [](Options& o) noexcept {
         o.vanilla = true;
         o.fluid = false;
     }},
    {"--auto-battle", [](Options& o) noexcept { o.auto_battle = true; }},
    {"--no-autosave", [](Options& o) noexcept { o.no_autosave = true; }},
    {"--diorama", [](Options& o) noexcept { o.diorama = true; }},
    {"--reduced-motion", [](Options& o) noexcept { o.reduced_motion = true; }},
    {"--flash-reduction", [](Options& o) noexcept { o.flash_reduction = true; }},
});

constexpr std::array<StrView, 5> kRenderers = {"auto", "vulkan", "metal", "d3d12", "software"};
constexpr std::array<StrView, 5> kPresets = {"classic", "balanced", "hd2d", "handheld", "diorama"};
constexpr std::array<StrView, 3> kVsyncModes = {"adaptive", "on", "off"};
constexpr std::array<StrView, 2> kUiBackends = {"overlay", "document"};

constexpr auto kValueFlags = std::to_array<ValueFlagSpec>({
    {"--aspect", [](StrView, const char* v, Options& o) { o.display.aspect_mode = ParseAspectMode(v); }},
    {"--widescreen",
     [](StrView f, const char* v, Options& o) { o.display.aspect_mode = ParseWidescreenMode(RequireNonEmpty(v, f)); }},
    {"--scale", [](StrView, const char* v, Options& o) { o.display.scale_mode = ParseScaleMode(v); }},
    {"--internal-res", [](StrView, const char* v, Options& o) { o.display.internal_res = ParseInternalRes(v); }},
    {"--fast-forward", [](StrView, const char* v, Options& o) { o.fast_forward = ParseFastForward(v); }},
    {"--present-hz", [](StrView, const char* v, Options& o) { o.present_hz = ParsePresentHz(v, o.fluid); }},
    {"--fps", [](StrView, const char* v, Options& o) { o.present_hz = ParsePresentHz(v, o.fluid); }},
    {"--rewind-frames", [](StrView, const char* v, Options& o) { o.rewind_frames = ParseRewindFrames(v); }},
    {"--size", [](StrView, const char* v, Options& o) { o.size = ParseSize(v); }},
    {"--log-level",
     [](StrView, const char* v, Options& o) {
         const StrView lvl{v};
         if (!core::ParseLogLevel(lvl) && !lvl.contains('=') && !lvl.contains(',') && !lvl.contains(';'))
             throw std::invalid_argument("invalid --log-level (expected error|warn|info|debug|trace or channel=level)");
         o.log_level = Str(lvl);
         o.log_level_explicit = true;
     }},
    {"--filter", [](StrView, const char* v, Options& o) { o.filter = ParsePresentationFilter(v); }},
    {"--renderer",
     [](StrView f, const char* v, Options& o) {
         o.renderer = ValidateChoice(f, v, kRenderers, "expected --renderer auto, vulkan, metal, d3d12 or software");
     }},
    {"--preset",
     [](StrView f, const char* v, Options& o) {
         o.preset = ValidateChoice(f, v, kPresets, "expected --preset classic, balanced, hd2d, diorama or handheld");
     }},
    {"--vsync",
     [](StrView f, const char* v, Options& o) {
         o.vsync = ValidateChoice(f, v, kVsyncModes, "expected --vsync adaptive, on or off");
     }},
    {"--ui-backend",
     [](StrView f, const char* v, Options& o) {
         o.ui_backend = ValidateChoice(f, v, kUiBackends, "expected --ui-backend overlay or document");
     }},
    {"--disc", [](StrView, const char* v, Options& o) { o.disc = v; }},
    {"--disc-url", [](StrView f, const char* v, Options& o) { o.disc_url = RequireNonEmpty(v, f); }},
    {"--vfs-url", [](StrView f, const char* v, Options& o) { o.vfs_url = RequireNonEmpty(v, f); }},
    {"--source", [](StrView, const char* v, Options& o) { o.disc = v; }},
    {"--config",
     [](StrView, const char* v, Options& o) {
         o.config = v;
         if (o.profile.empty()) o.profile = v;
     }},
    {"--pcm-out", [](StrView, const char* v, Options& o) { o.pcm_out = v; }},
    {"--log-file", [](StrView, const char* v, Options& o) { o.log_file = v; }},
    {"--game",
     [](StrView f, const char* v, Options& o) {
         o.game = RequireNonEmpty(v, f);
         o.game_explicit = true;
     }},
    {"--adapter",
     [](StrView f, const char* v, Options& o) {
         o.adapter = RequireNonEmpty(v, f);
         o.adapter_explicit = true;
     }},
    {"--profile", [](StrView f, const char* v, Options& o) { o.profile = RequireNonEmpty(v, f); }},
    {"--save-dir", [](StrView f, const char* v, Options& o) { o.profile = RequireNonEmpty(v, f); }},
    {"--pack", [](StrView f, const char* v, Options& o) { o.packs.push_back(RequireNonEmpty(v, f)); }},
    {"--cook-pack", [](StrView f, const char* v, Options& o) { o.cook_pack = RequireNonEmpty(v, f); }},
    {"--compare-golden", [](StrView f, const char* v, Options& o) { o.compare_golden = RequireNonEmpty(v, f); }},
    {"--input", [](StrView f, const char* v, Options& o) { o.input_script = RequireNonEmpty(v, f); }},
    {"--record-input", [](StrView f, const char* v, Options& o) { o.record_input = RequireNonEmpty(v, f); }},
    {"--frames", [](StrView f, const char* v, Options& o) { o.max_frames = ParsePositiveFrames(v, f); }},
    {"--mcr", [](StrView f, const char* v, Options& o) { o.mcr_file = RequireNonEmpty(v, f); }},
    {"--load-save", [](StrView f, const char* v, Options& o) { o.load_save = RequireNonEmpty(v, f); }},
    {"--load-snapshot", [](StrView f, const char* v, Options& o) { o.load_snapshot = RequireNonEmpty(v, f); }},
    {"--save-snapshot", [](StrView f, const char* v, Options& o) { o.save_snapshot = RequireNonEmpty(v, f); }},
    {"--digest-log", [](StrView f, const char* v, Options& o) { o.digest_log = RequireNonEmpty(v, f); }},
    {"--crash-dir", [](StrView f, const char* v, Options& o) { o.crash_dir = RequireNonEmpty(v, f); }},
    {"--replay-crash", [](StrView f, const char* v, Options& o) { o.replay_crash_dir = RequireNonEmpty(v, f); }},
    {"--dev-script",
     [](StrView f, const char* v, Options& o) {
         o.dev_script = RequireNonEmpty(v, f);
         o.dev_mode = true;
     }},
    {"--dev-report", [](StrView f, const char* v, Options& o) { o.dev_report = RequireNonEmpty(v, f); }},
    {"--mod", [](StrView f, const char* v, Options& o) { o.mods.push_back(RequireNonEmpty(v, f)); }},
    {"--watch-game", [](StrView f, const char* v, Options& o) { o.watch_game = RequireNonEmpty(v, f); }},
    {"--shader-dir", [](StrView f, const char* v, Options& o) { o.shader_dir = RequireNonEmpty(v, f); }},
    {"--asset-dir", [](StrView f, const char* v, Options& o) { o.asset_dirs.push_back(RequireNonEmpty(v, f)); }},
    {"--trace-file", [](StrView f, const char* v, Options& o) { o.trace_file = RequireNonEmpty(v, f); }},
    {"--frametime-log", [](StrView f, const char* v, Options& o) { o.frametime_log = RequireNonEmpty(v, f); }},
    {"--update-dir", [](StrView f, const char* v, Options& o) { o.update_dir = RequireNonEmpty(v, f); }},
    {"--movie", [](StrView, const char* v, Options& o) { o.movie = v; }},
    {"--font", [](StrView, const char* v, Options& o) { o.font = v; }},
    {"--lang", [](StrView f, const char* v, Options& o) { o.lang = ParseLangOption(f, v); }},
    {"--ui-document", [](StrView f, const char* v, Options& o) { o.ui_document = RequireNonEmpty(v, f); }},
});

bool TryParseInlineSource(StrView arg, Options& opts) {
    for (const StrView prefix : {StrView{"--disc="}, StrView{"--source="}}) {
        if (!arg.starts_with(prefix)) continue;
        const StrView value = arg.substr(prefix.size());
        if (value.empty())
            throw std::invalid_argument("missing value for " + Str(prefix.substr(0u, prefix.size() - 1u)));
        opts.disc = value;
        return true;
    }
    return false;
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
    for (const auto& spec : kToggleFlags) {
        if (arg == spec.name) {
            spec.apply(opts);
            return spec.returns_early;
        }
    }
    if (TryParseInlineSource(arg, opts)) return false;
    if (++i == argc) throw std::invalid_argument("missing value for " + Str(arg));

    Str gameplay_err{};
    const auto gameplay_res = sim::TryParseGameplayCliOption(arg, StrView{argv[i]}, opts, gameplay_err, "retail");
    if (gameplay_res == sim::CliOptionParseResult::Error) throw std::invalid_argument(gameplay_err);
    if (gameplay_res == sim::CliOptionParseResult::Matched) return false;

    for (const auto& spec : kValueFlags) {
        if (arg == spec.name) {
            spec.apply(arg, argv[i], opts);
            return false;
        }
    }
    throw std::invalid_argument("unknown option " + Str(arg));
}

void ValidateLaunchMode(const Options& opts) {
    const bool remote = !opts.disc_url.empty() || !opts.vfs_url.empty();
    for (const StrView url : {StrView{opts.disc_url}, StrView{opts.vfs_url}}) {
        if (!url.empty() &&
            (!url.starts_with("http://") || url == "http://" || url.find_first_of("?#") != StrView::npos))
            throw std::invalid_argument("remote mounts require an http://host[:port] base URL");
    }
    if (!opts.disc_url.empty() && !opts.disc.empty())
        throw std::invalid_argument("--disc-url cannot be combined with a local disc");
    if (!opts.cook_pack.empty()) {
        if (remote) throw std::invalid_argument("--cook-pack requires local sources");
        if (opts.disc.empty()) throw std::invalid_argument("--cook-pack requires --disc PATH");
        if (opts.adapter.empty()) throw std::invalid_argument("--cook-pack requires --adapter FILE");
        return;
    }
    if (opts.standalone) {
        if (!opts.game_explicit || opts.game.empty()) throw std::invalid_argument("--standalone requires --game FILE");
        if (!opts.disc.empty())
            throw std::invalid_argument("--standalone is incompatible with a disc, --disc, or --source");
        if (opts.adapter_explicit) throw std::invalid_argument("--standalone is incompatible with --adapter");
        if (!opts.movie.empty()) throw std::invalid_argument("--standalone is incompatible with --movie");
        return;
    }
    if ((!opts.packs.empty() || remote) && opts.disc.empty()) {
        if (opts.game.empty())
            throw std::invalid_argument("game module is required: pass --game FILE (no default game was configured)");
        if (!opts.movie.empty() && opts.movie == "disc")
            throw std::invalid_argument("--movie disc requires a local disc");
        return;
    }
    if (opts.disc.empty())
        throw std::invalid_argument(
            "game disc is required: pass [DISC] or --disc PATH (.cue/.bin/.iso/.img or folder; see --help)");
    if (opts.game.empty())
        throw std::invalid_argument("game module is required: pass --game FILE (no default game was configured)");
    if (opts.adapter.empty())
        throw std::invalid_argument(
            "content adapter is required: pass --adapter FILE (no default content adapter was configured)");
}

void ResolveLiveReload(Options& opts) noexcept {
    const bool playback = !opts.input_script.empty() || !opts.replay_crash_dir.empty() || !opts.dev_script.empty();
    const bool watch =
        opts.hot_reload || !opts.watch_game.empty() || (!opts.offscreen && (opts.dev_mode || opts.editor));
#if defined(__linux__) && !defined(NDEBUG)
    const bool developer_window = !opts.offscreen;
#else
    constexpr bool developer_window = false;
#endif
    opts.hot_reload = (watch || developer_window) && !opts.vanilla && !playback;
}

void FinalizeOptions(Options& opts, StrView argv0) {
    ApplyReplayCrashDirectory(opts);
    ResolveLiveReload(opts);
    if (opts.vanilla) opts.lang.clear();
    if (!opts.game_explicit) opts.game = ResolveDefaultModulePath(DEFAULT_GAME_PATH, argv0);
    if (!opts.adapter_explicit) opts.adapter = ResolveDefaultModulePath(DEFAULT_ADAPTER_PATH, argv0);
    if (!opts.standalone && opts.disc.empty() && opts.disc_url.empty() && opts.vfs_url.empty() && opts.packs.empty()) {
        if (const char* env_disc = std::getenv("ENGINE_DISC"); env_disc != nullptr && *env_disc != '\0') {
            opts.disc = env_disc;
        }
    }
    ValidateLaunchMode(opts);
    if (opts.vanilla && (!opts.dev_script.empty() || opts.dev_ipc)) {
        throw std::invalid_argument("--dev-script and --dev-ipc cannot be combined with --vanilla");
    }
    Str policy_err{};
    if (!sim::ResolveLaunchPolicy(opts, opts.dev_mode, opts.editor, opts.rewind_frames, opts.launch_policy,
                                  policy_err)) {
        throw std::invalid_argument(policy_err);
    }
    if (opts.dev_mode && !opts.log_level_explicit) opts.log_level = "debug";
    if (opts.profile.empty()) {
        const Str profile_name =
            PathToUtf8(opts.game_explicit ? PathFromUtf8(opts.game).stem() : PathFromUtf8(DEFAULT_PROFILE_NAME));
        opts.profile = platform::DefaultUserDataDir(profile_name);
        if (opts.profile.empty()) throw std::invalid_argument("specify --config or --profile DIRECTORY");
    }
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
