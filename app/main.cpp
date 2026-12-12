#include "game/game.hpp"
#include <engine/pack.hpp>
#ifdef REBORN_DESKTOP
#include "ui/play.hpp"
#endif
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace reborn::app {
namespace {
namespace fs = std::filesystem;

void verify(const content::data::Campaign& campaign, Action choice) {
    auto state = start(campaign);
    auto act = [&](Action action) { step(campaign, state, action); };
    for (std::size_t chapter = 0; chapter < campaign.chapters.size(); ++chapter) {
        if (state.phase != Phase::Field || state.chapter != static_cast<int>(chapter))
            throw std::runtime_error("unexpected route start");
        for (int i = 0; i < 3; ++i) act(Action::Right);
        act(Action::Interact);
        if (state.phase != Phase::Shop) throw std::runtime_error("shop unavailable");
        act(Action::Primary);
        act(Action::Secondary);
        for (int i = 0; i < 6; ++i) act(Action::Right);
        act(Action::Interact);
        if (state.phase != Phase::Battle) throw std::runtime_error("encounter unavailable");
        const auto checkpoint = save(campaign, state);
        state = load(campaign, checkpoint);
        if (save(campaign, state) != checkpoint) throw std::runtime_error("save changed on reload");
        for (int turn = 0; turn < 100 && state.phase == Phase::Battle; ++turn) {
            if (state.hp <= campaign.chapters[chapter].power && state.tonics > 0) act(Action::Tonic);
            else act(state.charge == 2 ? Action::Secondary : Action::Primary);
        }
        if (state.phase != Phase::Choice) throw std::runtime_error("battle failed at " + campaign.chapters[chapter].place);
        act(choice);
        if (state.phase != Phase::Result) throw std::runtime_error("missing chapter result");
        act(Action::Interact);
    }
    if (state.phase != Phase::Ending) throw std::runtime_error("missing ending");
    std::cout << campaign.id << " / " << campaign.chapters.size() << " chapters / score " << state.score << '\n';
}

struct Options {
    fs::path pack, save_dir, screenshot;
    bool verify = false, reduced_motion = false;
};

Options options(int argc, char** argv) {
    Options opts;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "--verify") opts.verify = true;
        else if (flag == "--reduced-motion") opts.reduced_motion = true;
        else if (flag == "--pack" && i + 1 < argc) opts.pack = argv[++i];
        else if (flag == "--saves" && i + 1 < argc) opts.save_dir = argv[++i];
        else if (flag == "--screenshot" && i + 1 < argc) opts.screenshot = argv[++i];
        else throw std::runtime_error("unknown or incomplete option " + std::string(flag));
    }
    if (opts.pack.empty()) throw std::runtime_error("choose a campaign with --pack PATH");
    if (opts.save_dir.empty()) {
        if (auto* home = std::getenv("HOME")) opts.save_dir = fs::path(home) / ".local/share/reborn";
        else opts.save_dir = "saves";
    }
    return opts;
}
}

}

int main(int argc, char** argv) try {
    using namespace reborn::app;
    if (argc == 1 || std::string_view(argv[1]) == "--help") {
        std::cout << "Play an original RPG campaign from a directory or PK4.\n"
                     "reborn --pack PATH [--verify] [--saves DIR] [--screenshot FILE.bmp] [--reduced-motion]\n"
                     "Example: reborn --pack packs/tideglass.pk4 --verify\n";
        return argc == 1 ? 2 : 0;
    }
    auto opts = options(argc, argv);
    const auto campaign = content::data::parse_campaign(engine::read_resource(opts.pack, "campaign.json"));
    if (opts.verify) {
        verify(campaign, reborn::Action::Primary);
        verify(campaign, reborn::Action::Secondary);
        return 0;
    }
#ifdef REBORN_DESKTOP
    reborn::ui::play(campaign, opts.save_dir, opts.screenshot, opts.reduced_motion);
#else
    throw std::runtime_error("headless build requires --verify");
#endif
} catch (const std::exception& error) {
    std::cerr << "reborn: " << error.what() << '\n';
    return 1;
}
