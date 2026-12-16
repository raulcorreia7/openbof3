#include <bof3/compat/cell.hpp>
#include <bof3/compat/mine.hpp>
#include <bof3/mine_triggers.hpp>

#ifdef COMPAT_NATIVE_CAGE
  #include "cage.hpp"

extern "C" int check_cage();

CageUpdate session_cage(CageInput input) {
    bof3::CageEscape scene;
    bof3::SessionControls controls{};
    controls.cage = &scene;
    return bof3::transition::dispatch_cage(controls, input);
}
#endif

#ifdef COMPAT_NATIVE_ORBIT
  #include "orbit.hpp"

extern "C" int check_orbit(void* owner);

extern "C" OrbitUpdate orbit_probe_step(void* owner, OrbitInput input) {
    bof3::SessionControls controls{};
    controls.orbit = static_cast<bof3::CameraOrbit*>(owner);
    return bof3::transition::dispatch_orbit(controls, input);
}
#endif

#ifdef COMPAT_NATIVE_ENTRY
  #include "entry.hpp"

extern "C" int check_entry(void* owner, int new_game, int window, unsigned delays);

extern "C" EntryStep entry_probe_step(void* owner, EntryEvent event) {
    bof3::SessionControls controls{};
    controls.entry = static_cast<bof3::CampaignEntry*>(owner);
    return bof3::transition::dispatch_entry(controls, event);
}
#endif

#ifdef COMPAT_NATIVE_WHELP
  #include "whelp.hpp"
  #include "whelp_oracle.h"

WhelpUpdate session_whelp(WhelpDispatch input) {
    bof3::WhelpScene scene;
    bof3::SessionControls controls{};
    controls.whelp = &scene;
    return bof3::transition::dispatch_whelp(controls, input);
}
#endif

#include <array>
#include <cstdio>
#include <limits>
#include <string_view>

#ifdef COMPAT_NATIVE_MINE
extern "C" std::uint8_t Area_CellIsBlocked(std::uint16_t x, std::uint16_t y);
#endif

namespace {

#ifdef COMPAT_NATIVE_WHELP
bool check_whelp() {
    unsigned cases = 0;
    for (unsigned escape : {0u, 1u}) {
        for (unsigned phase = 0; phase <= (escape ? 50u : 17u); ++phase) {
            for (unsigned request = 0; request <= 21; ++request) {
                for (unsigned mask = 0; mask < 128; ++mask) {
                    constexpr std::array<unsigned, 4> rooms{10, 20, 30, 50};
                    constexpr std::array<unsigned, 8> timers{0, 1, 2, 32, 33, 60, 132, 144};
                    WhelpInput sample{};
                    sample.sequence = static_cast<std::uint8_t>(escape);
                    sample.sub_step = static_cast<std::uint8_t>(phase);
                    sample.request = static_cast<std::uint8_t>(request);
                    sample.frame = (mask & 1u) ? 16 : 3;
                    sample.blocked = (mask & 2u) != 0;
                    sample.ready = (mask & 4u) != 0;
                    sample.idle = (mask & 8u) != 0;
                    sample.full = (mask & 16u) != 0;
                    sample.room_step = static_cast<std::uint8_t>(rooms[mask >> 5]);
                    sample.roll = static_cast<std::uint8_t>(mask % 3);
                    constexpr std::array<unsigned, 4> strengths{0, 1, 54, 240};
                    sample.strength = static_cast<std::uint8_t>(strengths[(mask >> 3) % strengths.size()]);
                    sample.timer = static_cast<std::uint16_t>(timers[(mask >> 1) % timers.size()]);
                    sample.quake = static_cast<std::int8_t>(static_cast<int>(mask % 3) - 1);
                    const auto reference = compat_whelp(sample, 0);
                    const auto port = compat_whelp(sample, 1);
                    if (reference != port) {
                        std::fprintf(stderr, "Whelp escape=%u phase=%u request=%u mask=%u\n", escape, phase, request,
                                     mask);
                        return false;
                    }
                    ++cases;
                }
            }
        }
    }
    for (unsigned sequence = WHELP_CAPTURE; sequence <= WHELP_RAILCAR; ++sequence) {
        for (unsigned phase = 0; phase <= 9; ++phase) {
            for (unsigned signal : {0u, 1u, 2u, 3u, 4u, 9u, 13u, 36u, 37u, 113u, 255u}) {
                for (unsigned mask = 0; mask < 128; ++mask) {
                    constexpr std::array<unsigned, 8> timers{0, 1, 2, 30, 32, 50, 60, 65535};
                    WhelpInput sample{};
                    sample.sequence = static_cast<std::uint8_t>(sequence);
                    sample.sub_step = static_cast<std::uint8_t>(phase);
                    const bool capture = sequence == WHELP_CAPTURE;
                    sample.request = static_cast<std::uint8_t>(capture ? signal : mask);
                    sample.strength = static_cast<std::uint8_t>(capture ? mask : signal);
                    sample.blocked = (mask & 1u) != 0;
                    sample.ready = (mask & 2u) != 0;
                    sample.idle = (mask & 4u) != 0;
                    sample.full = (mask & 8u) != 0;
                    sample.roll = static_cast<std::uint8_t>(mask % 8);
                    sample.timer = static_cast<std::uint16_t>(timers[mask >> 4]);
                    if (compat_whelp(sample, 0) != compat_whelp(sample, 1)) {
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
    for (unsigned value = 0; value < 256; ++value) {
        const auto code = static_cast<std::uint8_t>(value);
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

constexpr float unit = 1.f / 65536.f;

bool check(unsigned area, unsigned room, float x, unsigned flags, MineTrigger expected) {
    const auto actual = mine_step(area, room, x, (flags & 1u) != 0, (flags & 2u) != 0);
    const bof3::MineTriggers rules;
    const std::array bits{static_cast<std::uint8_t>(flags << 6)};
    const int column = std::isfinite(x) ? static_cast<int>(std::floor(x)) : -1;
    const auto hit = rules.test(area, room, column, bits);
    if (expected == actual && actual == MineTrigger{hit.scene, hit.blocks_step, hit.script_active}) return true;
    std::fprintf(stderr, "Campaign got %u/%d/%d. ", hit.scene, hit.blocks_step, hit.script_active);
    std::fprintf(stderr, "Area %u room %u x %.8f flags %u expected scene %u/block %d/active %d, got %u/%d/%d\n", area,
                 room, static_cast<double>(x), flags, expected.scene, expected.blocks_step, expected.script_active,
                 actual.scene, actual.blocks_step, actual.script_active);
    return false;
}

#ifdef COMPAT_NATIVE_MINE
bool compare_area(unsigned area) {
    // Probe the last fixed-point unit before and inside each triggering column.
    constexpr std::array positions{0.f, 20.f - unit, 20.f, 21.f - unit, 21.f, 43.f - unit, 43.f, 44.f - unit, 44.f};
    for (const unsigned room : {0u, 1u, 2u, 4u, 256u}) {
        for (unsigned flags = 0; flags < 4; ++flags) {
            for (float x : positions) {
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
int run_dragon_compat_test();
int run_progression_compat_test();
int run_emi_compat_test();
namespace bof3::compat {
int run_input_tests();
int run_render_tests();
int run_activities_tests();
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
    for (int window = 0; window < 3; ++window) {
        for (unsigned stalls = 0; stalls <= 16; ++stalls) {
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
    for (float x : {-1.f, 20.f - unit, 21.f, 32768.f, std::numeric_limits<float>::quiet_NaN()}) {
        if (!check(24, 0, x, 1, {})) return 1;
    }
#ifdef COMPAT_NATIVE_MINE
    for (unsigned area = 0; area < 200; ++area) {
        if (!compare_area(area)) return 1;
    }
    std::puts("Matched native scene, movement blocking and script state across all 200 area IDs");
#endif
}
