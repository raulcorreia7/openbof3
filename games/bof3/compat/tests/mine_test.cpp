#include <bof3/compat/cell.hpp>
#include <bof3/compat/mine.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/types.hpp>

#ifdef COMPAT_NATIVE_CAGE
  #include "cage.hpp"

extern "C" bof3::i32 check_cage();

CageUpdate session_cage(CageInput input) {
    bof3::CageEscape scene;
    bof3::StoryBindings controls{};
    controls.cage = &scene;
    return bof3::transition::dispatch_cage(controls, input);
}
#endif

#ifdef COMPAT_NATIVE_ORBIT
  #include "orbit.hpp"

extern "C" bof3::i32 check_orbit(void* owner);

extern "C" OrbitUpdate orbit_probe_step(void* owner, OrbitInput input) {
    bof3::FieldBindings controls{};
    controls.orbit = static_cast<bof3::CameraOrbit*>(owner);
    return bof3::transition::dispatch_orbit(controls, input);
}
#endif

#ifdef COMPAT_NATIVE_ENTRY
  #include "entry.hpp"

extern "C" bof3::i32 check_entry(void* owner, bof3::i32 new_game, bof3::i32 window, bof3::u32 delays);

extern "C" EntryStep entry_probe_step(void* owner, EntryEvent event) {
    bof3::StoryBindings controls{};
    controls.entry = static_cast<bof3::CampaignEntry*>(owner);
    return bof3::transition::dispatch_entry(controls, event);
}
#endif

#ifdef COMPAT_NATIVE_WHELP
  #include "whelp.hpp"
  #include "whelp_oracle.h"

namespace {
// Mirror the lifetime of the C oracle's thread-local overlay across callbacks.
struct WhelpFixture {
    bof3::WhelpScene scene;
    bof3::StoryBindings controls{.whelp = &scene};
    bof3::u32 resets{};
};
thread_local WhelpFixture whelp;
} // namespace

bof3::u32 compat_whelp_resets() {
    return whelp.resets;
}

void session_whelp_reset() {
    whelp.scene.invalidate();
    ++whelp.resets;
}

void session_whelp_prepare(WhelpDispatch* frame) {
    bof3::transition::prepare_whelp(whelp.controls, *frame);
}

WhelpUpdate session_whelp(WhelpDispatch input) {
    return bof3::transition::dispatch_whelp(whelp.controls, input);
}

bof3::i32 session_whelp_commit(WhelpSequence sequence, const WhelpUpdate* update) {
    return bof3::transition::commit_whelp(whelp.controls, sequence, *update);
}
#endif

#include <array>
#include <cstdio>
#include <limits>
#include <string_view>

#ifdef COMPAT_NATIVE_MINE
extern "C" bof3::u8 Area_CellIsBlocked(bof3::u16 x, bof3::u16 y);
#endif

namespace {

#ifdef COMPAT_NATIVE_WHELP
// The original receives the resolved cursor. The adapter receives the last
// published bytes plus any changes made by an area script since dispatch.
bool check_whelp_cursor() {
    using Scene = bof3::WhelpScene;
    auto& scene = whelp.scene;
    WhelpInput bytes{};
    bytes.sequence = WHELP_AWAKENING;
    bytes.sub_step = Scene::AwaitShake;
    bytes.timer = 42;
    bytes.frame = 3;
    bytes.quake[6] = -1;
    auto tick = [&](bof3::u8 phase, bof3::u16 timer, bof3::u8 strength) {
        auto resolved = bytes;
        resolved.sub_step = phase;
        resolved.timer = timer;
        resolved.strength = strength;
        const auto reference = compat_whelp(resolved, 0);
        const auto actual = compat_whelp(bytes, 1);
        if (reference != actual || scene.phase != reference.sub_step || scene.remaining != reference.timer ||
            scene.strength != reference.strength) {
            std::fprintf(stderr, "Whelp cursor sequence=%u phase=%u timer=%u strength=%u\n", bytes.sequence, phase,
                         timer, strength);
            return false;
        }
        bytes.sub_step = static_cast<bof3::u8>(actual.sub_step);
        bytes.timer = actual.timer;
        bytes.strength = actual.strength;
        bytes.request = actual.request;
        return true;
    };

    session_whelp_reset();
    if (!tick(Scene::AwaitShake, 42, 0)) return false;
    scene.phase = Scene::Shake;
    scene.remaining = 6;
    scene.strength = 11;
    bytes.strength = 19;
    if (!tick(Scene::Shake, 6, 19)) return false;
    scene.phase = Scene::AwaitFight;
    scene.strength = 25;
    bytes.timer = 27;
    bytes.request = 7;
    if (!tick(Scene::AwaitFight, 27, 25)) return false;
    bytes.sub_step = Scene::Victory;
    scene.remaining = 42;
    if (!tick(Scene::Victory, 42, 25)) return false;

    // A restore can supply exactly the same bytes as the last publication.
    scene.phase = Scene::Shake;
    scene.remaining = 6;
    scene.strength = 99;
    session_whelp_reset();
    if (!tick(Scene::Start, 42, 25)) return false;
    scene.phase = 0;
    bytes.sequence = WHELP_ESCAPE;
    bytes.room_step = 20;
    if (!tick(1, 144, 25)) return false;
    scene.phase = 0;
    if (!tick(0, 144, 25)) return false;
    bytes.sequence = WHELP_RAILCAR;
    bytes.sub_step = 1;
    bytes.strength = 0;
    bytes.ready = 1;
    if (!tick(1, 144, 0)) return false;
    scene.phase = 2;
    if (!tick(2, 144, 0)) return false;
    scene.phase = 0;
    if (!tick(0, 144, 4)) return false;

    // A wide, inert world phase projects to railcar phase 2 but must never
    // invoke its camera probe, including after reading back the narrow cursor.
    scene.phase = 258;
    scene.remaining = 70000;
    for (bof3::u32 i = 0; i < 2; ++i) {
        const auto output = compat_whelp(bytes, 1);
        if (output.calls || output.sub_step != 2 || output.timer != static_cast<bof3::u16>(70000) ||
            scene.phase != 258 || scene.remaining != 70000)
            return false;
        bytes.sub_step = static_cast<bof3::u8>(output.sub_step);
        bytes.timer = output.timer;
    }
    return true;
}

bool check_whelp_suspend() {
    WhelpDispatch frame{};
    frame.sequence = WHELP_AWAKENING;
    frame.phase = bof3::WhelpScene::AwaitFight;
    frame.request = 7;
    session_whelp_prepare(&frame);
    const auto pending = session_whelp(frame);
    // A battle may suspend the caller and replace the script before commit.
    if (!pending.battle || pending.phase == frame.phase || whelp.scene.phase != frame.phase) return false;
    session_whelp_reset();
    if (session_whelp_commit(frame.sequence, &pending) || whelp.scene.published.active ||
        whelp.scene.phase != frame.phase)
        return false;
    // The displaced callback must also leave the replacement script's native cursor intact.
    for (auto sequence : {WHELP_AWAKENING, WHELP_CAPTURE}) {
        WhelpInput sample{};
        sample.sequence = static_cast<bof3::u8>(sequence);
        sample.sub_step = sequence == WHELP_AWAKENING ? 15 : 1;
        sample.request = sequence == WHELP_AWAKENING ? 7 : 13;
        sample.replace_on_battle = 1;
        const auto output = compat_whelp(sample, 1);
        if (!output.battle || output.sub_step != 44 || output.timer != 1234 || whelp.scene.published.active)
            return false;
    }
    return true;
}

bool check_whelp() {
    if (!check_whelp_cursor() || !check_whelp_suspend()) return false;
    bof3::u32 cases = 0;
    for (bof3::u32 escape : {0u, 1u}) {
        for (bof3::u32 phase = 0; phase <= (escape ? 50u : 17u); ++phase) {
            for (bof3::u32 request = 0; request <= 21; ++request) {
                for (bof3::u32 mask = 0; mask < 128; ++mask) {
                    constexpr std::array<bof3::u32, 4> rooms{10, 20, 30, 50};
                    constexpr std::array<bof3::u32, 8> timers{0, 1, 2, 32, 33, 60, 132, 144};
                    WhelpInput sample{};
                    sample.sequence = static_cast<bof3::u8>(escape);
                    sample.sub_step = static_cast<bof3::u8>(phase);
                    sample.request = static_cast<bof3::u8>(request);
                    sample.frame = (mask & 1u) ? 16 : 3;
                    sample.blocked = (mask & 2u) != 0;
                    sample.ready = (mask & 4u) != 0;
                    sample.idle = (mask & 8u) != 0;
                    sample.full = (mask & 16u) != 0;
                    sample.room_step = static_cast<bof3::u8>(rooms[mask >> 5]);
                    sample.roll = static_cast<bof3::u8>(mask % 3);
                    constexpr std::array<bof3::u32, 4> strengths{0, 1, 54, 240};
                    sample.strength = static_cast<bof3::u8>(strengths[(mask >> 3) % strengths.size()]);
                    sample.timer = static_cast<bof3::u16>(timers[(mask >> 1) % timers.size()]);
                    sample.quake[sample.frame & 15u] = sample.quake[sample.timer & 15u] =
                        static_cast<bof3::i8>(static_cast<bof3::i32>(mask % 3) - 1);
                    const auto reference = compat_whelp(sample, 0);
                    const auto port = compat_whelp(sample, 1);
                    if (reference != port || whelp.scene.remaining != reference.timer) {
                        std::fprintf(stderr, "Whelp escape=%u phase=%u request=%u mask=%u\n", escape, phase, request,
                                     mask);
                        return false;
                    }
                    ++cases;
                }
            }
        }
    }
    for (bof3::u32 sequence = WHELP_CAPTURE; sequence <= WHELP_RAILCAR; ++sequence) {
        for (bof3::u32 phase = 0; phase <= 9; ++phase) {
            for (bof3::u32 signal : {0u, 1u, 2u, 3u, 4u, 9u, 13u, 36u, 37u, 113u, 255u}) {
                for (bof3::u32 mask = 0; mask < 128; ++mask) {
                    constexpr std::array<bof3::u32, 8> timers{0, 1, 2, 30, 32, 50, 60, 65535};
                    WhelpInput sample{};
                    sample.sequence = static_cast<bof3::u8>(sequence);
                    sample.sub_step = static_cast<bof3::u8>(phase);
                    const bool capture = sequence == WHELP_CAPTURE;
                    sample.request = static_cast<bof3::u8>(capture ? signal : mask);
                    sample.strength = static_cast<bof3::u8>(capture ? mask : signal);
                    sample.blocked = (mask & 1u) != 0;
                    sample.ready = (mask & 2u) != 0;
                    sample.idle = (mask & 4u) != 0;
                    sample.full = (mask & 8u) != 0;
                    sample.roll = static_cast<bof3::u8>(mask % 8);
                    sample.timer = static_cast<bof3::u16>(timers[mask >> 4]);
                    const auto reference = compat_whelp(sample, 0);
                    if (reference != compat_whelp(sample, 1) || whelp.scene.remaining != reference.timer) {
                        std::fprintf(stderr, "Train sequence=%u phase=%u signal=%u mask=%u\n", sequence, phase, signal,
                                     mask);
                        return false;
                    }
                    ++cases;
                }
            }
        }
    }
    std::printf("Matched %u native Dauna scene dispatches\n", cases);
    return true;
}
#endif

bool check_cells() {
    constexpr std::string_view classes = ".XXXXX....XX...X";
    for (bof3::u32 value = 0; value < 256; ++value) {
        const auto code = static_cast<bof3::u8>(value);
        const auto blocked = bof3::compat::cell_is_blocked(code);
        if (blocked != (classes[value / 16] == 'X')) return false;
#ifdef COMPAT_NATIVE_MINE
        if (blocked != (Area_CellIsBlocked(code, 0) != 0)) return false;
#endif
    }
    if (!bof3::compat::player_split_layer_passable(0x00, 0x20)) return false;
    if (!bof3::compat::player_split_layer_passable(0x20, 0x20)) return false;
    if (!bof3::compat::player_split_layer_passable(0x21, 0x21)) return false;
    if (bof3::compat::player_split_layer_passable(0x20, 0x21)) return false;
    if (bof3::compat::player_split_layer_passable(0x21, 0x20)) return false;
    if (bof3::compat::player_split_layer_passable(0x00, 0x10)) return false;
    return true;
}

using namespace bof3::compat;

constexpr bof3::f32 unit = 1.f / 65536.f;

bool check(bof3::u32 area, bof3::u32 room, bof3::f32 x, bof3::u32 flags, MineTrigger expected) {
    const auto actual = mine_step(area, room, x, (flags & 1u) != 0, (flags & 2u) != 0);
    const bof3::MineTriggers rules;
    const std::array bits{static_cast<bof3::u8>(flags << 6)};
    const bof3::i32 column = std::isfinite(x) ? static_cast<bof3::i32>(std::floor(x)) : -1;
    const auto hit = rules.test(area, room, column, bits);
    if (expected == actual && actual == MineTrigger{hit.scene, hit.blocks_step, hit.script_active}) return true;
    std::fprintf(stderr, "Campaign got %u/%d/%d. ", hit.scene, hit.blocks_step, hit.script_active);
    std::fprintf(stderr, "Area %u room %u x %.8f flags %u expected scene %u/block %d/active %d, got %u/%d/%d\n", area,
                 room, static_cast<bof3::f64>(x), flags, expected.scene, expected.blocks_step, expected.script_active,
                 actual.scene, actual.blocks_step, actual.script_active);
    return false;
}

#ifdef COMPAT_NATIVE_MINE
bool compare_area(bof3::u32 area) {
    // Probe the last fixed-point unit before and inside each triggering column.
    constexpr std::array positions{0.f, 20.f - unit, 20.f, 21.f - unit, 21.f, 43.f - unit, 43.f, 44.f - unit, 44.f};
    for (const bof3::u32 room : {0u, 1u, 2u, 4u, 256u}) {
        for (bof3::u32 flags = 0; flags < 4; ++flags) {
            for (bof3::f32 x : positions) {
                const auto expected = portable_mine_step(area, room, x, (flags & 1u) != 0, (flags & 2u) != 0);
                if (!check(area, room, x, flags, expected)) return false;
            }
        }
    }
    return true;
}
#endif
} // namespace

bool check_shop_prices();
bool check_woods_triggers();
bool check_manor_wyndia_triggers();
bool check_tower_contest_rhapala_triggers();
bool check_angel_adult_factory_triggers();
bool check_sea_voyage_ship_triggers();
bool check_dragnier_desert_myria_triggers();
bool check_epilogue_state();
bool check_height_and_ladders();
bool check_battle_formulas();
bof3::i32 run_dragon_compat_test();
bof3::i32 run_progression_compat_test();
bof3::i32 run_emi_compat_test();
namespace bof3::compat {
#ifdef COMPAT_NATIVE_PERSONAL_ACTIONS
bof3::i32 run_personal_action_tests();
#endif
#ifdef COMPAT_NATIVE_BOSS
bof3::i32 run_boss_tests();
#endif
#ifdef COMPAT_NATIVE_BMAGIC
bof3::i32 run_bmagic_tests();
#endif
bof3::i32 run_input_tests();
bof3::i32 run_render_tests();
bof3::i32 run_activities_tests();
} // namespace bof3::compat

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view{argv[1]} == "shop") return check_shop_prices() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "woods") return check_woods_triggers() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "manor_wyndia") return check_manor_wyndia_triggers() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "tower_contest_rhapala")
        return check_tower_contest_rhapala_triggers() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "angel_adult_factory")
        return check_angel_adult_factory_triggers() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "sea_voyage_ship") return check_sea_voyage_ship_triggers() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "dragnier_desert_myria")
        return check_dragnier_desert_myria_triggers() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "epilogue_state") return check_epilogue_state() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "height") return check_height_and_ladders() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "battle") return check_battle_formulas() ? 0 : 1;
    if (argc == 2 && std::string_view{argv[1]} == "dragon") return run_dragon_compat_test();
    if (argc == 2 && std::string_view{argv[1]} == "progression") return run_progression_compat_test();
    if (argc == 2 && std::string_view{argv[1]} == "emi") return run_emi_compat_test();
#ifdef COMPAT_NATIVE_PERSONAL_ACTIONS
    if (argc == 2 && std::string_view{argv[1]} == "personal_actions") return bof3::compat::run_personal_action_tests();
#endif
#ifdef COMPAT_NATIVE_BOSS
    if (argc == 2 && std::string_view{argv[1]} == "boss") return bof3::compat::run_boss_tests();
#endif
#ifdef COMPAT_NATIVE_BMAGIC
    if (argc == 2 && std::string_view{argv[1]} == "bmagic") return bof3::compat::run_bmagic_tests();
#endif
    if (argc == 2 && std::string_view{argv[1]} == "input") return bof3::compat::run_input_tests();
    if (argc == 2 && std::string_view{argv[1]} == "render") return bof3::compat::run_render_tests();
    if (argc == 2 && std::string_view{argv[1]} == "activities") return bof3::compat::run_activities_tests();
#ifdef COMPAT_NATIVE_CAGE
    if (!check_cage()) return 1;
#endif
#ifdef COMPAT_NATIVE_ORBIT
    bof3::CameraOrbit orbit;
    if (!check_orbit(&orbit)) return 1;
#endif
#ifdef COMPAT_NATIVE_ENTRY
    bof3::CampaignEntry entry;
    for (bof3::i32 window = 0; window < 3; ++window) {
        for (bof3::u32 stalls = 0; stalls <= 16; ++stalls) {
            if (!check_entry(&entry, 0, window, stalls) || !check_entry(&entry, 1, window, stalls) ||
                entry.phase != bof3::CampaignEntry::Phase::Requested) {
                std::fprintf(stderr, "Campaign entry mismatch, window=%d waits=%u\n", window, stalls);
                return 1;
            }
        }
    }
#endif
#ifdef COMPAT_NATIVE_WHELP
    if (!check_whelp()) return 1;
#endif
    if (!check_cells()) {
        std::fputs("Area cell class mismatch\n", stderr);
        return 1;
    }
    if (!check(2, 0, 43, 1, {7, false, false}) || !check(2, 0, 43, 0, {}) || !check(2, 0, 44, 1, {})) return 1;
    if (!check(24, 0, 20, 1, {6, true, true}) || !check(24, 0, 20, 3, {}) || !check(24, 2, 20, 1, {})) return 1;
    for (bof3::f32 x : {-1.f, 20.f - unit, 21.f, 32768.f, std::numeric_limits<bof3::f32>::quiet_NaN()}) {
        if (!check(24, 0, x, 1, {})) return 1;
    }
#ifdef COMPAT_NATIVE_MINE
    for (bof3::u32 area = 0; area < 200; ++area) {
        if (!compare_area(area)) return 1;
    }
    std::puts("Matched native scene, movement blocking and script state across all 200 area IDs");
#endif
}
