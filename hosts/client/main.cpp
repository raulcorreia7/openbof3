#include <engine/core/log/log.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/dynlib.hpp>

#include "app/client.hpp"
#include "app/client_replay.hpp"
#include "app/dev_script_runner.hpp"
#include "app/options.hpp"

#include <iostream>
#include <stdexcept>

using namespace client;
using core::PathFromUtf8;
using core::PathToUtf8;

namespace {

int RunCookPack(const Options& options) {
    Str resolved = platform::os::ResolveModulePath(options.adapter);
    if (resolved.empty()) resolved = options.adapter;
    platform::os::DynLib adapter;
    if (!adapter.Open(resolved)) {
        throw std::runtime_error("cannot open content adapter " + options.adapter);
    }
    using CookZipFn = bool (*)(cstr, const cstr*, usize, cstr, char*, usize);
    const auto cook_c11 = reinterpret_cast<CookZipFn>(adapter.Symbol("engine_adapter_cook_zip"));
    if (!cook_c11) {
        throw std::runtime_error("content adapter does not export engine_adapter_cook_zip");
    }
    std::vector<cstr> mod_ptrs;
    mod_ptrs.reserve(options.mods.size());
    for (const auto& m : options.mods) mod_ptrs.push_back(m.c_str());
    constexpr usize kErrorBufBytes = 512u;
    char err_buf[kErrorBufBytes]{};
    if (!cook_c11(options.disc.c_str(), mod_ptrs.empty() ? nullptr : mod_ptrs.data(), mod_ptrs.size(),
                  options.cook_pack.c_str(), err_buf, sizeof(err_buf))) {
        throw std::runtime_error("pack cooking failed: " + Str{err_buf});
    }
    std::cout << "Cooked pack: " << options.cook_pack << '\n';
    return 0;
}

void PrintClientUsage(StrView prog, bool show_all) {
    std::cout << "Usage: " << prog << " [options] [DISC]\n\n"
              << "Options:\n"
              << "  --disc PATH           Game disc image (.cue/.bin/.iso/.img), folder, or extracted disc\n"
              << "  --save-dir DIR        Keep saves and settings in DIR (alias: --profile)\n"
              << "  --renderer MODE       Graphics backend: auto (default), vulkan, metal, d3d12, software\n"
              << "  --widescreen MODE     Widescreen framing: auto, on, off, 4:3, 16:10, 16:9, 21:9, 32:9\n"
              << "  --preset MODE         Visual preset: classic, balanced, hd2d, diorama, or handheld\n"
              << "  --difficulty MODE     Scaling preset: off, classic, balanced, dynamic, challenge, overdrive\n"
              << "  --dragon-tier N       Dragon Tier world scaling level (0..20)\n"
              << "  --fps N               Target presentation frame rate (30..1000, alias: --present-hz)\n"
              << "  --vsync MODE          Vertical sync: adaptive (default), on, or off\n"
              << "  --scale MODE          Output scaling: fit (default), integer, or fill\n"
              << "  --fullscreen          Start in fullscreen mode\n"
              << "  --windowed            Start in windowed mode (default)\n"
              << "  --mute                Mute all audio output (alias: --mute-audio)\n"
              << "  --diorama             Enable opt-in Diorama depth/lighting details\n"
              << "  --reduced-motion      Suppress camera shake and depth-of-field motion\n"
              << "  --flash-reduction     Clamp high-intensity bloom and exposure flashes\n"
              << "  --vanilla             Force strict vanilla/deterministic mode\n"
              << "  --pack PATH           Mount a cooked base pack directory or .zip (repeatable)\n"
              << "  --mod PATH            Load a mod pack directory or .zip (repeatable)\n"
              << "  -h, --help            Show this help message and exit\n"
              << "  --help-all            Show all options including developer and test flags\n"
              << "  -V, --version         Show version information and exit\n";
    if (!show_all) return;
    std::cout << "\nDisplay and content\n"
              << "  --size WIDTHxHEIGHT   Initial window size (default 1280x720)\n"
              << "  --aspect MODE         World framing: auto (default), 4:3, 16:10, 16:9, 21:9, 32:9\n"
              << "  --internal-res MODE   Internal resolution: native (default), 1x..8x, or WIDTHxHEIGHT\n"
              << "  --config PATH         Configuration and fallback profile directory\n"
              << "  --movie FILE          Opening video, 'disc' for bundled movie, or 'none'\n"
              << "  --filter MODE         nearest (default), linear, sharp, cubic, crt or scale2x\n"
              << "  --font FILE           Override shaping fallback font\n"
              << "  --ui-backend MODE     Override the game default with overlay or document\n"
              << "  --precision MODE      Coordinate/angle precision: retail (default) or modern\n"
              << "  --fast-forward N      Turbo speed for Tab or L3 (2, 3 or 4, default 3)\n"
              << "  --cook-pack FILE      Cook --disc assets into a .zip pack and exit\n"
              << "  --standalone          Run --game FILE without a disc, adapter, or movie\n"
              << "  --game FILE           Override game module shared library\n"
              << "  --adapter FILE        Override content adapter shared library\n"
              << "  --provider LIB=SRC    Mount an optional C11 mount provider shared library (repeatable)\n"
              << "  --fluid               Enable high-Hz interpolation and late-latch input\n"
              << "\nReplay, verification and crash reproduction\n"
              << "  --input FILE          Play deterministic route/replay script from FILE\n"
              << "  --record-input FILE   Record canonical inputs to replay script FILE\n"
              << "  --frames N            Stop after executing N ticks\n"
              << "  --mcr FILE            Mount/import a 128 KiB memory card image at startup\n"
              << "  --load-save FILE      Load a save file (.obsv/.obws/.mcr) at startup\n"
              << "  --load-snapshot FILE  Restore a runtime snapshot (.obsv) at startup\n"
              << "  --save-snapshot FILE  Write a runtime snapshot (.obsv) on clean exit\n"
              << "  --digest-log FILE     Write per-tick oracle NDJSON digests to FILE\n"
              << "  --compare-golden FILE Diff per-tick oracle digests against golden NDJSON FILE\n"
              << "  --crash-dir DIR       Write self-reproducing crash bundles into DIR\n"
              << "  --replay-crash DIR    Deterministically replay a dumped crash bundle from DIR\n"
              << "\nDeveloper and diagnostics\n"
              << "  --dev-mode            Enable developer workbench (F10), inspector (Ctrl+F11), console (`), and "
                 "live hot-reload\n"
              << "  --editor              Start with 4-dock in-engine Editor Workspace (Ctrl+F12, implies --dev-mode)\n"
              << "  --hot-reload          Watch the game, UI, mods and shaders (Ctrl+F6 content, Ctrl+F7 game)\n"
              << "  --watch-game DIR      Rebuild the active Ninja game target on source edits\n"
              << "  --shader-dir DIR      Load Slang and GLSL shader overrides from DIR\n"
              << "  --asset-dir DIR       Watch asset directory DIR and invalidate resident assets (repeatable)\n"
              << "  --ui-document PATH    Load an overlay HUD document (implies document overlay backend)\n"
              << "  --rewind-frames N     Keep up to N zstd-compressed world snapshots for rewind (0..3600)\n"
              << "  --trace-file PATH     Write performance trace output to PATH\n"
              << "  --frametime-log PATH  Write per-frame timing samples to PATH\n"
              << "  --gpu-debug           Enable GPU API validation and debug markers\n"
              << "  --update-dir DIR      Override local update staging directory\n"
              << "  -v, --verbose         Enable verbose logging\n"
              << "  -q, --quiet           Suppress non-error log output\n"
              << "  --log-file PATH       Write log output to PATH\n"
              << "  --log-level LEVEL     Set log level (error|warn|info|debug|trace)\n"
              << "  --pcm-out FILE        Record signed 16-bit native stereo PCM before playback\n"
              << "  --capture-only        Draw only requested offscreen captures while advancing every tick\n"
              << "  --dev-script PATH     Run line/JSON/NDJSON DevRoom automation script\n"
              << "  --dev-ipc             Interactive NDJSON DevRoom IPC over stdin/stdout\n"
              << "  --dev-report PATH     Write structured JSON report for --dev-script/--dev-ipc\n"
              << "  --offscreen           Read frame commands from standard input\n";
}

} // namespace

int main(int argc, char** argv) try {
    const auto options = ParseOptions(argc, argv);
    const Str prog = argc > 0 && argv[0] ? PathToUtf8(PathFromUtf8(argv[0]).filename()) : Str{"host_desktop"};
    SetClientExecutablePath(prog);
    if (options.version) {
        std::cout << DEFAULT_WINDOW_TITLE << " " << DEFAULT_APP_VERSION << '\n';
        return 0;
    }
    if (options.help || options.help_all) {
        PrintClientUsage(prog, options.help_all);
        return 0;
    }
    if (!options.cook_pack.empty()) {
        return RunCookPack(options);
    }
    if (!core::ApplyLogFilter(options.log_level)) {
        throw std::invalid_argument("invalid --log-level filter specification: " + options.log_level);
    }
    if (!options.log_file.empty()) {
        (void)core::SetLogFile(options.log_file);
        ENGINE_LOG_CH_INFO(core::LogChannel::Engine,
                           "starting " + prog +
                               (options.standalone ? " standalone game=" + options.game : " disc=" + options.disc) +
                               " level=" + options.log_level);
    }
    InstallClientCrashHandlers(options);
    Client client(options);
    client.Open();
    try {
        client.Run();
        client.Close();
    } catch (const std::runtime_error& error) {
        (void)DumpClientCrashBundle(client, error.what());
        UninstallClientCrashHandlers();
        core::CloseLogFile();
        throw;
    }
    UninstallClientCrashHandlers();
    core::CloseLogFile();
    const int replay_rc = TakeClientReplayExitCode();
    const int dev_rc = TakeClientDevRunnerExitCode();
    return (replay_rc != 0 || dev_rc != 0) ? 1 : 0;
} catch (const std::exception& error) {
    UninstallClientCrashHandlers();
    std::cerr << "engine: " << error.what() << '\n';
    return 1;
}
