#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include "media.hpp"
#include "renderer.hpp"
#include "retro.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <thread>

namespace {
using namespace engine::client;
using namespace engine::sim;
using engine::core::DynLib;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

struct Options {
    Str game = DEFAULT_GAME_PATH;
    Str adapter = DEFAULT_ADAPTER_PATH;
    Str source, profile, mod, movie, font, core;
    UVec2 size{1280, 720};
    bool offscreen = false;
    bool help = false;
};

Options parse_options(int argc, char** argv) {
    Options opts;
    if (const auto* path = std::getenv(DEFAULT_CONTENT_ENV)) opts.source = path;
    for (int i = 1; i < argc; ++i) {
        const StrView flag(argv[i]);
        if (flag == "--help" || flag == "-h") {
            opts.help = true;
            return opts;
        }
        if (flag == "--offscreen") {
            opts.offscreen = true;
            continue;
        }
        if (++i == argc) throw std::invalid_argument("missing value for " + Str(flag));
        if (flag == "--size") {
            std::istringstream dims{argv[i]};
            char separator = 0;
            if (!(dims >> opts.size.x >> separator >> opts.size.y) || separator != 'x' || !dims.eof() || !opts.size.x ||
                !opts.size.y || static_cast<u64>(opts.size.x) * opts.size.y > std::numeric_limits<u32>::max() / 4) {
                throw std::invalid_argument("expected --size WIDTHxHEIGHT");
            }
        } else if (flag == "--game")
            opts.game = argv[i];
        else if (flag == "--core")
            opts.core = argv[i];
        else if (flag == "--adapter")
            opts.adapter = argv[i];
        else if (flag == "--source")
            opts.source = argv[i];
        else if (flag == "--profile")
            opts.profile = argv[i];
        else if (flag == "--mod")
            opts.mod = argv[i];
        else if (flag == "--movie")
            opts.movie = argv[i];
        else if (flag == "--font")
            opts.font = argv[i];
        else
            throw std::invalid_argument("unknown option " + Str(flag));
    }
    if (!opts.core.empty() && (opts.source.empty() || !opts.movie.empty() || !opts.mod.empty()))
        throw std::invalid_argument("--core requires a disc source and is incompatible with --movie and --mod");
    if (opts.profile.empty()) {
        const char* home = std::getenv("HOME");
        if (!home) throw std::invalid_argument("specify --profile DIRECTORY");
        opts.profile = (fs::path{home} / ".local/share" / fs::path(opts.game).stem()).string();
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
                                                       {"save", InputKeySave},
                                                       {"load", InputKeyLoad},
                                                       {"reload", InputKeyReload},
                                                       {"module", InputKeyReloadGame},
                                                       {"rewind", InputKeyRewind},
                                                       {DEFAULT_AUX_NORTH, InputKeyAuxNorth},
                                                       {"action", InputKeyAction},
                                                       {"leader", InputKeyLeader},
                                                       {DEFAULT_AUX_WEST, InputKeyAuxWest},
                                                       {"share", InputKeyShare},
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
        : options(opts), bridge(world.registry().ctx().emplace<HostBridge>()), host(world) {}

    void open() {
        fs::create_directories(options.profile);
        bridge.width = options.size.x;
        bridge.height = options.size.y;
        bridge.profile_dir = options.profile;
        bridge.mod_path = options.mod;
        if (options.core.empty()) open_game();
        if (!window.initialize({DEFAULT_WINDOW_TITLE, bridge.width, bridge.height, false}))
            throw std::runtime_error("window creation failed");
        if (!renderer.open(options.offscreen ? nullptr : window.native_window(),
                           options.font.empty() ? nullptr : options.font.c_str()))
            throw std::runtime_error("graphics initialization failed");
        if (!options.core.empty()) {
            retro.emplace().open(options.core, options.source, options.profile);
            return;
        }
        const auto* movie = options.offscreen && options.movie.empty() ? "none" : options.movie.c_str();
        if (!media.open(adapter, options.source.empty() ? nullptr : options.source.c_str(), *movie ? movie : nullptr,
                        &bridge.media_names))
            throw std::runtime_error("media initialization failed");
    }

    void open_game() {
        if (!options.source.empty()) {
            if (!adapter.open(options.adapter))
                throw std::runtime_error("cannot open content adapter " + options.adapter);
            const auto load = reinterpret_cast<LoadContent>(adapter.symbol("engine_load_content"));
            Str error;
            if (!load || !load(options.source.c_str(), &bridge.content, &error))
                throw std::runtime_error("cannot load content: " + error);
        }
        if (!host.load_dynamic(options.game))
            throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
    }

    void report(StrView reason) const {
        engine::core::CrashReportInput data;
        data.app_name = fs::path(options.game).stem().string();
        data.reason = reason;
        data.summary_title = bridge.frame.active_mode;
        data.raw_log = bridge.frame.status_banner;
        data.private_roots = {options.profile};
        const auto result = engine::core::create_crash_bundle((fs::path(options.profile) / "reports").string(), data);
        if (!result) throw std::runtime_error(result.error());
        std::cerr << "Diagnostic bundle " << result->share_zip_path << '\n';
    }

    void step(Command cmd) {
        if ((cmd.input.pressed_mask & InputKeyReloadGame) && bridge.frame.reload_safe &&
            !host.reload_dynamic(options.game))
            throw std::runtime_error("game module reload failed");
        if (cmd.input.pressed_mask & InputKeyShare) {
            report("Player diagnostic");
            ++shares;
        }
        if (cmd.input.pressed_mask & InputKeyEscape) cmd.input.pressed_mask |= InputKeyCancel;
        constexpr f64 dt = FrameSchedule::seconds;
        for (u32 i = 0; i < cmd.frames; ++i) {
            if (media.should_skip(cmd.input)) {
                media.skip_movie();
                cmd.input = {};
            }
            bridge.input = media.playing_movie() ? InputSnapshot{} : cmd.input;
            if (retro) {
                retro->tick(bridge);
            } else {
                host.tick(dt);
                media.update(bridge.frame, dt, bridge.width, bridge.height);
            }
            cmd.input.pressed_mask = 0;
            // Offscreen scripts exercise each draw. A delayed window presents the latest tick.
            if (bridge.request_quit) break;
            if ((!options.offscreen || retro) && i + 1 != cmd.frames) continue;
            if (!renderer.draw(bridge.frame, bridge.width, bridge.height,
                               i + 1 == cmd.frames && !cmd.capture.empty() ? cmd.capture.c_str() : nullptr))
                throw std::runtime_error("GPU draw or capture failed");
        }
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

    void run() {
        auto period = FrameSchedule::interval;
        if (retro) {
            const auto rate = retro->fps();
            if (!std::isfinite(rate) || rate < 1 || rate > 1000) throw std::runtime_error("invalid core frame rate");
            period = std::chrono::nanoseconds{std::llround(1e9 / rate)};
        }
        FrameSchedule schedule(Clock::now(), period);
        Str line;
        while (!bridge.request_quit && !window.should_close()) {
            window.poll_events();
            if (options.offscreen) {
                if (!std::getline(std::cin, line)) break;
                step(parse_command(line));
                print_frame();
                continue;
            }
            const auto size = window.framebuffer_size();
            if (size.x && size.y) {
                bridge.width = size.x;
                bridge.height = size.y;
                const auto ticks = schedule.advance(Clock::now());
                if (ticks) step({{window.input_mask(), window.pressed_mask()}, ticks, {}});
            } else {
                schedule = FrameSchedule(Clock::now() + period, period);
            }
            std::this_thread::sleep_until(schedule.deadline());
        }
    }

private:
    // The adapter outlives decoded content and media. The game host releases
    // its callbacks before the world and its registry are destroyed.
    DynLib adapter;
    SimWorld world;
    Media media;
    const Options& options;
    HostBridge& bridge;
    GameHost host;
    SdlWindowPlatform window;
    Renderer renderer;
    Opt<Retro> retro;
    u64 shares = 0;
};
} // namespace

int main(int argc, char** argv) try {
    const auto options = parse_options(argc, argv);
    if (options.help) {
        std::cout << DEFAULT_WINDOW_TITLE << "  " << argv[0]
                  << " [options]\n"
                     "  --source FILE       Disc image (default from " DEFAULT_CONTENT_ENV ")\n"
                     "  --profile DIR       Saves and settings\n"
                     "  --size WIDTHxHEIGHT Initial window size\n"
                     "  --font FILE         Fallback font\n"
                     "  --mod DIR           Load a mod pack\n"
                     "  --movie FILE        Opening video, disc for the bundled movie, or none\n"
                     "  --game FILE         Game module\n"
                     "  --adapter FILE      Content adapter\n"
                     "  --core FILE         Play disc through a software core\n"
                     "  --offscreen         Read frame commands from standard input\n";
        return 0;
    }
    Client client(options);
    client.open();
    try {
        client.run();
    } catch (const std::runtime_error& error) {
        client.report(error.what());
        throw;
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "client: " << error.what() << '\n';
    return 1;
}
