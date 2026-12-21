#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/log.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <foundation/host/files.hpp>
#include <foundation/paths/utf8.hpp>

#include "media.hpp"
#include "mod_overlay.hpp"
#include "renderer.hpp"
#include "retro.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <thread>
#include <vector>

namespace {
using namespace engine::client;
using namespace engine::sim;
using engine::core::DynLib;
using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

PresentationFilter presentation_filter(StrView name) {
    if (name == "nearest") return PresentationFilter::Nearest;
    if (name == "linear") return PresentationFilter::Linear;
    if (name == "sharp") return PresentationFilter::Sharp;
    if (name == "cubic") return PresentationFilter::Cubic;
    if (name == "crt") return PresentationFilter::Crt;
    if (name == "scale2x") return PresentationFilter::Scale2x;
    throw std::invalid_argument("expected --filter nearest, linear, sharp, cubic, crt or scale2x");
}

struct Options {
    PresentationFilter filter = PresentationFilter::Nearest;
    Str game = DEFAULT_GAME_PATH;
    Str adapter = DEFAULT_ADAPTER_PATH;
    Str disc, profile, config, pcm_out, log_file, log_level = "info", movie, font, core;
    std::vector<Str> mods;
    UVec2 size{1280, 720};
    bool fullscreen = false;
    bool mute_audio = false;
    bool verbose = false;
    bool quiet = false;
    bool offscreen = false;
    bool capture_only = false;
    bool fluid = false;
    bool vanilla = false;
    bool standalone = false;
    bool game_explicit = false;
    bool adapter_explicit = false;
    u32 present_hz = 60u;
    u32 fast_forward = 3u;
    bool help = false;
    bool help_all = false;
    bool version = false;
};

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

struct Command {
    InputSnapshot input;
    u32 frames = 1;
    Str capture;
};

Command parse_command(const Str& line) {
    static constexpr std::pair<StrView, u32> keys[] = {{"none", 0},
                                                       {"up", InputKeyUp},
                                                       {"down", InputKeyDown},
                                                       {"left", InputKeyLeft},
                                                       {"right", InputKeyRight},
                                                       {"confirm", InputKeyConfirm},
                                                       {"cancel", InputKeyCancel},
                                                       {"menu", InputKeyMenu},
                                                       {"select", InputKeySelect},
                                                       {"l3", InputKeyLeftStick},
                                                       {"r3", InputKeyRightStick},
                                                       {"save", InputKeySave},
                                                       {"load", InputKeyLoad},
                                                       {"reload", InputKeyReload},
                                                       {"module", InputKeyReloadGame},
                                                       {"mods", InputKeyMods},
                                                       {"rewind", InputKeyRewind},
                                                       {"aux_north", InputKeyAuxNorth},
                                                       {"action", InputKeyAction},
                                                       {"leader", InputKeyLeader},
                                                       {"aux_west", InputKeyAuxWest},
                                                       {"share", InputKeyShare},
                                                       {"pause", InputKeyPause},
                                                       {"step", InputKeyFrameStep},
                                                       {"fast", InputKeyFastForward},
                                                       {"screenshot", InputKeyScreenshot},
                                                       {"previous", InputKeyPrevious},
                                                       {"next", InputKeyNext}};
    Command cmd;
    Str key;
    std::istringstream input(line);
    if (!(input >> key >> cmd.frames) || !cmd.frames || cmd.frames > 36000) {
        throw std::invalid_argument("expected KEY FRAMES [PNG]");
    }
    std::getline(input >> std::ws, cmd.capture);
    std::istringstream chord{key};
    while (std::getline(chord, key, '+')) {
        const auto* const match = std::ranges::find_if(keys, [&](const auto& binding) { return binding.first == key; });
        if (match == std::end(keys)) throw std::invalid_argument("unknown input " + key);
        cmd.input.held_mask |= match->second;
    }
    cmd.input.pressed_mask = cmd.input.held_mask;
    return cmd;
}

class Client {
public:
    explicit Client(const Options& opts)
        : options(opts), bridge(world.registry().ctx().emplace<HostBridge>()),
          host(world, &jobs, &assets, nullptr, &rng) {}

    void open() {
        if (options.capture_only && !options.offscreen)
            throw std::invalid_argument("capture-only mode requires offscreen commands");
        fs::create_directories(path_from_utf8(options.profile));
        bridge.width = options.size.x;
        bridge.height = options.size.y;
        bridge.profile_dir = options.profile;
        bridge.quad_capacity = Renderer::quad_capacity();
        if (options.mods.size() == 1) bridge.mod_path = options.mods.front();
        if (options.mods.size() > 1) world.registry().ctx().emplace<ModSources>(ModSources{options.mods});
        if (!options.mods.empty()) {
            mod_overlay.load_profile(options.profile);
            world.registry().ctx().emplace<ModStateSnapshot>(mod_overlay.initial_state());
        }
        engine::core::RuntimePerfConfig perf_cfg = options.fluid
                                                       ? engine::core::RuntimePerfConfig::fluid(options.present_hz)
                                                       : engine::core::RuntimePerfConfig{};
        perf_cfg.apply_system_ram_budget(engine::client::query_system_ram_mb());
        perf_cfg.deterministic_mode = options.offscreen;
        perf_cfg.vanilla_mode = options.vanilla;
        bridge.perf = perf_cfg.effective();
        if (bridge.perf.mod_live_reload && !bridge.perf.vanilla_mode) {
            for (const auto& path : options.mods) {
                auto watcher = engine::client::make_polling_file_watcher(100u);
                if (watcher->watch_directory(path)) mod_watchers.push_back(std::move(watcher));
            }
        }
        if (!options.pcm_out.empty() && (!options.offscreen || !options.core.empty()))
            throw std::invalid_argument("stream capture requires an offscreen game module");
        if (options.standalone) {
            if (!host.load_dynamic(options.game))
                throw std::runtime_error("cannot start game module " + options.game + ": " +
                                         bridge.frame.status_banner);
        } else if (options.core.empty()) {
            open_game();
        }
        if (!window.initialize({DEFAULT_WINDOW_TITLE, bridge.width, bridge.height, false, options.fullscreen}))
            throw std::runtime_error("window creation failed");
        load_input_bindings();
        if (!renderer.open(options.offscreen ? nullptr : window.native_window(),
                           options.font.empty() ? nullptr : options.font.c_str(), options.filter))
            throw std::runtime_error("graphics initialization failed");
        if (!options.core.empty()) {
            retro.emplace().open(options.core, options.disc, options.profile);
            return;
        }
        const auto* movie = options.offscreen && options.movie.empty() ? "none" : options.movie.c_str();
        const auto* stream = world.registry().ctx().find<PlaybackStream>();
        if (options.standalone && !stream && options.pcm_out.empty()) return;
        if (stream) {
            if (!std::isfinite(stream->tick_rate) || stream->tick_rate < 1 || stream->tick_rate > 1000)
                throw std::runtime_error("invalid stream tick rate");
            tick_seconds = 1.0 / stream->tick_rate;
        }
        if (!options.pcm_out.empty()) {
            if (!stream) throw std::invalid_argument("this game does not supply continuous PCM");
            pcm.open(path_from_utf8(options.pcm_out), std::ios::binary | std::ios::noreplace);
            if (!pcm) throw std::runtime_error("cannot create new PCM capture");
        }
        if (!media.open(adapter, options.disc.c_str(), *movie ? movie : nullptr, &bridge.media_names,
                        options.mute_audio, stream ? stream->sample_rate : 0u))
            throw std::runtime_error("media initialization failed");
    }

    void open_game() {
        if (options.disc.empty()) throw std::runtime_error("game disc is required");
        Str resolved_adapter = engine::core::resolve_module_path(options.adapter);
        if (resolved_adapter.empty()) resolved_adapter = options.adapter;
        if (!adapter.open(resolved_adapter)) throw std::runtime_error("cannot open content adapter " + options.adapter);
        const auto load = reinterpret_cast<LoadContent>(adapter.symbol("engine_load_content"));
        const auto modded =
            options.vanilla || options.mods.empty()
                ? nullptr
                : reinterpret_cast<LoadContentWithMods>(adapter.symbol("engine_load_content_with_mods"));
        Str error;
        const bool loaded = modded ? modded(options.disc.c_str(), options.mods, &bridge.content, &error)
                                   : load && load(options.disc.c_str(), &bridge.content, &error);
        if (!loaded) throw std::runtime_error("cannot load disc content: " + error);
        if (!host.load_dynamic(options.game))
            throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
    }

    void report(StrView reason) const {
        engine::core::CrashReportInput data;
        data.app_name = path_to_utf8(path_from_utf8(options.game).stem());
        data.reason = reason;
        data.summary_title = bridge.frame.active_mode;
        data.raw_log = bridge.frame.status_banner;
        data.private_roots = {options.profile};
        const auto result =
            engine::core::create_crash_bundle(path_to_utf8(path_from_utf8(options.profile) / "reports"), data);
        if (!result) throw std::runtime_error(result.error());
        std::cerr << "Diagnostic bundle " << result->share_zip_path << '\n';
    }

    void screenshot() const try {
        const auto folder = path_from_utf8(options.profile) / "screenshots";
        fs::create_directories(folder);
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
        const auto path = path_to_utf8(folder / (std::to_string(stamp) + ".png"));
        // Keep the native image free of borders and host overlays. Vector scenes
        // use the offscreen pipeline so swapchain format never affects readback.
        const auto& frame = bridge.frame;
        if (frame.images.size() == 1 && frame.triangles.empty() && frame.quads.empty()) {
            const auto& image = frame.images.front();
            const auto bytes = image.view.empty() ? ByteSpan{image.rgba} : image.view;
            std::vector<byte> pixels(bytes.begin(), bytes.end());
            if (!save_png_rgba8(path.c_str(), image.width, image.height, pixels))
                throw std::runtime_error("native PNG write failed");
        } else {
            Renderer capture;
            if (!capture.open(nullptr, options.font.empty() ? nullptr : options.font.c_str(), options.filter) ||
                !capture.draw(frame, bridge.width, bridge.height, path.c_str()))
                throw std::runtime_error("scene PNG write failed");
        }
        std::cerr << "Screenshot saved to " << path << '\n';
    } catch (const std::exception& e) {
        std::cerr << "Screenshot failed: " << e.what() << '\n';
    }

    void step(Command cmd) {
        mod_overlay.reclaim(bridge.frame);
        const auto* module = host.game_module_api();
        const bool reloadable =
            module ? (module->flags & ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE) != 0 : bridge.frame.reload_safe;
        if ((cmd.input.pressed_mask & InputKeyReloadGame) && reloadable) {
            mod_overlay.invalidate();
            late_input.clear();
            cmd.input = {};
            if (!host.reload_dynamic(options.game)) {
                if (!host.is_loaded()) throw std::runtime_error("game module reload failed");
                std::cerr << "Reload rejected. Continuing with the previous game module.\n";
            }
        }
        if (cmd.input.pressed_mask & InputKeyShare) {
            report("Player diagnostic");
            ++shares;
        }
        if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
        if (cmd.input.held_mask & InputKeyEscape) cmd.input.held_mask |= InputKeyCancel;
        if (mod_overlay.consume(cmd.input, world.registry().ctx().find<ModOptions>())) {
            if (!retro && !media.playing_movie()) host.render_extract(bridge.present_alpha);
            draw_mod_overlay();
            if (!renderer.draw(bridge.frame, bridge.width, bridge.height,
                               cmd.capture.empty() ? nullptr : cmd.capture.c_str()))
                throw std::runtime_error("mod overlay presentation failed");
            return;
        }
        if (cmd.input.pressed_mask & InputKeyPause) paused = !paused;
        const bool single = (cmd.input.pressed_mask & InputKeyFrameStep) != 0;
        if (single) paused = true;
        const bool snapshot = (cmd.input.pressed_mask & InputKeyScreenshot) != 0;
        const bool fast = !options.vanilla && !paused && !retro && !media.playing_movie() &&
                          (cmd.input.held_mask & InputKeyFastForward) != 0;
        constexpr u32 host_keys = InputKeyPause | InputKeyFrameStep | InputKeyFastForward | InputKeyScreenshot;
        cmd.input.held_mask &= ~host_keys;
        cmd.input.pressed_mask &= ~host_keys;
        if (paused && !single) {
            if (!retro && !media.playing_movie()) host.render_extract(bridge.present_alpha);
            if (snapshot) screenshot();
            draw_mod_overlay();
            if (!renderer.draw(bridge.frame, bridge.width, bridge.height,
                               cmd.capture.empty() ? nullptr : cmd.capture.c_str()))
                throw std::runtime_error("paused frame presentation failed");
            return;
        }
        if (single) cmd.frames = 1;
        if (fast) cmd.frames *= options.fast_forward;
        const f64 dt = tick_seconds;
        for (u32 i = 0; i < cmd.frames; ++i) {
            ENGINE_PROFILE_ZONE_NAMED("client_frame");
            const bool last = i + 1 == cmd.frames;
            const bool present =
                options.capture_only ? last && !cmd.capture.empty() : last || (options.offscreen && !retro);
            const bool extract = present || (snapshot && last);
            mod_overlay.reclaim(bridge.frame);
            if (cmd.input.pressed_mask & InputKeyReload) mod_overlay.invalidate();
            if (media.should_skip(cmd.input)) {
                media.skip_movie();
                cmd.input = {};
            }
            if (!media.present_opening(bridge.frame, dt, bridge.width, bridge.height)) {
                tick_game(cmd.input, dt, fast, extract);
            }
            cmd.input.pressed_mask = 0;
            // Offscreen scripts exercise each draw. A delayed window presents the latest tick.
            if (bridge.request_quit) break;
            if (!extract) continue;
            if (snapshot && last) screenshot();
            if (!present) continue;
            draw_mod_overlay();
            if (!renderer.draw(bridge.frame, bridge.width, bridge.height,
                               i + 1 == cmd.frames && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr))
                throw std::runtime_error("GPU draw or capture failed");
            ENGINE_PROFILE_FRAME_MARK();
        }
    }

    void tick_game(const InputSnapshot& input, f64 dt, bool fast, bool extract) {
        bridge.input = !options.standalone && media.playing_movie() ? InputSnapshot{} : input;
        world.begin_frame(dt);
        if (retro) {
            retro->tick(bridge);
        } else {
            host.tick(dt);
            auto* stream = world.registry().ctx().find<PlaybackStream>();
            const bool update_media = !options.standalone || stream;
            if (stream) {
                if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
                if (pcm.is_open()) {
                    const auto samples = stream->stereo;
                    if (!samples.empty())
                        pcm.write(reinterpret_cast<const char*>(samples.data()),
                                  static_cast<std::streamsize>(samples.size_bytes()));
                    if (!pcm) throw std::runtime_error("PCM capture write failed");
                    bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
                }
                // Record every source sample above. Do not queue accelerated PCM at normal device speed.
                if (!fast) {
                    const auto mode = options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
                    media.submit(stream->stereo, bridge.frame, mode);
                }
                stream->stereo = {};
            }
            // End the audio borrow before another game callback. Movies own the display while playing.
            if (extract && !media.playing_movie()) host.render_extract(bridge.present_alpha);
            if (update_media) media.update(bridge.frame, dt, bridge.width, bridge.height);
            if (bridge.frame.rumble.duration_ms > 0u) {
                window.rumble(bridge.frame.rumble.low_frequency, bridge.frame.rumble.high_frequency,
                              bridge.frame.rumble.duration_ms);
                bridge.frame.rumble = {};
            }
        }
        world.end_frame();
    }

    void print_frame() const {
        const auto& f = bridge.frame;
        auto banner = f.status_banner;
        for (auto& ch : banner)
            if (ch <= ' ') ch = '_';
        std::cout << std::setprecision(9) << "FRAME mode=" << f.active_mode
                  << " area=" << (f.location.empty() ? "-" : f.location) << " x=" << f.position.x
                  << " z=" << f.position.z;
        for (const auto& [name, value] : f.counters) std::cout << ' ' << name << '=' << value;
        std::cout << " saves=" << f.save_count << " editing=" << f.menu_editing
                  << " xruns=" << (retro ? retro->xrun_count() : media.xrun_count())
                  << " audio=" << (retro ? retro->rendered_frames() : media.rendered_frames())
                  << " audible=" << (retro ? retro->audible_frames() : media.audible_frames())
                  << " playing_movie=" << media.playing_movie() << " movie=" << media.movie_frames()
                  << " active_media=" << media.active_selection() << " score=" << f.background_music.value_or(0)
                  << " cues=" << f.audio_triggers.size() << " reloads=" << f.reload_count
                  << " generation=" << host.reload_generation() << " share=" << shares << " banner=" << banner << '\n'
                  << std::flush;
    }

    void close() {
        mod_overlay.reclaim(bridge.frame);
        host.unload();
        if (auto* saved = world.registry().ctx().find<ModStateSnapshot>();
            saved && !mod_overlay.save_blobs(saved->saves))
            throw std::runtime_error("Could not save mod data. Check the profile and concurrent edits.");
    }

    void run() {
        auto period = std::chrono::nanoseconds{std::llround(1e9 * tick_seconds)};
        if (retro) {
            const auto rate = retro->fps();
            if (!std::isfinite(rate) || rate < 1 || rate > 1000) throw std::runtime_error("invalid core frame rate");
            period = std::chrono::nanoseconds{std::llround(1e9 / rate)};
        }
        FrameSchedule schedule(Clock::now(), period);
        const auto effective_perf = bridge.perf.effective();
        const bool decoupled_present =
            !options.offscreen && !retro && effective_perf.high_hz_interpolation && effective_perf.present_hz > 60u;
        if (!decoupled_present && host.game_module_api()) bridge.present_alpha = 1.0;
        const auto present_period =
            decoupled_present
                ? std::chrono::nanoseconds{std::llround(1e9 / static_cast<f64>(effective_perf.present_hz))}
                : period;
        FixedTimestepClock fixed_clock(tick_seconds, FrameSchedule::catch_up_limit);
        FrameSchedule present_schedule(Clock::now(), present_period);
        auto last_present = Clock::now();
        Str line;
        u32 suppressed = 0u;
        while (!bridge.request_quit && !window.should_close()) {
            window.poll_events();
            if (options.offscreen) {
                if (!std::getline(std::cin, line)) break;
                step(parse_command(line));
                if (bridge.reset_bindings) {
                    bridge.reset_bindings = false;
                    reset_input_bindings();
                    save_input_bindings();
                    bridge.last_rebind_status = "Controls reset to defaults";
                    mod_overlay.reclaim(bridge.frame);
                    mod_overlay.invalidate();
                    late_input.clear();
                }
                if (pcm.is_open() && !pcm.flush()) throw std::runtime_error("PCM capture flush failed");
                print_frame();
                continue;
            }
            if (bridge.reset_bindings) {
                bridge.reset_bindings = false;
                reset_input_bindings();
                save_input_bindings();
                bridge.last_rebind_status = "Controls reset to defaults";
                mod_overlay.reclaim(bridge.frame);
                mod_overlay.invalidate();
                late_input.clear();
            }
            const bool rebinding = bridge.rebind_action_bit != 0u;
            if (rebinding) {
                if (const u32 sc = window.last_pressed_scancode(); sc != 0u) {
                    constexpr u32 kEscapeScancode = 41u;
                    if (sc == kEscapeScancode) {
                        bridge.last_rebind_status = "Rebind cancelled";
                    } else {
                        window.action_map().rebind_primary_key(bridge.rebind_action_bit, sc);
                        save_input_bindings();
                        bridge.last_rebind_status = "Bound to " + InputActionMap::scancode_name(sc);
                    }
                    bridge.rebind_action_bit = 0u;
                    mod_overlay.reclaim(bridge.frame);
                    mod_overlay.invalidate();
                    late_input.clear();
                }
            }
            if (rebinding || !window.has_focus()) late_input.clear();
            suppressed &= window.input_mask();
            if (rebinding) suppressed |= window.input_mask() | window.pressed_mask();
            const Vec2 stick = rebinding ? Vec2{} : window.analog_move();
            const u32 live_held = window.input_mask() & ~suppressed;
            u32 live_pressed = window.pressed_mask() & ~suppressed;
            if (effective_perf.mod_live_reload) {
                for (auto& watcher : mod_watchers) {
                    if (!watcher->poll_changes().empty()) live_pressed |= InputKeyReload;
                }
            }
            // Keep short taps until a simulation tick consumes them, including high refresh frames.
            late_input.publish(live_held, live_pressed, stick.x, stick.y);
            const auto size = window.framebuffer_size();
            if (size.x && size.y) {
                bridge.width = size.x;
                bridge.height = size.y;
                if (decoupled_present) {
                    const auto now = Clock::now();
                    const f64 elapsed = std::chrono::duration<f64>(now - last_present).count();
                    last_present = now;
                    const auto res = fixed_clock.advance(elapsed);
                    bridge.present_alpha = res.alpha;
                    if (res.sim_ticks > 0u) {
                        const auto latched = late_input.latch(true, {});
                        step({latched, res.sim_ticks, {}});
                    } else {
                        mod_overlay.reclaim(bridge.frame);
                        if (!media.playing_movie()) host.render_extract(bridge.present_alpha);
                        draw_mod_overlay();
                        if (!renderer.draw(bridge.frame, bridge.width, bridge.height, nullptr)) {
                            throw std::runtime_error("GPU draw failed");
                        }
                    }
                    (void)present_schedule.advance(Clock::now());
                    if (present_schedule.sleep_duration(Clock::now()).count() > 0) {
                        std::this_thread::sleep_until(present_schedule.deadline());
                    }
                    continue;
                }
                const auto ticks = schedule.advance(Clock::now());
                if (ticks) {
                    const auto latched = late_input.latch(true, {});
                    step({latched, ticks, {}});
                }
                if (schedule.sleep_duration(Clock::now()).count() > 0) {
                    std::this_thread::sleep_until(schedule.deadline());
                }
            } else {
                // Power-efficient OS-blocking wait while minimized/occluded (zero spin-wait).
                window.wait_event_timeout_ms(100);
                const auto after_wait = Clock::now();
                schedule = FrameSchedule(after_wait + period, period);
                present_schedule = FrameSchedule(after_wait + present_period, present_period);
                fixed_clock.reset();
                last_present = after_wait;
            }
        }
    }

private:
    void draw_mod_overlay() {
        if (!mod_overlay.is_open()) return;
        auto* mod_options = world.registry().ctx().find<ModOptions>();
        if (!mod_options) {
            mod_overlay.sync(nullptr);
            return;
        }
        mod_overlay.draw(bridge.frame, *mod_options, bridge.width, bridge.height);
    }

    void reset_input_bindings() {
        auto& bindings = window.action_map();
        bindings.reset_defaults();
        const auto* defaults = world.registry().ctx().find<InputDefaults>();
        if (defaults && !bindings.load_toml(defaults->bindings)) throw std::runtime_error("invalid game controls");
    }

    void load_input_bindings() {
        reset_input_bindings();
        const auto path = path_from_utf8(options.profile) / "input.toml";
        try {
            if (fs::exists(path)) {
                const auto text = foundation::host::read_file(path, 64u * 1024u);
                if (!window.action_map().load_toml(text)) {
                    ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, "invalid input.toml, using game defaults");
                }
            }
        } catch (const std::exception& e) {
            ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, Str("failed reading input.toml: ") + e.what());
        }
        bridge.action_binding_labels = window.action_map().summary_labels();
    }

    void save_input_bindings() {
        const auto path = path_from_utf8(options.profile) / "input.toml";
        try {
            foundation::host::replace_file(path, window.action_map().serialize_toml());
        } catch (const std::exception& e) {
            ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, Str("failed writing input.toml: ") + e.what());
        }
        bridge.action_binding_labels = window.action_map().summary_labels();
    }

    // The adapter outlives decoded content and media. The game host releases
    // its callbacks before the world and its registry are destroyed.
    DynLib adapter;
    engine::core::JobSystem jobs{2u};
    engine::vfs::AsyncVfs vfs{jobs};
    engine::core::AssetStore assets{vfs};
    engine::core::RngHub rng{0xB0F3'0001ULL};
    SimWorld world;
    Media media;
    ModOverlay mod_overlay;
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
    bool paused = false;
};
} // namespace

int main(int argc, char** argv) try {
    const auto options = parse_options(argc, argv);
    const Str prog = argc > 0 && argv[0] ? path_to_utf8(path_from_utf8(argv[0]).filename()) : Str{"openbof"};
    if (options.version) {
        std::cout << DEFAULT_WINDOW_TITLE << " " << DEFAULT_APP_VERSION << '\n';
        return 0;
    }
    if (options.help || options.help_all) {
        std::cout << "Usage: " << prog << " [options] [DISC]\n\n"
                  << "Options:\n"
                  << "  --disc PATH           Game disc image (.cue/.bin/.iso/.img), folder, or extracted disc\n"
                  << "  -h, --help            Show this help message and exit\n"
                  << "  --help-all            Show all options including dev/test flags\n"
                  << "  -V, --version         Show version information and exit\n"
                  << "  --fullscreen          Start in fullscreen mode\n"
                  << "  --windowed            Start in windowed mode (default)\n"
                  << "  --profile DIR         Keep saves and settings in this directory\n"
                  << "  --mod PATH            Load a pack directory or .pk4 (repeat for multiple packs)\n"
                  << "  --fast-forward N      Speed while holding Left Shift (2, 3 or 4, default 3)\n"
                  << "  --mute-audio          Mute all audio output\n"
                  << "  --standalone          Run --game FILE without a disc, adapter, or movie\n";
        if (options.help_all) {
            std::cout << "\nDisplay and content\n"
                      << "  --size WIDTHxHEIGHT   Initial window size (default 1280x720)\n"
                      << "  --config PATH         Configuration and fallback profile directory\n"
                      << "  --movie FILE          Opening video, 'disc' for bundled movie, or 'none'\n"
                      << "  --filter MODE         nearest (default), linear, sharp, cubic, crt or scale2x\n"
                      << "  --font FILE           Override shaping fallback font\n"
                      << "  --game FILE           Override game module shared library\n"
                      << "  --adapter FILE        Override content adapter shared library\n"
                      << "  --core FILE           Play disc through an external software core\n"
                      << "  --fluid               Enable high-Hz interpolation, late-latch input, and live mod reload\n"
                      << "  --present-hz N        Target presentation refresh rate in fluid mode (30..1000)\n"
                      << "  --vanilla             Force strict vanilla/deterministic mode (all fluidity toggles off)\n"
                      << "\nDiagnostics and replay\n"
                      << "  -v, --verbose         Enable verbose logging\n"
                      << "  -q, --quiet           Suppress non-error log output\n"
                      << "  --log-file PATH       Write log output to PATH\n"
                      << "  --log-level LEVEL     Set log level (error|warn|info|debug|trace)\n"
                      << "  --pcm-out FILE        Record signed 16-bit native stereo PCM before playback\n"
                      << "  --capture-only        Draw only requested offscreen captures while advancing every tick\n"
                      << "  --offscreen           Read frame commands from standard input\n";
        }
        return 0;
    }
    if (!engine::core::apply_log_filter(options.log_level)) {
        throw std::invalid_argument("invalid --log-level filter specification: " + options.log_level);
    }
    if (!options.log_file.empty()) {
        (void)engine::core::set_log_file(options.log_file);
        ENGINE_LOG_CH_INFO(engine::core::LogChannel::Engine,
                           "starting " + prog +
                               (options.standalone ? " standalone game=" + options.game : " disc=" + options.disc) +
                               " level=" + options.log_level);
    }
    Client client(options);
    client.open();
    try {
        client.run();
        client.close();
    } catch (const std::runtime_error& error) {
        client.report(error.what());
        engine::core::close_log_file();
        throw;
    }
    engine::core::close_log_file();
    return 0;
} catch (const std::exception& error) {
    std::cerr << "openbof: " << error.what() << '\n';
    return 1;
}
