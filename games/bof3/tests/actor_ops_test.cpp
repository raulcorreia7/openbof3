#include <bof3/domain/actor/actor_pool.hpp>
#include <bof3/domain/actor/actor_render.hpp>
#include <bof3/domain/actor/actor_script_selector.hpp>
#include <bof3/domain/actor/actor_spawn.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::domain::actor;

u8* g_test_self = nullptr;

u8* test_get_self() noexcept {
    return g_test_self;
}

void test_set_self(u8* target) noexcept {
    g_test_self = target;
}

TEST_CASE("domain::actor read_actor_value picks slot lookup or overlapping actor") {
    std::array<u8, 4 * kActorStride> actors{};
    std::array<u8, 0xB0> self{};
    g_test_self = self.data();

    write_at<u16>(actors.data(), (1u * kActorStride) + kActorSortKeyOffset, 0x1234u);
    write_at<u16>(actors.data(), (2u * kActorStride) + kActorSortKeyOffset, 0x5678u);

    self[kActorActiveFlagsOffset] = kActorActiveFlagReadSlot;
    self[kActorArgs0Offset] = 9u;
    read_actor_value(
        &test_get_self, actors.data(),
        [](i32 code) -> i8 {
            CHECK(code == 9);
            return 1;
        },
        []() -> i8 { return -1; });
    CHECK(read_at<u16>(self.data(), kActorSortKeyOffset) == 0x1234u);

    self[kActorActiveFlagsOffset] = 0u;
    read_actor_value(&test_get_self, actors.data(), [](i32) -> i8 { return 0; }, []() -> i8 { return -1; });
    CHECK(read_at<u16>(self.data(), kActorSortKeyOffset) == 0x1234u);

    read_actor_value(&test_get_self, actors.data(), [](i32) -> i8 { return 0; }, []() -> i8 { return 2; });
    CHECK(read_at<u16>(self.data(), kActorSortKeyOffset) == 0x5678u);
}

TEST_CASE("domain::actor dispatch_all_spawned invokes active slots with self set") {
    static int calls = 0;
    static bof3::usize last_slot = 999u;
    static u8* base_ptr = nullptr;
    std::array<u8, kSpawnedSlotCount * kSpawnedStride> spawned{};
    base_ptr = spawned.data();
    calls = 0;
    last_slot = 999u;

    spawned[(2u * kSpawnedStride) + kActorFlagsOffset] = 1u;
    spawned[(2u * kSpawnedStride) + kSpawnedTypeOffset] = 1u;
    spawned[(7u * kSpawnedStride) + kActorFlagsOffset] = 1u;
    spawned[(7u * kSpawnedStride) + kSpawnedTypeOffset] = 2u;

    const std::array<VoidFn, 3u> types{
        []() { CHECK(false); },
        []() {
            ++calls;
            CHECK(g_test_self == base_ptr + (2u * kSpawnedStride));
        },
        []() {
            ++calls;
            last_slot = 7u;
            CHECK(g_test_self == base_ptr + (7u * kSpawnedStride));
        },
    };
    dispatch_all_spawned(spawned.data(), types.data(), &test_set_self);
    CHECK(calls == 2);
    CHECK(last_slot == 7u);
}

TEST_CASE("domain::actor build_transform_matrix translates and rotates using LP64 offsets") {
    static ShortVector seen_vertex{};
    static ShortVector seen_rotation{};
    static void* seen_t = nullptr;
    static void* seen_m = nullptr;

    std::array<u8, 0x90> self{};
    std::array<u8, 0x20> matrix{};

    const i32 px = (0x4010 << 9);
    const i32 py = (0x3FF8 << 9);
    const i16 pz = -10;
    const i32 ax = 0x10020;
    const i32 ay = 0x0040;
    const i32 az = 0x0080;
    std::memcpy(self.data() + kActorPosXOffset, &px, sizeof(px));
    std::memcpy(self.data() + kActorPosYOffset, &py, sizeof(py));
    std::memcpy(self.data() + kActorPosZIntOffset, &pz, sizeof(pz));
    std::memcpy(self.data() + kActorAngleXOffset, &ax, sizeof(ax));
    std::memcpy(self.data() + kActorAngleYOffset, &ay, sizeof(ay));
    std::memcpy(self.data() + kActorAngleZOffset, &az, sizeof(az));

    build_transform_matrix(
        self.data(), matrix.data(),
        [](void* v, void* t, i32*) {
            std::memcpy(&seen_vertex, v, sizeof(seen_vertex));
            seen_t = t;
        },
        [](void* r, void* m) -> void* {
            std::memcpy(&seen_rotation, r, sizeof(seen_rotation));
            seen_m = m;
            return m;
        });

    CHECK(seen_vertex.vx == 0x10);
    CHECK(seen_vertex.vy == -8);
    CHECK(seen_vertex.vz == 5);
    CHECK(seen_rotation.vx == 0x0020);
    CHECK(seen_rotation.vy == 0x0040);
    CHECK(seen_rotation.vz == 0x0080);
    CHECK(seen_t == matrix.data() + kMatrixTranslationOffset);
    CHECK(seen_m == matrix.data());
}

TEST_CASE("domain::actor project_for_draw selects draw layer before projecting") {
    static u8 seen_layer = 0u;
    static u8* self_ptr = nullptr;
    std::array<u8, 0x80> self{};
    std::array<u8, 8> range{};
    self_ptr = self.data();
    write_at<u8*>(self.data(), kActorRange54TableOffset, range.data());

    auto cb = []() { seen_layer = self_ptr[kActorDrawLayerOffset]; };

    self[kActorActiveFlagsOffset] = kActorActiveFlagForceLayer4;
    range[3] = kActorRangeFlagForceLayer6;
    project_for_draw(self.data(), 2u, cb);
    CHECK(seen_layer == 4u);

    self[kActorActiveFlagsOffset] = 0u;
    project_for_draw(self.data(), 2u, cb);
    CHECK(seen_layer == 6u);

    range[3] = 0u;
    project_for_draw(self.data(), 3u, cb);
    CHECK(seen_layer == 3u);
}

TEST_CASE("domain::actor set_semi_transparent marks 31 palette entries and clears entry 31") {
    std::array<u16, 128> palette{};
    palette.fill(0x0123u);
    std::array<u8, 0x20> self{};
    self[kActorSlotVar2Offset] = 2u;
    g_test_self = self.data();
    u8 pending = 0u;

    set_semi_transparent(palette.data(), &test_get_self, &pending);
    CHECK(pending == 1u);
    CHECK((self[kActorFlagsOffset] & kActorFlagSemiTransparent) != 0u);
    for (bof3::usize i = 0u; i < 31u; ++i) {
        CHECK(palette[(2u << 5u) + i] == 0x8123u);
    }
    CHECK(palette[(2u << 5u) + 31u] == 0u);
    CHECK(palette[0] == 0x0123u);
}

TEST_CASE("domain::actor select_sprite queues transfer and updates mirror and script pointer") {
    std::array<u8, 0x80> bank{};
    const i32 off0 = 0x10;
    const i32 off8 = 0x20;
    const i32 off12 = 0x30;
    std::memcpy(bank.data() + 0x00, &off0, sizeof(off0));
    std::memcpy(bank.data() + 0x08, &off8, sizeof(off8));
    std::memcpy(bank.data() + 0x0C, &off12, sizeof(off12));
    const u32 sprite_off = 0x40u;
    std::memcpy(bank.data() + 0x10, &sprite_off, sizeof(sprite_off));
    const u16 script_off = 0x0Cu;
    std::memcpy(bank.data() + 0x20 + 2u, &script_off, sizeof(script_off));
    bank[0x33] = 0u;
    bank[0x34] = 1u;
    bank[0x35] = 1u;

    std::array<u8, 0x80> self{};
    write_at<u8*>(self.data(), kActorSpriteSectionOffset, bank.data());
    self[kActorSheetPageOffset] = 0x12u;
    self[kActorSheetRowOffset] = 0x05u;
    g_test_self = self.data();

    u8 count = 0u;
    std::array<u16, 40> dest_params{};
    std::array<u32, 20> sources{};
    const TransferState transfer{
        .count = &count,
        .dest_params = dest_params.data(),
        .sources = sources.data(),
        .guest_addr = [](const void* ptr) -> u32 {
            return static_cast<u32>(reinterpret_cast<bof3::uptr>(ptr) & 0xFFFFu);
        },
    };
    select_sprite(&test_get_self, 1u, transfer);
    CHECK(count == 1u);
    CHECK(dest_params[0] == static_cast<u16>(2u << 6u));
    CHECK(dest_params[kGfxTransferDestYOffset] == 0x0105u);
    CHECK(self[kActorMirrorOffset] == 1u);
    CHECK(read_at<u8*>(self.data(), kActorScriptOffset) == bank.data() + 0x2C);
}

TEST_CASE("domain::actor read_script_value covers all selector IDs") {
    std::array<u8, 0x20> scene{};
    scene[kSceneRecordOffset] = static_cast<u8>(-5);
    scene[kSceneFlags01Offset] = 0xFEu;
    scene[kSceneScenarioStateOffset] = static_cast<u8>(-2);
    scene[kSceneScriptVarsOffset + 0] = 11u;
    scene[kSceneScriptVarsOffset + 1] = 22u;
    scene[kSceneScriptVarsOffset + 2] = 33u;
    scene[kSceneScriptVarsOffset + 3] = 44u;

    std::array<u8, 0x10> area{};
    write_at<u16>(area.data(), kGameAreaIdOffset, 0x0123u);
    area[kGameAreaCellTypeOffset] = 7u;

    const i32 flags_word = 0x13579BDF;
    const i32* flags_ptr = &flags_word;

    std::array<u8, 0xA0> game{};
    game[kGameLeaderCharIdOffset] = 4u;

    std::array<u8, 0x660> save{};
    const i32 event_flags = 0x2468ACE0;
    std::memcpy(save.data() + kSaveEventFlagsOffset, &event_flags, sizeof(event_flags));

    std::array<u8, 0x80> self{};
    write_at<u16>(self.data(), kActorScriptPcOffset, 0x4567u);
    g_test_self = self.data();

    const ScriptReadEnv env{
        .scene_frame = scene.data(),
        .game_area = area.data(),
        .scene_flags = &flags_ptr,
        .game = game.data(),
        .save_data = save.data(),
        .get_self = &test_get_self,
    };

    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::SceneRecord), env) == -5);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::SceneRecordAtMost), env) == -5);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::AreaID), env) == 0x0123);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::SceneFlag), env) == flags_word);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::Var0), env) == 11);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::Var1), env) == 22);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::Var2), env) == 33);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::Var3), env) == 44);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::ScenarioState), env) == -2);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::CellType), env) == 7);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::ScenarioFlag), env) == 0);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::ScriptPC), env) == 0x4567);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::Leader), env) == 4);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::EventFlag), env) == event_flags);
    CHECK(read_script_value(static_cast<u32>(ScriptTestKind::VitalItem), env) == 1);
    CHECK(read_script_value(15u, env) == 0xFF);
}

TEST_CASE("domain::actor dispatch_selector and facing/option helpers") {
    static int requested = -1;
    static int selected = -1;
    static int began_id = -1;
    static int began_ctx = -1;
    static int dispatched = -1;

    std::array<u8, 0xB0> self{};
    std::array<u8, 0xB0> current{};
    std::array<u8, 8> specs{5u, 1u, 3u, 0u, 6u, 1u, 9u, 0u};
    std::array<u8, 4> speed_scale{1u, 2u, 4u, 8u};
    g_test_self = self.data();

    const SelectorDispatchCallbacks cb{
        .request = [](u8 id) -> u32 {
            requested = id;
            return 0u;
        },
        .select = [](u8 id) { selected = id; },
        .begin =
            [](i32 id, i32 ctx) {
                began_id = id;
                began_ctx = ctx;
            },
    };

    self[kActorModeVar3Offset] = 8u;
    dispatch_selector(&test_get_self, current.data(), specs.data(), 0u, cb);
    CHECK(requested == -1);

    self[kActorModeVar3Offset] = 6u;
    dispatch_selector(&test_get_self, current.data(), specs.data(), 2u, cb);
    CHECK(requested == 2);

    requested = -1;
    self[kActorModeVar3Offset] = 1u;
    current[kActorSelectorContextOffset] = kGameNone;
    dispatch_selector(&test_get_self, current.data(), specs.data(), 0u, cb);
    CHECK(self[kActorMirrorOffset] == 1u);
    CHECK(requested == 5);

    current[kActorSelectorContextOffset] = 7u;
    self[kActorScriptRecordOffset] = 0u;
    dispatch_selector(&test_get_self, current.data(), specs.data(), 0u, cb);
    CHECK(began_id == 5);
    CHECK(began_ctx == 7);

    dispatch_selector(&test_get_self, current.data(), specs.data(), 1u, cb);
    CHECK(selected == 3);

    self[kActorDirectionOffset] = 4u;
    self[kActorOptionFlagsOffset] = static_cast<u8>(kActorOptRouteLocked | 0x10u);
    selected = -1;
    start_facing_script(&test_get_self, [](u8 id) { selected = id; }, [](u8 id) { dispatched = id; });
    CHECK(self[kActorScriptRecordOffset] == kGameNone);
    CHECK(self[kActorMirrorOffset] == 1u);
    CHECK(selected == 4);
    CHECK(dispatched == -1);

    self[kActorOptionFlagsOffset] = 0u;
    start_facing_script(&test_get_self, [](u8 id) { selected = id; }, [](u8 id) { dispatched = id; });
    CHECK(dispatched == 4);

    current[kActorInteractionFlagsOffset] = 0xFFu;
    current[kActorMoveModeOffset] = 2u;
    const u8 opt_script = static_cast<u8>(kActorOptHiddenOnSpawn | kActorOptNoScriptStart | kActorOptNoScale);
    set_option_flags(&test_get_self, current.data(), speed_scale.data(), &opt_script);
    CHECK((self[kActorFlagsOffset] & kActorFlagHidden) != 0u);
    CHECK((current[kActorInteractionFlagsOffset] & kActorInteractionScriptPending) == 0u);
    CHECK(self[kActorScaleFlagOffset] == 0u);
    CHECK(self[kActorCounterOffset] == 4u);
}

} // namespace
