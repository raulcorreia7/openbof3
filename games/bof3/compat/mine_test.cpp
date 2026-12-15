#include <bof3/compat/mine.hpp>

#include <array>
#include <cstdio>
#include <limits>
#include <string_view>

namespace {
using namespace bof3::compat;

constexpr float unit = 1.f / 65536.f;

bool check(unsigned area, unsigned room, float x, unsigned flags, MineTrigger expected) {
    const auto actual = mine_step(area, room, x, (flags & 1u) != 0, (flags & 2u) != 0);
    if (expected == actual) return true;
    std::fprintf(stderr, "Area %u room %u x %.8f flags %u expected scene %u/block %d/active %d, got %u/%d/%d\n", area,
                 room, static_cast<double>(x), flags, expected.scene, expected.blocks_step, expected.script_active,
                 actual.scene, actual.blocks_step, actual.script_active);
    return false;
}

#ifdef BOF3_NATIVE_MINE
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

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view{argv[1]} == "shop") return check_shop_prices() ? 0 : 1;
    if (!check(2, 0, 43, 1, {7, false, false}) || !check(2, 0, 43, 0, {}) || !check(2, 0, 44, 1, {})) return 1;
    if (!check(24, 0, 20, 1, {6, true, true}) || !check(24, 0, 20, 3, {}) || !check(24, 2, 20, 1, {})) return 1;
    for (float x : {-1.f, 20.f - unit, 21.f, 32768.f, std::numeric_limits<float>::quiet_NaN()}) {
        if (!check(24, 0, x, 1, {})) return 1;
    }
#ifdef BOF3_NATIVE_MINE
    for (unsigned area = 0; area < 200; ++area) {
        if (!compare_area(area)) return 1;
    }
    std::puts("Matched native scene, movement blocking and script state across all 200 area IDs");
#endif
}
