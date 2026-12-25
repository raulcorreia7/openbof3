#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/import/field_map_patch.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <doctest/doctest.h>
#include <span>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::assets::import;

using Bytes = std::vector<byte>;

constexpr usize kHeaderBytes = 48;

usize Align4(usize value) {
    return (value + 3u) & ~usize{3u};
}

void AppendU16(Bytes& bytes, usize value) {
    bytes.push_back(static_cast<byte>(value & 0xffu));
    bytes.push_back(static_cast<byte>((value >> 8u) & 0xffu));
}

void AppendU32(Bytes& bytes, u32 value) {
    bytes.push_back(static_cast<byte>(value & 0xffu));
    bytes.push_back(static_cast<byte>((value >> 8u) & 0xffu));
    bytes.push_back(static_cast<byte>((value >> 16u) & 0xffu));
    bytes.push_back(static_cast<byte>((value >> 24u) & 0xffu));
}

void SetU16(Bytes& bytes, usize at, usize value) {
    bytes.at(at) = static_cast<byte>(value & 0xffu);
    bytes.at(at + 1) = static_cast<byte>((value >> 8u) & 0xffu);
}

void SetU32(Bytes& bytes, usize at, u32 value) {
    bytes.at(at) = static_cast<byte>(value & 0xffu);
    bytes.at(at + 1) = static_cast<byte>((value >> 8u) & 0xffu);
    bytes.at(at + 2) = static_cast<byte>((value >> 16u) & 0xffu);
    bytes.at(at + 3) = static_cast<byte>((value >> 24u) & 0xffu);
}

byte Flipped(byte value) {
    return static_cast<byte>(std::to_integer<u8>(value) ^ 0x01u);
}

struct MapFixtureInput {
    u8 width = 3;
    u8 height = 1;
    std::array<u8, 4> rect_counts{2, 1, 0, 0};
    std::array<u8, 4> quad_counts{1, 2, 0, 0};
    std::vector<u32> descriptors{0x00000000u, 0x00000010u, 0x00000100u, 0x00000101u,
                                 0x00000800u, 0x10000100u, 0x10000801u, 0x00ab0101u};
    std::vector<u8> codes;
    std::vector<u16> grid;
    bool heights = true;
};

struct Fixture {
    Bytes bytes;
    usize corners = 0;
    usize codes = 0;
    usize code_padding = 0;
    usize grid = 0;
    usize grid_padding = 0;
    usize descriptors = 0;
    std::array<usize, 4> rects{};
    std::array<usize, 4> quads{};
    usize list_a = 0;
    usize list_b = 0;
    usize objects = 0;
    usize cells = 0;
    usize heights = 0;
};

Fixture MakeFixture(const MapFixtureInput& input = {}) {
    const usize cell_count = static_cast<usize>(input.width) * input.height;
    const usize corners = kHeaderBytes;
    const usize codes = corners + 4 * cell_count;
    const usize codes_padded = codes + Align4(cell_count);
    const usize grid = codes_padded;
    const usize grid_padded = grid + Align4(2 * cell_count);

    Bytes bytes(kHeaderBytes, byte{});
    bytes.resize(codes_padded, byte{});
    for (usize cell = 0; cell < cell_count; ++cell) {
        bytes.at(codes + cell) = static_cast<byte>(input.codes.empty() ? u8{0x20} : input.codes.at(cell));
    }
    for (usize at = codes + cell_count; at < codes_padded; ++at) bytes.at(at) = byte{0xe5};

    bytes.resize(grid_padded, byte{});
    for (usize cell = 0; cell < cell_count; ++cell) {
        SetU16(bytes, grid + 2 * cell, input.grid.empty() ? u16{0} : input.grid.at(cell));
    }
    for (usize at = grid + 2 * cell_count; at < grid_padded; ++at) bytes.at(at) = byte{0xd5};

    Fixture fixture;
    fixture.descriptors = bytes.size();
    for (u32 word : input.descriptors) AppendU32(bytes, word);
    for (usize bank = 0; bank < 4; ++bank) {
        fixture.rects[bank] = bytes.size();
        for (usize i = 0; i < static_cast<usize>(input.rect_counts[bank]) * 4; ++i) {
            bytes.push_back(static_cast<byte>(0x20u + i));
        }
        fixture.quads[bank] = bytes.size();
        for (usize i = 0; i < static_cast<usize>(input.quad_counts[bank]) * 8; ++i) {
            bytes.push_back(static_cast<byte>(0x60u + i));
        }
    }

    fixture.list_a = bytes.size();
    AppendU16(bytes, 0x2211u);
    bytes.push_back(byte{0x01});
    bytes.push_back(byte{0x33});
    AppendU32(bytes, 0u);

    fixture.list_b = bytes.size();
    AppendU16(bytes, 0x5544u);
    bytes.push_back(byte{0x02});
    bytes.push_back(byte{0x66});
    AppendU32(bytes, 0x12345678u);
    AppendU32(bytes, 0u);

    fixture.objects = bytes.size();
    AppendU16(bytes, 0x1234u);
    AppendU16(bytes, 1u);
    AppendU32(bytes, 0xcafebabeu);
    AppendU32(bytes, 0u);

    fixture.cells = bytes.size();
    bytes.push_back(byte{1});
    bytes.push_back(byte{2});
    AppendU16(bytes, 2u);
    AppendU16(bytes, 0x8877u);
    bytes.push_back(byte{0x01});
    bytes.push_back(byte{0x99});
    AppendU32(bytes, 0u);

    fixture.heights = bytes.size();
    if (input.heights) {
        for (usize cell = 0; cell < cell_count; ++cell) {
            bytes.push_back(static_cast<byte>(0x11u + cell));
        }
    }

    bytes[0] = static_cast<byte>(input.width);
    bytes[1] = static_cast<byte>(input.height);
    SetU16(bytes, 2, grid / 4);
    for (usize bank = 0; bank < 4; ++bank) {
        SetU16(bytes, 4 + 4 * bank, fixture.rects[bank] / 4);
        SetU16(bytes, 6 + 4 * bank, fixture.quads[bank] / 4);
    }
    SetU16(bytes, 20, codes / 4);
    SetU16(bytes, 22, 0x0111u);
    SetU16(bytes, 24, 0x0222u);
    SetU16(bytes, 26, 0x4210u);
    SetU16(bytes, 28, 0x1234u);
    SetU16(bytes, 30, 0x2345u);
    SetU16(bytes, 32, fixture.list_a / 4);
    SetU16(bytes, 34, fixture.list_b / 4);
    SetU16(bytes, 36, fixture.cells / 4);
    SetU16(bytes, 38, 0x0333u);
    SetU16(bytes, 40, fixture.objects / 4);
    SetU16(bytes, 42, fixture.heights / 4);
    SetU16(bytes, 44, 0x0444u);
    SetU16(bytes, 46, 0x0555u);

    fixture.corners = corners;
    fixture.codes = codes;
    fixture.code_padding = codes + cell_count;
    fixture.grid = grid;
    fixture.grid_padding = grid + 2 * cell_count;
    fixture.bytes = std::move(bytes);
    return fixture;
}

bool Accepts(const Bytes& original, const Bytes& candidate) {
    return ValidFieldMap(std::span<const byte>(original), std::span<const byte>(candidate));
}

TEST_CASE("Field map fixture round-trips through the sdk/content decoder") {
    const auto fixture = MakeFixture();
    CHECK(bof3::assets::formats::EncodeArea(bof3::assets::formats::ParseArea(fixture.bytes)) == fixture.bytes);
    MapFixtureInput input;
    input.heights = false;
    const auto without_heights = MakeFixture(input);
    CHECK(bof3::assets::formats::EncodeArea(bof3::assets::formats::ParseArea(without_heights.bytes)) ==
          without_heights.bytes);
}

TEST_CASE("Field map accepts external pack overlay edits") {
    const auto fixture = MakeFixture();
    const auto& original = fixture.bytes;
    SUBCASE("identical map") {
        CHECK(Accepts(original, original));
    }

    SUBCASE("cell corner heights") {
        auto candidate = original;
        candidate.at(fixture.corners) = byte{0x7f};
        candidate.at(fixture.corners + 4 * 3 - 1) = byte{0x80};
        CHECK(Accepts(original, candidate));
    }

    SUBCASE("height bytes") {
        auto candidate = original;
        candidate.at(fixture.heights) = byte{0x80};
        candidate.at(fixture.heights + 2) = byte{0x7f};
        CHECK(Accepts(original, candidate));
    }

    SUBCASE("known terrain codes") {
        constexpr std::array<u8, 26> kCodes = {0x00, 0x10, 0x11, 0x20, 0x2f, 0x30, 0x50, 0x55, 0x70,
                                               0x7f, 0x80, 0x88, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa6,
                                               0xa7, 0xae, 0xaf, 0xb0, 0xb8, 0xc0, 0xf0, 0xfd};
        for (u8 code : kCodes) {
            auto candidate = original;
            candidate.at(fixture.codes + 1) = static_cast<byte>(code);
            CHECK_MESSAGE(Accepts(original, candidate), code);
        }
    }

    SUBCASE("grid entries inside the descriptor table") {
        for (u16 value : {u16{1}, u16{7}}) {
            auto candidate = original;
            SetU16(candidate, fixture.grid, value);
            CHECK(Accepts(original, candidate));
        }
    }

    SUBCASE("valid tile descriptor references") {
        struct Edit {
            usize index;
            u32 word;
        };
        constexpr std::array<Edit, 8> kEdits = {{
            {0, 0x30000042u},
            {1, 0x00000100u},
            {2, 0x00000101u},
            {3, 0x10000100u},
            {4, 0x0abc0800u},
            {5, 0x100f0100u},
            {6, 0x100f0801u},
            {7, 0x00000000u},
        }};
        for (const auto edit : kEdits) {
            auto candidate = original;
            SetU32(candidate, fixture.descriptors + 4 * edit.index, edit.word);
            CHECK_MESSAGE(Accepts(original, candidate), edit.index);
        }
    }
}

TEST_CASE("Field map rejects unknown terrain codes and out-of-range grid cells") {
    const auto fixture = MakeFixture();
    const auto& original = fixture.bytes;

    SUBCASE("unknown terrain codes") {
        constexpr std::array<u8, 10> kCodes = {0x01, 0x12, 0x40, 0x56, 0x89, 0xa5, 0xb9, 0xc1, 0xfe, 0xff};
        for (u8 code : kCodes) {
            auto candidate = original;
            candidate.at(fixture.codes) = static_cast<byte>(code);
            CHECK_MESSAGE(!Accepts(original, candidate), code);
        }
    }

    SUBCASE("unchanged unknown terrain code is preserved") {
        MapFixtureInput input;
        input.codes = {0x40, 0x20, 0xfd};
        const auto base = MakeFixture(input);
        CHECK(Accepts(base.bytes, base.bytes));
        auto candidate = base.bytes;
        candidate.at(base.codes) = byte{0x41};
        CHECK_FALSE(Accepts(base.bytes, candidate));
        candidate.at(base.codes) = byte{0x55};
        CHECK(Accepts(base.bytes, candidate));
    }

    SUBCASE("grid entry outside the descriptor table") {
        auto candidate = original;
        SetU16(candidate, fixture.grid, 8);
        CHECK_FALSE(Accepts(original, candidate));
        SetU16(candidate, fixture.grid, 0xffff);
        CHECK_FALSE(Accepts(original, candidate));
        SetU16(candidate, fixture.grid, 7);
        CHECK(Accepts(original, candidate));
        SetU16(candidate, fixture.grid, 0);
        CHECK(Accepts(original, candidate));
    }

    SUBCASE("unchanged out-of-range grid entry is preserved") {
        MapFixtureInput input;
        input.grid = {99, 1, 7};
        const auto base = MakeFixture(input);
        CHECK(Accepts(base.bytes, base.bytes));
        auto candidate = base.bytes;
        SetU16(candidate, base.grid, 98);
        CHECK_FALSE(Accepts(base.bytes, candidate));
        SetU16(candidate, base.grid, 0);
        CHECK(Accepts(base.bytes, candidate));
        candidate = base.bytes;
        SetU16(candidate, base.grid + 4, 8);
        CHECK_FALSE(Accepts(base.bytes, candidate));
        SetU16(candidate, base.grid + 4, 0);
        CHECK(Accepts(base.bytes, candidate));
    }

    SUBCASE("empty descriptor table only accepts grid zero") {
        MapFixtureInput input;
        input.descriptors.clear();
        input.rect_counts = {};
        input.quad_counts = {};
        input.grid = {3, 0, 0};
        const auto base = MakeFixture(input);
        CHECK(Accepts(base.bytes, base.bytes));
        auto candidate = base.bytes;
        SetU16(candidate, base.grid, 0);
        CHECK(Accepts(base.bytes, candidate));
        SetU16(candidate, base.grid, 2);
        CHECK_FALSE(Accepts(base.bytes, candidate));
        SetU16(candidate, base.grid + 2, 1);
        CHECK_FALSE(Accepts(base.bytes, candidate));
    }
}

TEST_CASE("Field map validates changed tile descriptor references") {
    const auto fixture = MakeFixture();
    const auto& original = fixture.bytes;

    SUBCASE("invalid rectangle and quad references") {
        struct Reject {
            usize index;
            u32 word;
        };
        constexpr std::array<Reject, 9> kRejects = {{
            {0, 0x00000102u},
            {1, 0x10000101u},
            {2, 0x20000100u},
            {3, 0x00000801u},
            {4, 0x10000802u},
            {5, 0x20000800u},
            {6, 0x30000701u},
            {7, 0x000007ffu},
            {0, 0x00000001u | 0x00000800u},
        }};
        for (const auto reject : kRejects) {
            auto candidate = original;
            const usize at = fixture.descriptors + 4 * reject.index;
            SetU32(candidate, at, reject.word);
            CHECK_MESSAGE(!Accepts(original, candidate), reject.index);
        }
    }

    SUBCASE("unchanged invalid references are preserved") {
        MapFixtureInput input;
        input.descriptors = {0x00000102u, 0x10000101u, 0x00000801u};
        const auto base = MakeFixture(input);
        CHECK(Accepts(base.bytes, base.bytes));
        auto candidate = base.bytes;
        SetU32(candidate, base.descriptors, 0x00000103u);
        CHECK_FALSE(Accepts(base.bytes, candidate));
        SetU32(candidate, base.descriptors, 0x00000101u);
        CHECK(Accepts(base.bytes, candidate));
        candidate = base.bytes;
        SetU32(candidate, base.descriptors + 8, 0x00000100u);
        CHECK(Accepts(base.bytes, candidate));
    }

    SUBCASE("rectangle kind boundary") {
        auto candidate = original;
        SetU32(candidate, fixture.descriptors, 0x00000700u);
        CHECK(Accepts(original, candidate));
        SetU32(candidate, fixture.descriptors, 0x00000100u);
        CHECK(Accepts(original, candidate));
    }
}

TEST_CASE("Field map rejects changes outside editable map fields") {
    const auto fixture = MakeFixture();
    const auto& original = fixture.bytes;

    SUBCASE("dimensions") {
        MapFixtureInput input;
        input.width = 1;
        input.height = 3;
        const auto candidate = MakeFixture(input).bytes;
        CHECK_FALSE(Accepts(original, candidate));
    }

    SUBCASE("descriptor table length") {
        MapFixtureInput input;
        input.descriptors.push_back(0u);
        const auto candidate = MakeFixture(input).bytes;
        CHECK_FALSE(Accepts(original, candidate));
    }

    SUBCASE("height table presence") {
        MapFixtureInput input;
        input.heights = false;
        auto candidate = MakeFixture(input).bytes;
        CHECK_FALSE(Accepts(original, candidate));
        candidate = MakeFixture().bytes;
        CHECK_FALSE(Accepts(MakeFixture(input).bytes, candidate));
    }

    SUBCASE("header colours, scroll and reserved words") {
        for (usize at : {22u, 24u, 26u, 28u, 30u, 38u, 44u, 46u}) {
            auto candidate = original;
            candidate.at(at) = Flipped(candidate.at(at));
            CHECK_MESSAGE(!Accepts(original, candidate), at);
        }
    }

    SUBCASE("rectangle and quad tables") {
        for (usize at : {fixture.rects[0], fixture.quads[0] + 7, fixture.rects[1], fixture.quads[1] + 15}) {
            auto candidate = original;
            candidate.at(at) = Flipped(candidate.at(at));
            CHECK_MESSAGE(!Accepts(original, candidate), at);
        }
    }

    SUBCASE("code and grid padding") {
        for (usize at : {fixture.code_padding, fixture.grid_padding, fixture.grid_padding + 1}) {
            auto candidate = original;
            candidate.at(at) = Flipped(candidate.at(at));
            CHECK_MESSAGE(!Accepts(original, candidate), at);
        }
    }

    SUBCASE("record lists, objects and cells") {
        for (usize at : {fixture.list_a + 3, fixture.list_b + 4, fixture.objects, fixture.objects + 4,
                         fixture.cells + 1, fixture.cells + 5}) {
            auto candidate = original;
            candidate.at(at) = Flipped(candidate.at(at));
            CHECK_MESSAGE(!Accepts(original, candidate), at);
        }
    }

    SUBCASE("malformed and resized payloads") {
        auto candidate = original;
        candidate.at(2) = byte{0};
        CHECK_FALSE(Accepts(original, candidate));
        candidate = original;
        SetU16(candidate, 20, 0);
        CHECK_FALSE(Accepts(original, candidate));
        candidate = original;
        candidate.at(fixture.list_a + 4) = byte{1};
        CHECK_FALSE(Accepts(original, candidate));
        const Bytes shorter(original.begin(), original.end() - 1);
        CHECK_FALSE(Accepts(original, shorter));
        auto longer = original;
        longer.push_back(byte{0});
        CHECK_FALSE(Accepts(original, longer));
        CHECK_FALSE(Accepts(original, Bytes{}));
        CHECK_FALSE(Accepts(Bytes{}, original));
    }
}

} // namespace
