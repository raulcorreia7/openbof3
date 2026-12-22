#include <bof3/domain/bmagic/buff_spike_mesh.hpp>
#include <bof3/domain/bmagic/evil_eye_spark.hpp>
#include <bof3/domain/bmagic/vitalize_pool.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::bmagic;

constexpr bof3::usize kTestScratchBytes = 64u;
constexpr bof3::usize kTestArenaBytes = 1024u;
constexpr bof3::i16 kTestInitialScreenY = 20;
constexpr bof3::u16 kTestTpage = 0x33u;
constexpr bof3::u16 kTestClut = 0x44u;
constexpr bof3::i32 kTestQ12One = 4096;
constexpr bof3::u16 kTestSpikeTpage = 0x11u;
constexpr bof3::i32 kTestRotDepth = 7;

std::array<bof3::u8, kPartyStride> g_member{};
std::array<bof3::u8, kTestScratchBytes> g_scratch{};
std::array<bof3::u8, kTestArenaBytes> g_arena{};
bof3::u8* g_cursor = nullptr;
bof3::i32 g_steps = 0;
bof3::i32 g_resets = 0;
bof3::i32 g_dec_timers = 0;
bof3::i32 g_prims = 0;
bof3::i32 g_batches = 0;
bof3::i32 g_rand_state = 0;

void reset_state() {
    g_member.fill(0u);
    g_scratch.fill(0u);
    g_arena.fill(0u);
    g_cursor = g_arena.data();
    g_steps = 0;
    g_resets = 0;
    g_dec_timers = 0;
    g_prims = 0;
    g_batches = 0;
    g_rand_state = 0;
}

EvilEyeOps make_evil_ops(const StepCallback* handlers) {
    return EvilEyeOps{
        .get_self = []() -> bof3::u8* { return g_member.data(); },
        .cursor = &g_cursor,
        .get_scratch = []() -> bof3::u8* { return g_scratch.data(); },
        .step_handlers = handlers,
        .project_range = []() { write_at<bof3::i16>(g_member.data(), kMemberScreenYOffset, kTestInitialScreenY); },
        .rand_fn = []() -> bof3::i32 { return g_rand_state++; },
        .dec_battler_timer = []() { ++g_dec_timers; },
        .effect_reset = []() { ++g_resets; },
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, void*) {},
        .set_poly_ft4 = [](void*) {},
        .set_semi_trans = [](void*, bof3::i32) {},
        .cell_add_prim =
            [](bof3::i32, bof3::i32, bof3::i32, bof3::i32 size) {
                ++g_prims;
                g_cursor += size;
            },
        .get_tpage = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) -> bof3::u16 { return kTestTpage; },
        .get_clut = [](bof3::i32, bof3::i32) -> bof3::u16 { return kTestClut; },
        .rcos_fn = [](bof3::i32) -> bof3::i32 { return kTestQ12One; },
        .rsin_fn = [](bof3::i32) -> bof3::i32 { return 0; },
    };
}

} // namespace

TEST_CASE("bmagic_overlay_wave10_ops: vitalize pool, header clear, and busy count") {
    std::array<bof3::u8, kVitalizePoolCount * kVitalizePoolStride> pool{};
    pool[0] = 1u;
    CHECK(alloc_vitalize_effect(pool.data()) == 1u);
    CHECK(pool[kVitalizePoolStride] == 1u);
    for (bof3::usize i = 0u; i < kVitalizePoolCount; ++i) {
        pool[i * kVitalizePoolStride] = 1u;
    }
    CHECK(alloc_vitalize_effect(pool.data()) == kEffectAllocNone);

    std::array<bof3::u8, 8> header{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    clear_vitalize_orbit_header(header.data());
    CHECK(header[4] == 0u);
    CHECK(header[5] == 6u);

    std::array<bof3::u8, kBattleEnemySlotCount * kEnemyStride> enemies{};
    std::array<bof3::u8, kPartySlotCount * kPartyStride> party{};
    enemies[3u * kEnemyStride + kEnemyModeOffset] = kBattlerModeBusy;
    enemies[5u * kEnemyStride + kEnemyModeOffset] = kBattlerModeBusy;
    party[1u * kPartyStride + kPartyModeOffset] = kBattlerModeBusy;
    CHECK(count_vitalize_busy(enemies.data(), party.data(),
                              [](bof3::u32 slot) -> bof3::u8 { return slot == 5u ? 1u : 0u; }) == 2u);
}

TEST_CASE("bmagic_overlay_wave10_ops: evil eye spark lifecycle and buff spike draw") {
    reset_state();
    static constexpr std::array<StepCallback, 4> kHandlers{
        []() {
            ++g_steps;
            g_member[kMemberFlagsOffset] = 1u;
        },
        []() { ++g_steps; },
        []() { ++g_steps; },
        []() { ++g_steps; },
    };
    const auto ops = make_evil_ops(kHandlers.data());
    start_evil_eye_spark(ops);
    CHECK(read_at<bof3::i16>(g_member.data(), kMemberScreenYOffset) == kTestInitialScreenY + kEvilStartYOffset);
    CHECK(g_member[kMemberTintROffset] == 1u);
    CHECK(g_member[kMemberTintGOffset] == 2u);
    CHECK(g_member[kMemberTintBOffset] == 3u);
    CHECK(g_member[kMemberTimerOffset] == kEvilInitTimer);
    CHECK(g_member[kMemberStepOffset] == 1u);

    constexpr bof3::u8 kAlmostDoneCount = 12u;
    g_member[kMemberArgCountOffset] = kAlmostDoneCount;
    grow_evil_eye_spark(ops);
    CHECK(g_member[kMemberArgCountOffset] == kEvilGrowDoneCount);
    CHECK(g_member[kMemberStepOffset] == 2u);

    g_member[kMemberTimerOffset] = 1u;
    fade_evil_eye_spark(ops);
    CHECK(g_dec_timers == 1);
    CHECK(g_resets == 1);

    g_member[kMemberStepOffset] = 0u;
    g_member[kMemberTimerOffset] = 2u;
    update_evil_eye_spark(ops);
    CHECK(g_steps == 1);
    CHECK(g_prims == 2);

    reset_state();
    constexpr bof3::usize kPaletteBytes = 24u;
    constexpr bof3::u8 kOuterR = 10u;
    constexpr bof3::u8 kOuterG = 20u;
    constexpr bof3::u8 kOuterB = 30u;
    constexpr bof3::u8 kInnerR = 40u;
    constexpr bof3::u8 kInnerG = 50u;
    constexpr bof3::u8 kInnerB = 60u;
    std::array<bof3::u8, kPaletteBytes> outer{};
    std::array<bof3::u8, kPaletteBytes> inner{};
    outer[0] = kOuterR;
    outer[1] = kOuterG;
    outer[2] = kOuterB;
    inner[0] = kInnerR;
    inner[1] = kInnerG;
    inner[2] = kInnerB;
    const BuffSpikeDrawOps sops{
        .get_self = []() -> bof3::u8* { return g_member.data(); },
        .cursor = &g_cursor,
        .get_scratch = []() -> bof3::u8* { return g_scratch.data(); },
        .outer_colors = outer.data(),
        .inner_colors = inner.data(),
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, void*) {},
        .set_poly_g3 = [](void*) {},
        .set_semi_trans = [](void*, bof3::i32) {},
        .cell_add_prim =
            [](bof3::i32, bof3::i32, bof3::i32, bof3::i32 size) {
                ++g_prims;
                g_cursor += size;
            },
        .cell_add_prims = [](bof3::i32, bof3::i32, const bof3::i32*, void*, bof3::i32 count, bof3::i32,
                             bof3::i32) { g_batches += count; },
        .rot_average_3 = [](void*, void*, void*, bof3::i32*, bof3::i32*, bof3::i32*, bof3::i32*,
                            bof3::i32*) -> bof3::i32 { return kTestRotDepth; },
        .get_tpage = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) -> bof3::u16 { return kTestSpikeTpage; },
        .rcos_fn = [](bof3::i32) -> bof3::i32 { return kTestQ12One; },
        .rsin_fn = [](bof3::i32) -> bof3::i32 { return 0; },
    };
    draw_buff_spikes(sops);
    CHECK(g_prims == 1);
    CHECK(g_batches == static_cast<bof3::i32>(kSpikeQuadCount * 2u));
    CHECK(g_arena[kPrimSizeDrMode + kPrimRgb0Offset] == kOuterR);
}
