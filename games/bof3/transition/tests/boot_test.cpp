#include <bof3/session_controls.hpp>
#include <bof3/types.hpp>

#include "base/endian.h"
#include "battle_members_fixture.hpp"
#include "console/cdrom/disc.h"
#include "console/gpu/video.h"
#include "console/kernel/psyq_ext.h"
#include "console/pad_bits.h"
#include "disc_access.hpp"
#include "game/descriptor.h"
#include "game/emi.h"
#include "motion_fixture.hpp"
#include "runtime/machine.h"
#include "scene_step.hpp"
#include "session_actor_turn.h"
#include "sys/input.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

extern "C" bof3::u64 transition_mine_digest(bof3::u64 hash, bof3::u32 tick, bof3::u32 seed);
extern "C" bof3::u64 transition_leader_digest(bof3::u64 hash);
extern "C" bof3::u64 transition_look_digest(bof3::u64 hash, bof3::u32 tick);
extern "C" bof3::u64 transition_battle_digest(bof3::u64 hash, bof3::u32 tick, bof3::u32 seed);
extern "C" bof3::u32 transition_title_state();
extern "C" bof3::u32 transition_title_gate();

namespace {

// A missing native ID can link cleanly but prevents activation when its archive loads.
bool verify_image_ids(psx::IDiscSource& disc, const machine::Game& game) {
    std::vector<game::EmiTocEntry> entries;
    bof3::usize verified = 0;
    for (const auto& image : game.overlays) {
        const std::string_view id{image.disc_id};
        const auto separator = id.rfind('#');
        if (id == game.boot_exe) continue;
        if (separator == id.npos) return false;
        const auto number = id.substr(separator + 1);
        bof3::usize index = 0;
        const auto [end, error] = std::from_chars(number.begin(), number.end(), index);
        if (error != std::errc{} || end != number.end()) return false;
        const auto archive = disc.ReadFile(id.substr(0, separator));
        if (!archive || !game::ParseEmiToc(*archive, entries) || index >= entries.size()) return false;
        const auto& entry = entries[index];
        if (entry.size < sizeof(bof3::u32) || image.first_word != entry.first_word ||
            core::TryReadLe32(*archive, entry.data_offset) != image.first_word) {
            std::cerr << "Native image identifier disagrees with " << id << '\n';
            return false;
        }
        ++verified;
    }
    std::cout << verified << " native image identifiers checked against the USA archive tables and payloads\n";
    return verified == 424;
}

bool verify_title(machine::Machine& session, bool start, const bof3::TitleSequence& title_sequence) {
    using Phase = bof3::TitleSequence::Phase;
    const auto& images = session.Images();
    const auto* title = images.Named("emi/etc/game/01");
    if (!title || images.IsInstalled(*title)) return false;

    // The USA new-game route waits 968 vertical blanks after the title overlay loads.
    bool audible = false;
    for (bof3::u32 tick = 1; tick <= 1601; ++tick) {
        const auto step = bof3::transition::run_frame(session, {});
        if (!step.running || step.vsync != tick) return false;
        if (images.IsInstalled(*title) != (tick >= 633)) return false;
        const auto phase = tick < 844 ? Phase::Load : tick < 908 ? Phase::Mural : Phase::Banner;
        if (tick >= 633 && (transition_title_state() != static_cast<bof3::u32>(phase) ||
                            title_sequence.phase != phase || transition_title_gate() != (tick >= 844)))
            return false;
        if (images.IsInstalled(*title) && transition_title_gate() && transition_title_state() == 2) {
            audible |= std::ranges::any_of(session.Audio(), [](auto sample) { return sample != 0; });
        }
    }
    if (!audible || !session.Frame().display_on || !transition_title_gate() || transition_title_state() != 2)
        return false;

    const bof3::u16 buttons = start ? psx::PadBit::kStart : 0;
    for (bof3::u32 tick = 0; tick < 12; ++tick) {
        if (!bof3::transition::run_frame(session, {.port1 = buttons}).running) return false;
    }
    if (transition_title_state() != (start ? 3u : 2u) || !transition_title_gate()) return false;
    if (start) return title_sequence.phase == Phase::Prompt && psx::StubHits().empty();

    // Original no-input trace. The scheduler dispatches title handlers every two VBlanks.
    for (bof3::u32 tick = 1614; tick <= 3628; ++tick) {
        const auto step = bof3::transition::run_frame(session, {});
        const auto phase = tick < 1628   ? Phase::Banner
                           : tick < 3428 ? Phase::Prompt
                           : tick < 3628 ? Phase::Attract
                                         : Phase::Watch;
        if (!step.running || step.vsync != tick || title_sequence.phase != phase ||
            transition_title_state() != static_cast<bof3::u32>(phase) || transition_title_gate() != (tick < 3460))
            return false;
    }
    return psx::StubHits().empty();
}

struct Hold {
    bof3::u32 ticks;
    bof3::u16 buttons;
};
struct ImageChange {
    bof3::u32 tick;
    const char* name;
    bool install;
};
#include "mine_replay.inc"

// Check the overlay boundary before issuing the next input, including idle spans.
bool verify_mine(machine::Machine& session, const bof3::TitleChoice& choice, const bof3::NameEditor& editor,
                 const bof3::CampaignEntry& entry, const bof3::ScriptedBattle& battle,
                 const bof3::transition::BattleMembersFixture& lineup, const bof3::CameraOrbit* look) {
    // Running FNV-1a of the pre-transfer USA trace from tick 1,900 through the mine exit request.
    struct Checkpoint {
        bof3::u32 tick;
        bof3::u64 hash;
        bof3::u64 leader;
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
    bof3::u64 digest = 14695981039346656037ull;
    bof3::u64 movement = digest;
    // Commands, damage, Breath and field returns. The second pair also
    // collapse together before the script advances from sub-step 12 to 13.
    struct BattleCheckpoint {
        bof3::u32 tick;
        bof3::u64 hash;
    };
    constexpr BattleCheckpoint battles[]{
        {7568, 0xd6edb85ac4d8f9b0},  {7826, 0x8d44962b913298fd},  {7947, 0x0b0378c09214e8bc},
        {8334, 0x1181ae549d4c7925},  {8562, 0x54aa8a7e35cc37e0},  {12238, 0x7e179fcb837fff12},
        {12250, 0xb3a90e8b6845d32f}, {12706, 0x9d4c8173e4605931}, {12976, 0x438df324c640e0a3},
        {13062, 0x514ea0b8f03677d6}, {13064, 0x457383ed616892e9}, {13366, 0x62428d7a4f5b5b51},
        {13482, 0xa3d131cb6cf673d4}, {13754, 0x01447d07b111de05}};
    bof3::u64 combat_hash = digest;
    bof3::usize next_battle = 0;
    bof3::u64 camera = digest;
    bof3::usize next = 0;
    bof3::usize next_change = 0;
    const auto& images = session.Images();
    std::vector<const machine::ProgramImage*> expected;
    constexpr bof3::u32 camera_start = 8562;
    constexpr bof3::u32 camera_release = camera_start + 192;
    constexpr bof3::u32 camera_end = camera_release + 96;
    for (const auto& hold : holds) {
        for (bof3::u32 tick = 0; tick < hold.ticks; ++tick) {
            const auto previous = session.VSync();
            bof3::u16 buttons = hold.buttons;
            if (look && previous >= camera_start) {
                constexpr auto view = psx::PadBit::kR1 | psx::PadBit::kUp | psx::PadBit::kLeft;
                buttons = previous < camera_release ? view : 0;
            }
            const auto step = bof3::transition::run_frame(session, {.port1 = buttons});
            if (!step.running || step.vsync != previous + 1) return false;
            const auto time = step.vsync;
            while (next_change < std::size(changes) && changes[next_change].tick == time) {
                const auto& change = changes[next_change++];
                const auto* image = images.Named(change.name);
                if (!image) return false;
                if (change.install)
                    expected.push_back(image);
                else if (std::erase(expected, image) != 1)
                    return false;
            }
            if (!std::ranges::equal(images.Installed(), expected)) {
                std::cerr << "Installed image order diverged at tick " << time << '\n';
                return false;
            }
            if (time == 1795 && (choice.phase != bof3::TitleChoice::Phase::Pick || !choice.new_game || choice.has_save))
                return false;
            if (time == 1955 && (choice.phase != bof3::TitleChoice::Phase::Fade || editor.draft.empty())) return false;
            if (time == 2606 && entry.phase != bof3::CampaignEntry::Phase::Requested) return false;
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
            if ((time == 7272 || time == 12068) && (!lineup.formed || lineup.formation.encounter != battle.encounter ||
                                                    lineup.members.size() != 1 || lineup.members.front().slot != 0)) {
                std::cerr << "Unexpected scripted formation at " << time << ", encounter " << lineup.formation.encounter
                          << ", members " << lineup.members.size() << '\n';
                return false;
            }
            if (((time == 7272 || time == 7274) && (battle.phase != Phase::Entering || battle.encounter != 1)) ||
                (time == 7947 && battle.phase != Phase::Breath) || (time == 8386 && battle.phase != Phase::Cleared) ||
                (time == 12068 && (battle.phase != Phase::Entering || battle.encounter != 4)) ||
                (time == 12250 && battle.phase != Phase::Dragon) || (time == 13062 && battle.phase != Phase::Casting) ||
                (time == 13064 && battle.phase != Phase::Breath) ||
                (time == 13534 &&
                 (battle.phase != Phase::Cleared || battle.resume.step != 6 || battle.resume.sub_step != 13))) {
                std::cerr << "Scripted battle at tick " << time << ", encounter " << battle.encounter << ", phase "
                          << static_cast<bof3::u32>(battle.phase) << '\n';
                return false;
            }
            movement = transition_leader_digest(movement);
            // The camera test branches on field return. Compare all 289 ticks including idle.
            if (look && time >= camera_start) {
                camera = transition_look_digest(camera, time);
                if (time == camera_release && (look->pitch != -440.0 / 4096 || look->yaw != 160.0 / 4096)) return false;
                if (time == camera_end) {
                    std::cout << "Field camera tick=" << time << " digest=" << std::hex << camera << '\n';
                    return camera == 0x700443f8f62368bb && look->from_left && look->pitch == -682.0 / 4096 &&
                           look->yaw == 512.0 / 4096 && psx::StubHits().empty();
                }
            }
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
    }
    return !look && next_change == std::size(changes) &&
           session.VSync() == checkpoints[std::size(checkpoints) - 1].tick && next == std::size(checkpoints) &&
           next_battle == std::size(battles) && psx::StubHits().empty();
}

} // namespace

#ifdef BOF3_TEST_RASTER
bool verify_video_adapter();
bof3::i32 verify_session_disc();
#endif

int main(int argc, char** argv) {
#ifdef BOF3_TEST_RASTER
    if (argc == 2 && std::string_view(argv[1]) == "raster") return verify_video_adapter() ? 0 : 1;
    if (argc == 2 && std::string_view(argv[1]) == "disc") return verify_session_disc();
#endif
    const char* path = std::getenv("BOF3_DISC");
    if (!path || !*path || argc != 2) {
        std::cerr << "Set BOF3_DISC to the USA disc image or directory and pass images, idle, start, mine or look\n";
        return 2;
    }
    const std::string_view input = argv[1];
    if (input != "images" && input != "idle" && input != "start" && input != "mine" && input != "look") return 2;
    const auto& game = game::GameDescriptor();
    game.set_vanilla_mode(true);
    auto disc = bof3::transition::open_disc(path, game.boot_exe, game.catalog);
    if (!disc || !psx::VerifyDisc(*disc, game.serial, game.boot_exe).ok) {
        std::cerr << "Expected the USA disc\n";
        return 1;
    }
    if (input == "images") return verify_image_ids(*disc, game) ? 0 : 1;
    auto video = psx::MakeHeadlessVideo();
    if (!video) return 1;
    bof3::InputRepeat repeat;
    bof3::SessionControls controls{};
    controls.input = repeat.controls();
    bof3::transition::WalkingFixture walkers;
    controls.field.walkers = walkers.bind();
    bof3::transition::BattleMembersFixture battle_members;
    controls.combat.members = battle_members.bind();
    // Use the same inventory as the game without linking the test to EnTT.
    auto state =
        std::apply([]<typename... T>(T*...) { return std::tuple<std::remove_const_t<T>...>{}; }, controls.resources());
    controls.visit([&]<typename T>(T*& member) { member = &std::get<std::remove_const_t<T>>(state); });
    controls.field.turns->slots.resize(session_actor_turn_slots());
    controls.story.scene->variables.resize(bof3::transition::script_slots);
    if (!controls.valid()) return 1;
    auto session = machine::Machine::Create(*disc, game, *video);
    if (!session) return 1;
    auto& console = *psx::ActiveConsole();
    struct Unbind {
        psx::Console& console;
        ~Unbind() { console.controls = nullptr; }
    } unbind{console};
    console.controls = &controls;
    if (input == "mine" || input == "look") {
        const bool ok =
            verify_mine(*session, *controls.menu.choice, *controls.menu.editor, *controls.story.entry,
                        *controls.combat.battle, battle_members, input == "look" ? controls.field.orbit : nullptr);
        std::cout << std::dec << input << " walk dispatches=" << walkers.dispatches
                  << " actor projections=" << walkers.projections << '\n';
        // The mine adds forced first steps at VBlanks 9,867 and 15,349. The camera chord suppresses travel.
        const bof3::u32 expected = input == "look" ? 0u : 1093u + 2u;
        // Party tasks are projected before and after each mode handler. Camera
        // input still dispatches the leader even when the actor stays put.
        const bof3::u32 projections = input == "look" ? 4748u : 9706u;
        return ok && walkers.dispatches == expected && walkers.projections == projections ? 0 : 1;
    }
    const bool passed = verify_title(*session, input == "start", *controls.menu.title);
    std::cout << input << " tick=" << session->VSync() << " title=" << transition_title_state()
              << " gate=" << transition_title_gate() << " stubs=" << psx::StubHits().size() << '\n';
    return passed ? 0 : 1;
}
