#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/field_placement.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/assets/tests/fixtures/area_fixture.hpp>

#include <array>
#include <cstddef>
#include <doctest/doctest.h>
#include <initializer_list>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::assets::import;
using namespace bof3::assets::formats;
using namespace bof3::assets::import::test_fixture;

using Bytes = std::vector<byte>;

bool Apply(const AreaFixture& fixture, Bytes& original, const Bytes& candidate) {
    return ApplyFieldPlacement(fixture.Placement(), std::span<byte>(original), std::span<const byte>(candidate));
}

TEST_CASE("Field placement applies only validated actor operands") {
    const auto fixture = MakeAreaFixture(3);
    auto original = fixture.module;
    auto candidate = fixture.module;

    candidate[kActorOffset] = byte{0x05};    // facing
    PutBe16(candidate, kActorOffset + 1, 2); // compatible scene section
    PutBytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    PutBytes(candidate, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    candidate[kNpcOffset] = byte{0x67};

    REQUIRE(Apply(fixture, original, candidate));
    CHECK(original == candidate);
    CHECK(original[kActorOffset + 3] == byte{0xAA});
    CHECK(original[kActorOffset + 10] == byte{0xD0});
    CHECK(original[kModuleOffsetSetup + 1] == byte{0x02});
    CHECK(original[kTerminatorOffset] == byte{0xFF});
}

TEST_CASE("Field placement rejects edits outside actor operands without changing bytes") {
    const auto fixture = MakeAreaFixture(3);
    const auto rejects = [&](const Bytes& candidate) {
        auto target = fixture.module;
        const auto expected = target;
        CHECK_FALSE(Apply(fixture, target, candidate));
        CHECK(target == expected);
    };

    const auto unchanged = fixture.module;
    {
        auto target = fixture.module;
        CHECK(Apply(fixture, target, unchanged));
        CHECK(target == unchanged);
    }

    auto candidate = fixture.module;
    candidate[0x20] = byte{1};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kActorOffset + 10] ^= byte{1};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kModuleOffsetSetup + 1] ^= byte{1};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kTerminatorOffset] = byte{0x00};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kModuleBytes - 1] = byte{1};
    rejects(candidate);

    candidate = fixture.module;
    PutBe16(candidate, kActorOffset + 1, 3); // different scene section
    rejects(candidate);

    candidate = fixture.module;
    PutBe16(candidate, kActorOffset + 1, 4); // unknown scene
    rejects(candidate);

    candidate = fixture.module;
    candidate[kActorOffset] = byte{0x08};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kActorOffset] = byte{0x12};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kPropOffset] = byte{0xE1};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kActorOffset + 7] = byte{8};
    rejects(candidate);

    candidate = fixture.module;
    PutBytes(candidate, kActorOffset + 6, {0x01, 0x07});
    rejects(candidate);

    candidate = fixture.module;
    candidate[kActorOffset + 6] = byte{2};
    rejects(candidate);

    candidate = fixture.module;
    candidate[kActorOffset] = byte{0x05};
    candidate[kPropOffset + 3] = byte{8};
    rejects(candidate);

    const auto shorter = Bytes(fixture.module.begin(), fixture.module.end() - 1);
    rejects(shorter);

    auto longer = fixture.module;
    longer.push_back(byte{0});
    rejects(longer);

    candidate = fixture.module;
    candidate[kActorOffset] = byte{0x05};
    PutBe16(candidate, kActorOffset + 1, 2);
    PutBytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    candidate[kNpcOffset] = byte{0x67};
    candidate[kTerminatorOffset] = byte{0x00};
    rejects(candidate);
}

TEST_CASE("Field placement applies validated exit destinations with actor operands") {
    auto fixture = MakeAreaFixture(3);
    AttachFieldExits(fixture);
    const auto row0 = kExitTableStart;
    const auto donor = kExitTableStart + kExitRowBytes;

    auto candidate = fixture.module;
    candidate[kActorOffset] = byte{0x05};
    PutBe16(candidate, kActorOffset + 1, 2);
    PutBytes(candidate, kActorOffset + 6, {0x01, 0x02, 0x00, 0x03});
    PutBytes(candidate, kPropOffset + 2, {0x01, 0x04, 0x00, 0x04});
    candidate[kNpcOffset] = byte{0x67};
    for (usize i = 2; i < 8; ++i) candidate[row0 + i] = fixture.module[donor + i];
    candidate[row0 + 10] = fixture.module[donor + 10];

    auto applied = fixture.module;
    REQUIRE(Apply(fixture, applied, candidate));
    CHECK(applied == candidate);

    auto exit_only = fixture.module;
    for (usize i = 2; i < 8; ++i) exit_only[row0 + i] = fixture.module[donor + i];
    exit_only[row0 + 10] = fixture.module[donor + 10];
    auto exit_applied = fixture.module;
    REQUIRE(Apply(fixture, exit_applied, exit_only));
    CHECK(exit_applied == exit_only);

    const auto rejects = [&](const Bytes& changed) {
        auto target = fixture.module;
        CHECK_FALSE(Apply(fixture, target, changed));
        CHECK(target == fixture.module);
    };
    auto bad_exit = candidate;
    bad_exit[row0 + 2] ^= byte{1};
    rejects(bad_exit);
    auto bad_exit_operand = candidate;
    bad_exit_operand[row0 + 4] ^= byte{1};
    rejects(bad_exit_operand);
    auto bad_actor = candidate;
    bad_actor[kActorOffset] = byte{0x08};
    rejects(bad_actor);
    auto bad_prefix = candidate;
    bad_prefix[60] ^= byte{1};
    rejects(bad_prefix);
}

struct ActorShape {
    u8 size;
    u8 position;
    bool scene;
    bool facing;
};

void WriteActorShape(Bytes& module, usize type, const ActorShape& shape, usize at) {
    const auto size = static_cast<usize>(shape.size);
    const auto position = static_cast<usize>(shape.position);
    module[at] = static_cast<byte>((type << 4u) | 2u);
    if (position != 0) {
        if (shape.scene) PutBe16(module, at + 1, 1);
        PutBytes(module, at + position, {0x00, 0x01, 0x00, 0x01});
    }
    for (usize i = 1; i < size; ++i) {
        const bool editable = position != 0 && i >= position && i < position + 4;
        const bool scene = shape.scene && (i == 1 || i == 2);
        if (!editable && !scene) {
            module[at + i] = static_cast<byte>(0x40u + static_cast<u32>(type) + static_cast<u32>(i));
        }
    }
}

void CheckActorShape(const FieldPlacement& field, const Bytes& module, usize type, const ActorShape& shape,
                     usize base) {
    const auto size = static_cast<usize>(shape.size);
    const auto position = static_cast<usize>(shape.position);
    auto candidate = module;
    if (position != 0) {
        if (shape.facing) candidate[base] = static_cast<byte>((type << 4u) | 3u);
        if (shape.scene) PutBe16(candidate, base + 1, 2);
        PutBytes(candidate, base + position, {0x01, 0x02, 0x00, 0x03});
    }

    auto applied = module;
    CHECK(ApplyFieldPlacement(field, std::span<byte>(applied), std::span<const byte>(candidate)));
    CHECK(applied == candidate);

    auto rejected = module;
    auto damaged = candidate;
    damaged[base + size - 1] ^= byte{1};
    CHECK_FALSE(ApplyFieldPlacement(field, std::span<byte>(rejected), std::span<const byte>(damaged)));
    CHECK(rejected == module);

    if (position == 0) {
        auto changed_op = module;
        changed_op[base] ^= byte{1};
        auto untouched = module;
        CHECK_FALSE(ApplyFieldPlacement(field, std::span<byte>(untouched), std::span<const byte>(changed_op)));
        CHECK(untouched == module);
    }
}

TEST_CASE("Field placement covers every retail actor record shape") {
    // Matches s_ScriptOpcodeLengths and the operand offsets in Area_RunSetupRecord.
    constexpr std::array<ActorShape, 15> kShapes = {{
        {17, 6, true, true},
        {16, 6, true, true},
        {19, 6, true, true},
        {18, 6, true, true},
        {17, 6, true, true},
        {18, 5, true, true},
        {16, 4, false, true},
        {17, 5, true, true},
        {12, 4, true, true},
        {13, 4, true, true},
        {14, 1, false, true},
        {14, 1, false, true},
        {2, 0, false, false},
        {4, 0, false, false},
        {7, 2, false, false},
    }};
    constexpr usize kStart = 0x10;
    constexpr u32 kArea = 3;

    auto executable = MakeFieldExecutable(kArea);
    auto scenes = MakeFieldScenes();

    Bytes module(kModuleBytes);
    PutLe32(module, 0, 52 + kArea);
    PutLe32(module, kModuleOffsetLoad, kProgram + kStart);
    std::array<usize, 15> offsets{};
    usize at = kStart;
    for (usize type = 0; type < kShapes.size(); ++type) {
        offsets[type] = at;
        WriteActorShape(module, type, kShapes[type], at);
        at += static_cast<usize>(kShapes[type].size);
    }
    module[at] = byte{0xFF};
    const FieldPlacement field{kArea, 8, 6, std::span<const byte>(scenes), std::span<const byte>(executable)};

    for (usize type = 0; type < kShapes.size(); ++type) {
        CheckActorShape(field, module, type, kShapes[type], offsets[type]);
    }
}

TEST_CASE("Field placement keeps whole and half-cell positions inside the map") {
    const auto fixture = MakeAreaFixture(3);
    const auto accepts = [&](const std::initializer_list<u8> position) {
        auto candidate = fixture.module;
        PutBytes(candidate, kActorOffset + 6, position);
        auto target = fixture.module;
        CHECK(Apply(fixture, target, candidate));
        CHECK(target == candidate);
    };
    const auto rejects = [&](const std::initializer_list<u8> position) {
        auto candidate = fixture.module;
        PutBytes(candidate, kActorOffset + 6, position);
        auto target = fixture.module;
        CHECK_FALSE(Apply(fixture, target, candidate));
        CHECK(target == fixture.module);
    };

    accepts({0x00, 0x07, 0x01, 0x02});
    accepts({0x01, 0x06, 0x01, 0x02});
    accepts({0x01, 0x01, 0x01, 0x04});
    accepts({0x01, 0x01, 0x00, 0x05});
    rejects({0x01, 0x07, 0x01, 0x02});
    rejects({0x02, 0x02, 0x01, 0x02});
    rejects({0x01, 0x01, 0x01, 0x05});
    rejects({0x01, 0x01, 0x02, 0x00});
}

TEST_CASE("Field placement derives and validates setup bounds from original data") {
    const auto fixture = MakeAreaFixture(3);
    const auto rejects = [&](Bytes module, const Bytes& executable = {}) {
        auto target = module;
        auto field = fixture.Placement();
        if (!executable.empty()) field.executable = std::span<const byte>(executable);
        const auto expected = target;
        CHECK_FALSE(ApplyFieldPlacement(field, std::span<byte>(target), std::span<const byte>(module)));
        CHECK(target == expected);
    };

    auto bad = fixture.module;
    PutLe32(bad, 0, 56);
    rejects(bad);

    bad = fixture.module;
    bad[kModuleOffsetSetup] = byte{0xF2};
    rejects(bad);

    bad = fixture.module;
    bad[kTerminatorOffset] = byte{0x00};
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram + 0xFC);
    bad[0xFC] = byte{0x20};
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram + 0x41);
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram + kModuleOffsetLoad);
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram + 2);
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram + 0x1FE);
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram + kModuleOffsetLoad + 4);
    rejects(bad);

    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad, kProgram - 4);
    rejects(bad);

    bad = fixture.module;
    bad.resize(kModuleOffsetLoad + 2);
    rejects(bad);

    bad = fixture.module;
    bad.resize(2);
    rejects(bad);

    auto exe = fixture.executable;
    exe[0] ^= byte{1};
    rejects(fixture.module, exe);

    exe = fixture.executable;
    PutLe32(exe, 0x18, kAreaLoads + 1);
    rejects(fixture.module, exe);

    exe = fixture.executable;
    PutLe32(exe, FieldTableOffset(fixture.area), kProgram + kModuleBytes);
    rejects(fixture.module, exe);

    exe = fixture.executable;
    exe.resize(1024);
    rejects(fixture.module, exe);

    exe = fixture.executable;
    exe.resize(kSectorSize);
    rejects(fixture.module, exe);

    exe = fixture.executable;
    PutLe32(exe, FieldTableOffset(fixture.area), kProgram + kModuleOffsetLoad + 1);
    bad = fixture.module;
    PutLe32(bad, kModuleOffsetLoad + 1, kProgram + kModuleOffsetSetup);
    rejects(bad, exe);

    auto base_exe = fixture.executable;
    PutLe32(base_exe, 0x18, kAreaLoads);
    PutLe32(base_exe, FieldTableOffset(fixture.area, kAreaLoads), kProgram + kModuleOffsetLoad);
    auto base_field = fixture.Placement();
    base_field.executable = std::span<const byte>(base_exe);
    auto base_target = fixture.module;
    CHECK(ApplyFieldPlacement(base_field, std::span<byte>(base_target), std::span<const byte>(fixture.module)));
    CHECK(base_target == fixture.module);

    auto area_exe = fixture.executable;
    PutLe32(area_exe, 0x18, kAreaLoads);
    PutLe32(area_exe, FieldTableOffset(199, kAreaLoads), kProgram + kModuleOffsetLoad);
    auto area_module = fixture.module;
    PutLe32(area_module, 0, 52 + 199);
    auto area_field = fixture.Placement();
    area_field.area = 199;
    area_field.executable = std::span<const byte>(area_exe);
    auto area_target = area_module;
    CHECK(ApplyFieldPlacement(area_field, std::span<byte>(area_target), std::span<const byte>(area_module)));
    CHECK(area_target == area_module);

    area_field.executable = std::span<const byte>(fixture.executable);
    area_target = area_module;
    CHECK_FALSE(ApplyFieldPlacement(area_field, std::span<byte>(area_target), std::span<const byte>(area_module)));
    CHECK(area_target == area_module);

    auto scenes = fixture.scenes;
    scenes.resize(scenes.size() - 8);
    auto target = fixture.module;
    const auto expected = target;
    const FieldPlacement scenes_field{3, 8, 6, std::span<const byte>(scenes),
                                      std::span<const byte>(fixture.executable)};
    CHECK_FALSE(ApplyFieldPlacement(scenes_field, std::span<byte>(target), std::span<const byte>(fixture.module)));
    CHECK(target == expected);

    const auto rejects_scenes = [&](const Bytes& table) {
        auto copy = fixture.module;
        const auto before = copy;
        const FieldPlacement field{3, 8, 6, std::span<const byte>(table), std::span<const byte>(fixture.executable)};
        CHECK_FALSE(ApplyFieldPlacement(field, std::span<byte>(copy), std::span<const byte>(fixture.module)));
        CHECK(copy == before);
    };
    rejects_scenes(Bytes{});
    auto bad_scenes = fixture.scenes;
    PutLe32(bad_scenes, 0, 4);
    rejects_scenes(bad_scenes);
    bad_scenes = fixture.scenes;
    bad_scenes.resize(4 + 2 * 8);
    rejects_scenes(bad_scenes);
    Bytes too_many_scenes(4 + 256 * 8);
    PutLe32(too_many_scenes, 0, 256);
    rejects_scenes(too_many_scenes);

    Bytes empty_scenes(4);
    PutLe32(empty_scenes, 0, 0);
    const FieldPlacement empty_scene_field{3, 8, 6, std::span<const byte>(empty_scenes),
                                           std::span<const byte>(fixture.executable)};
    auto empty_target = fixture.module;
    CHECK(ApplyFieldPlacement(empty_scene_field, std::span<byte>(empty_target), std::span<const byte>(fixture.module)));
    CHECK(empty_target == fixture.module);

    for (const auto& [width, height] : {std::pair<u8, u8>{0, 6}, std::pair<u8, u8>{8, 0}}) {
        auto zero_field = fixture.Placement();
        zero_field.width = width;
        zero_field.height = height;
        auto copy = fixture.module;
        CHECK_FALSE(ApplyFieldPlacement(zero_field, std::span<byte>(copy), std::span<const byte>(fixture.module)));
        CHECK(copy == fixture.module);
    }
    auto outside_field = fixture.Placement();
    outside_field.area = 200;
    auto copy = fixture.module;
    CHECK_FALSE(ApplyFieldPlacement(outside_field, std::span<byte>(copy), std::span<const byte>(fixture.module)));
    CHECK(copy == fixture.module);
}

TEST_CASE("Canonical field area paths and unique entries are guarded") {
    u32 area = 0;
    CHECK(CanonicalFieldArea("bin/world00/area001.emi", area));
    CHECK(area == 1);
    CHECK(CanonicalFieldArea("bin/world04/area199.emi", area));
    CHECK(area == 199);
    CHECK_FALSE(CanonicalFieldArea("bin/world01/area001.emi", area));
    CHECK_FALSE(CanonicalFieldArea("bin/world00/area200.emi", area));
    CHECK_FALSE(CanonicalFieldArea("bin/world00/area01.emi", area));
    CHECK_FALSE(CanonicalFieldArea("BIN/WORLD00/AREA001.EMI", area));
    CHECK_FALSE(CanonicalFieldArea("bin/area001.emi", area));

    constexpr std::array<std::pair<const char*, u32>, 8> kAreas = {{
        {"bin/world00/area000.emi", 0},
        {"bin/world00/area037.emi", 37},
        {"bin/world01/area038.emi", 38},
        {"bin/world01/area075.emi", 75},
        {"bin/world02/area113.emi", 113},
        {"bin/world03/area114.emi", 114},
        {"bin/world03/area151.emi", 151},
        {"bin/world04/area152.emi", 152},
    }};
    for (const auto& [path, expected] : kAreas) {
        u32 parsed = 999;
        CHECK(CanonicalFieldArea(path, parsed));
        CHECK(parsed == expected);
    }
    for (const auto* path : {"bin/world04/area000.emi", "bin/world00/area038.emi", "bin/world05/area199.emi",
                             "bin/world00/area00a.emi", "bin/world0a/area001.emi", "bin/world00/area001.emi;"}) {
        u32 parsed = 42;
        CHECK_FALSE(CanonicalFieldArea(path, parsed));
        CHECK(parsed == 42);
    }

    const auto fixture = MakeAreaFixture(3);
    EmiArchive archive;
    const auto add = [&](u32 address, const Bytes& payload) {
        EmiEntry entry;
        entry.ram_ptr = address;
        entry.payload = payload;
        archive.entries.push_back(std::move(entry));
    };
    add(kUsaAddresses.map, Bytes(105));
    add(kUsaAddresses.cells, Bytes(5000, byte{1}));
    add(kUsaAddresses.actors, fixture.scenes);
    add(kUsaAddresses.modules[6], fixture.module);

    FieldArchiveEntries entries;
    REQUIRE(CanonicalFieldEntries(archive, 3, entries));
    CHECK(entries.map_index == 0);
    CHECK(entries.cells_index == 1);
    CHECK(entries.scenes_index == 2);
    CHECK(entries.module_index == 3);
    CHECK(entries.map == archive.entries.data());
    CHECK_FALSE(CanonicalFieldEntries(archive, 2, entries));

    CHECK_FALSE(CanonicalFieldEntries(archive, 200, entries));

    for (usize index = 0; index < archive.entries.size(); ++index) {
        auto duplicate = archive;
        duplicate.entries.push_back(duplicate.entries[index]);
        CHECK_FALSE(CanonicalFieldEntries(duplicate, 3, entries));

        auto missing = archive;
        missing.entries.erase(missing.entries.begin() + static_cast<isize>(index));
        CHECK_FALSE(CanonicalFieldEntries(missing, 3, entries));

        auto mistyped = archive;
        mistyped.entries[index].file_type = 1;
        CHECK_FALSE(CanonicalFieldEntries(mistyped, 3, entries));
    }

    auto extra = archive;
    EmiEntry unrelated;
    unrelated.ram_ptr = 0x12345678u;
    unrelated.payload = Bytes(4);
    extra.entries.insert(extra.entries.begin(), std::move(unrelated));
    REQUIRE(CanonicalFieldEntries(extra, 3, entries));
    CHECK(entries.map_index == 1);
    CHECK(entries.cells_index == 2);
    CHECK(entries.scenes_index == 3);
    CHECK(entries.module_index == 4);

    auto short_module = archive;
    short_module.entries[3].payload.resize(3);
    CHECK_FALSE(CanonicalFieldEntries(short_module, 3, entries));
}

} // namespace
