#include "console/cdrom/disc.h"
#include "console/gpu/video.h"
#include "console/kernel/psyq_ext.h"
#include "console/pad_bits.h"
#include "game/descriptor.h"
#include "runtime/machine.h"
#include "sys/input.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>

extern "C" std::uint64_t transition_mine_digest(std::uint64_t hash, unsigned tick, unsigned seed);
extern "C" std::uint64_t transition_leader_digest(std::uint64_t hash);
extern "C" std::uint64_t transition_look_digest(std::uint64_t hash, unsigned tick);
extern "C" std::uint64_t transition_battle_digest(std::uint64_t hash, unsigned tick, unsigned seed);
extern "C" unsigned transition_title_state();
extern "C" unsigned transition_title_gate();

namespace {

bool verify_title(machine::Machine& session, bool start, const bof3::TitleSequence& title_sequence) {
    using Phase = bof3::TitleSequence::Phase;
    const auto& images = session.Images();
    const auto* title = images.Named("emi/etc/game/01");
    if (!title || images.IsInstalled(*title)) return false;

    // The USA new-game route waits 968 vertical blanks after the title overlay loads.
    bool audible = false;
    for (unsigned tick = 1; tick <= 1601; ++tick) {
        const auto step = session.RunVBlank({});
        if (!step.running || step.vsync != tick) return false;
        if (images.IsInstalled(*title) != (tick >= 633)) return false;
        const auto phase = tick < 844 ? Phase::Load : tick < 908 ? Phase::Mural : Phase::Banner;
        if (tick >= 633 && (transition_title_state() != static_cast<unsigned>(phase) || title_sequence.phase != phase ||
                            transition_title_gate() != (tick >= 844)))
            return false;
        if (images.IsInstalled(*title) && transition_title_gate() && transition_title_state() == 2) {
            audible |= std::ranges::any_of(session.Audio(), [](auto sample) { return sample != 0; });
        }
    }
    if (!audible || !session.Frame().display_on || !transition_title_gate() || transition_title_state() != 2)
        return false;

    const std::uint16_t buttons = start ? psx::PadBit::kStart : 0;
    for (unsigned tick = 0; tick < 12; ++tick) {
        if (!session.RunVBlank({.port1 = buttons}).running) return false;
    }
    if (transition_title_state() != (start ? 3u : 2u) || !transition_title_gate()) return false;
    if (start) return title_sequence.phase == Phase::Prompt && psx::StubHits().empty();

    // Original no-input trace. The scheduler dispatches title handlers every two VBlanks.
    for (unsigned tick = 1614; tick <= 3628; ++tick) {
        const auto step = session.RunVBlank({});
        const auto phase = tick < 1628   ? Phase::Banner
                           : tick < 3428 ? Phase::Prompt
                           : tick < 3628 ? Phase::Attract
                                         : Phase::Watch;
        if (!step.running || step.vsync != tick || title_sequence.phase != phase ||
            transition_title_state() != static_cast<unsigned>(phase) || transition_title_gate() != (tick < 3460))
            return false;
    }
    return psx::StubHits().empty();
}

// Replay dauna-exit.replay at original disc speed.
bool verify_mine(machine::Machine& session, const bof3::TitleChoice& choice, const bof3::NameEditor& editor,
                 const bof3::CampaignEntry& entry, const bof3::ScriptedBattle& battle, const bof3::CameraOrbit* look) {
    // Running FNV-1a of the pre-transfer USA trace from tick 1,900 through the mine exit request.
    struct Checkpoint {
        unsigned tick;
        std::uint64_t hash;
        std::uint64_t leader;
    };
    constexpr Checkpoint checkpoints[]{
        {1990, 0x97cb340b53114f79, 0x6af2226bfdc69914},  {2300, 0x266af455414dc2a9, 0xf1b8d8e0f0311864},
        {2416, 0xee0232e4bab58ed6, 0xd5f2337abb3601f0},  {2722, 0x9fd11f17bdd369ea, 0xd25ccfa91ecbb289},
        {3012, 0xeecbb6e6dbd2a4c1, 0x97af328a81574763},  {5686, 0xa5f97de0d4d22242, 0x18c67023b01f1e14},
        {7272, 0xea592d0485976c3d, 0x9387aca19f69c576},  {7632, 0x3c1a91f54b0b6dad, 0x3474477a5f9a9fce},
        {7824, 0xca452b32abf53db1, 0x6fc1e91e87eb567a},  {7947, 0x817d370780a9ef15, 0x50e59a9cd18fd375},
        {8386, 0x00743617eaded604, 0xadf1a9f53e1d76f7},  {8562, 0xf4027c38af0b5d43, 0x7332f3d70a3ed7c1},
        {12066, 0xa6171f5588bc2c28, 0x70173ec240a2b4fb}, {12238, 0xeb65b75a3c43558b, 0xfd8330db34269e95},
        {13534, 0x37b85a17d1a3a211, 0x7cbf34b52d0a6b6d}, {13754, 0x9213250611d0517f, 0x28c188fba44a9ef9},
        {15342, 0x586ca80ebe244cbc, 0x949a2563979f8212}, {15408, 0xe7c78c2b6c430052, 0x5af8d42b981cf5b5}};
    std::uint64_t digest = 14695981039346656037ull;
    std::uint64_t movement = digest;
    // Commands, damage, Breath and field returns. The second pair also
    // collapse together before the script advances from sub-step 12 to 13.
    struct BattleCheckpoint {
        unsigned tick;
        std::uint64_t hash;
    };
    constexpr BattleCheckpoint battles[]{
        {7568, 0xd6edb85ac4d8f9b0},  {7826, 0x8d44962b913298fd},  {7947, 0x0b0378c09214e8bc},
        {8334, 0x1181ae549d4c7925},  {8562, 0x54aa8a7e35cc37e0},  {12238, 0x7e179fcb837fff12},
        {12250, 0xb3a90e8b6845d32f}, {12706, 0x9d4c8173e4605931}, {12976, 0x438df324c640e0a3},
        {13062, 0x514ea0b8f03677d6}, {13064, 0x457383ed616892e9}, {13366, 0x62428d7a4f5b5b51},
        {13482, 0xa3d131cb6cf673d4}, {13754, 0x01447d07b111de05}};
    std::uint64_t combat_hash = digest;
    std::size_t next_battle = 0;
    std::uint64_t camera = digest;
    std::size_t next = 0;
    const auto hold = [&](unsigned ticks, std::uint16_t buttons = 0) {
        for (unsigned tick = 0; tick < ticks; ++tick) {
            if (!session.RunVBlank({.port1 = buttons}).running) return false;
            const auto time = session.VSync();
            if (time < 1900) continue;
            const auto seed = psx::ActiveConsole()->events.RandSeed();
            digest = transition_mine_digest(digest, time, seed);
            combat_hash = transition_battle_digest(combat_hash, time, seed);
            if (next_battle < std::size(battles) && time == battles[next_battle].tick) {
                if (combat_hash != battles[next_battle].hash) {
                    std::cerr << "Battle diverged by tick " << time << ", got " << std::hex << combat_hash
                              << ", expected " << battles[next_battle].hash << '\n';
                    return false;
                }
                ++next_battle;
            }
            // The world changes phase between cumulative hash checkpoints.
            using Phase = bof3::ScriptedBattle::Phase;
            if (((time == 7272 || time == 7274) && (battle.phase != Phase::Entering || battle.encounter != 1)) ||
                (time == 7947 && battle.phase != Phase::Breath) || (time == 8386 && battle.phase != Phase::Cleared) ||
                (time == 12068 && (battle.phase != Phase::Entering || battle.encounter != 4)) ||
                (time == 12250 && battle.phase != Phase::Dragon) || (time == 13062 && battle.phase != Phase::Casting) ||
                (time == 13064 && battle.phase != Phase::Breath) ||
                (time == 13534 &&
                 (battle.phase != Phase::Cleared || battle.resume.step != 6 || battle.resume.sub_step != 13))) {
                std::cerr << "Scripted battle at tick " << time << ", encounter " << battle.encounter << ", phase "
                          << static_cast<unsigned>(battle.phase) << '\n';
                return false;
            }
            movement = transition_leader_digest(movement);
            if (look && time >= 8562) camera = transition_look_digest(camera, time);
            if (next < std::size(checkpoints) && time == checkpoints[next].tick) {
                if (digest != checkpoints[next].hash) {
                    std::cerr << "Mine state diverged by tick " << time << ", got " << std::hex << digest
                              << ", expected " << checkpoints[next].hash << '\n';
                    return false;
                }
                if (movement != checkpoints[next].leader) {
                    std::cerr << "Leader movement diverged by tick " << time << ", got " << std::hex << movement
                              << ", expected " << checkpoints[next].leader << '\n';
                    return false;
                }
                ++next;
            }
        }
        return true;
    };
    const auto loaded_at = [&](const char* name, unsigned expected) {
        const auto* image = session.Images().Named(name);
        if (!image) return false;
        while (session.VSync() < expected && !session.Images().IsInstalled(*image)) {
            if (!hold(1)) return false;
        }
        std::cout << name << " tick=" << session.VSync() << " expected=" << expected
                  << " installed=" << session.Images().IsInstalled(*image) << '\n';
        return session.VSync() == expected && session.Images().IsInstalled(*image);
    };
    using psx::PadBit::kCross;
    using psx::PadBit::kStart;
    constexpr auto diagonal = psx::PadBit::kRight | psx::PadBit::kDown;
    const auto confirm_twice = [&](std::uint16_t held = 0) {
        return hold(16, held | kCross) && hold(34, held) && hold(16, held | kCross);
    };
    if (!loaded_at("emi/etc/game/01", 633) || !hold(253) || !hold(30, kStart) || !hold(270) || !hold(30, kStart) ||
        !loaded_at("emi/etc/start/09", 1328) || !hold(467))
        return false;
    if (choice.phase != bof3::TitleChoice::Phase::Pick || !choice.new_game || choice.has_save) return false;
    if (!hold(30, kCross) || !hold(130) || choice.phase != bof3::TitleChoice::Phase::Fade || editor.draft.empty() ||
        !hold(30, kStart))
        return false;
    const bool summoned = hold(250) && hold(30, kCross) && loaded_at("emi/world00/area024/14", 2606) &&
                          entry.phase == bof3::CampaignEntry::Phase::Requested && hold(81) && hold(30, kCross) &&
                          hold(270) && hold(30, kCross) && hold(3970) && hold(16, kCross) && hold(184) &&
                          loaded_at("emi/boss/boss001/13", 7446) && hold(65) && confirm_twice() &&
                          loaded_at("emi/bmagic/magic120/03", 7947);
    if (!summoned) return false;
    if (look) {
        // Original field return at 8562. View engages at 8662, starts easing at 8756
        // and restores field control at 8788. Compare all 289 ticks including idle.
        constexpr auto view = psx::PadBit::kR1 | psx::PadBit::kUp | psx::PadBit::kLeft;
        if (!hold(615) || !hold(192, view) || look->pitch != -440.0 / 4096 || look->yaw != 160.0 / 4096 || !hold(96))
            return false;
        std::cout << "Field camera tick=" << session.VSync() << " digest=" << std::hex << camera << '\n';
        return camera == 0x700443f8f62368bb && look->from_left && look->pitch == -682.0 / 4096 &&
               look->yaw == 512.0 / 4096 && psx::StubHits().empty();
    }
    return hold(1200) && hold(140, psx::PadBit::kDown) && hold(180, diagonal) &&
           hold(280, psx::PadBit::kUp | psx::PadBit::kRight) && hold(400, diagonal) && hold(750) && hold(16, kCross) &&
           hold(134) && hold(16, kCross) && hold(84) && confirm_twice() && hold(334) && hold(350, diagonal) &&
           confirm_twice(diagonal) && hold(234, diagonal) && loaded_at("emi/boss/boss004/13", 12238) && hold(415) &&
           confirm_twice(diagonal) && hold(284, diagonal) && hold(1500) && hold(700, diagonal) &&
           hold(205, psx::PadBit::kDown | psx::PadBit::kLeft) && session.VSync() == 15408 &&
           next == std::size(checkpoints) && next_battle == std::size(battles) && psx::StubHits().empty();
}

} // namespace

#ifdef BOF3_TEST_RASTER
bool verify_raster();
#endif

int main(int argc, char** argv) {
#ifdef BOF3_TEST_RASTER
    if (argc == 2 && std::string_view(argv[1]) == "raster") return verify_raster() ? 0 : 1;
#endif
    const char* path = std::getenv("BOF3_DISC");
    if (!path || !*path || argc != 2) {
        std::cerr << "Set BOF3_DISC to the USA disc image or directory and pass idle, start, mine or look\n";
        return 2;
    }
    const std::string_view input = argv[1];
    if (input != "idle" && input != "start" && input != "mine" && input != "look") return 2;
    const auto& game = game::GameDescriptor();
    game.set_vanilla_mode(true);
    auto disc = psx::LocateDisc(path, {}, game.boot_exe, game.catalog);
    if (!disc || !psx::VerifyDisc(*disc, game.serial, game.boot_exe).ok) {
        std::cerr << "Expected the USA disc\n";
        return 1;
    }
    auto video = psx::MakeHeadlessVideo();
    if (!video) return 1;
    bof3::InputRepeat repeat;
    bof3::TitleSequence title;
    auto controls = repeat.controls();
    controls.title = &title;
    bof3::TitleChoice choice;
    bof3::NameEditor editor;
    bof3::ConfigMenu config;
    controls.choice = &choice;
    controls.editor = &editor;
    controls.config = &config;
    bof3::CageEscape cage;
    controls.cage = &cage;
    bof3::CameraOrbit orbit;
    controls.orbit = &orbit;
    const bof3::ChapterFlow chapters;
    controls.chapters = &chapters;
    bof3::CampaignEntry entry;
    controls.entry = &entry;
    bof3::MineTriggers mine;
    controls.mine = &mine;
    const bof3::WoodsTriggers woods;
    controls.woods = &woods;
    const bof3::FieldControls field;
    controls.field = &field;
    const bof3::CombatFormulas combat;
    controls.combat = &combat;
    bof3::ScriptedBattle battle;
    controls.battle = &battle;
    bof3::CedarScene cedar;
    controls.cedar = &cedar;
    bof3::WhelpScene whelp;
    controls.whelp = &whelp;
    auto session = machine::Machine::Create(*disc, game, *video);
    if (!session) return 1;
    psx::ActiveConsole()->controls = &controls;
    if (input == "mine" || input == "look")
        return verify_mine(*session, choice, editor, entry, battle, input == "look" ? &orbit : nullptr) ? 0 : 1;
    const bool passed = verify_title(*session, input == "start", title);
    std::cout << input << " tick=" << session->VSync() << " title=" << transition_title_state()
              << " gate=" << transition_title_gate() << " stubs=" << psx::StubHits().size() << '\n';
    return passed ? 0 : 1;
}
