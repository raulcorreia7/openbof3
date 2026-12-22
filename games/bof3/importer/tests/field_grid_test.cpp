#include <bof3/types.hpp>

#include "../src/field_grid.hpp"

#include <array>
#include <cstddef>
#include <doctest/doctest.h>
#include <span>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::importer;

using Grid = std::array<byte, 5000>;

Grid filled(byte value) {
    Grid grid{};
    grid.fill(value);
    return grid;
}

TEST_CASE("Field grid accepts edits inside the addressable cells") {
    const auto original = filled(byte{0x55});
    SUBCASE("identical grid") {
        CHECK(valid_field_grid(original, original, 16, 16));
    }
    SUBCASE("every cell of a 100x100 grid is editable") {
        auto candidate = original;
        candidate.fill(byte{0xAA});
        CHECK(valid_field_grid(original, candidate, 100, 100));
    }
    SUBCASE("odd cell count may change its high nibble") {
        auto candidate = original;
        candidate[0] = byte{0xAA};
        candidate[1] = byte{0xF5};
        CHECK(valid_field_grid(original, candidate, 3, 1));
    }
    SUBCASE("a zeroed grid is valid") {
        const auto zeroed = filled(byte{0x00});
        CHECK(valid_field_grid(original, zeroed, 200, 50));
    }
    SUBCASE("single cell may change its high nibble") {
        auto candidate = original;
        candidate[0] = byte{0xA5};
        CHECK(valid_field_grid(original, candidate, 1, 1));
    }
    SUBCASE("odd maximum of 9999 cells protects only the last low nibble") {
        auto candidate = original;
        candidate.fill(byte{0xAA});
        candidate[4999] = byte{0xA5};
        CHECK(valid_field_grid(original, candidate, 101, 99));
        candidate[4999] = byte{0xAA};
        CHECK_FALSE(valid_field_grid(original, candidate, 101, 99));
    }
    SUBCASE("odd 9801-cell grid protects bytes after the high nibble") {
        auto candidate = original;
        candidate.fill(byte{0xAA});
        candidate[4900] = byte{0xA5};
        for (usize i = 4901; i < candidate.size(); ++i) candidate[i] = original[i];
        CHECK(valid_field_grid(original, candidate, 99, 99));
        candidate[4901] = byte{0xAA};
        CHECK_FALSE(valid_field_grid(original, candidate, 99, 99));
    }
}

TEST_CASE("Field grid rejects changes outside the addressable cells") {
    const auto original = filled(byte{0x55});
    SUBCASE("unused tail byte changes") {
        auto candidate = original;
        candidate[8] = byte{0xAA};
        CHECK_FALSE(valid_field_grid(original, candidate, 16, 1));
    }
    SUBCASE("first tail byte of a 99x100 grid") {
        auto candidate = original;
        candidate[4950] = byte{0xAA};
        CHECK_FALSE(valid_field_grid(original, candidate, 99, 100));
    }
    SUBCASE("odd trailing low nibble changes") {
        auto candidate = original;
        candidate[1] = byte{0x5A};
        CHECK_FALSE(valid_field_grid(original, candidate, 3, 1));
    }
    SUBCASE("single cell grid protects the low nibble") {
        auto candidate = original;
        candidate[0] = byte{0x0A};
        CHECK_FALSE(valid_field_grid(original, candidate, 1, 1));
    }
    SUBCASE("single cell grid protects the tail") {
        auto candidate = original;
        candidate[1] = byte{0x54};
        candidate[0] = byte{0xA5};
        CHECK_FALSE(valid_field_grid(original, candidate, 1, 1));
    }
    SUBCASE("cell count over 10000") {
        auto candidate = original;
        CHECK_FALSE(valid_field_grid(original, candidate, 200, 51));
        CHECK_FALSE(valid_field_grid(original, candidate, 255, 255));
    }
    SUBCASE("empty dimension") {
        CHECK_FALSE(valid_field_grid(original, original, 0, 5));
        CHECK_FALSE(valid_field_grid(original, original, 5, 0));
        CHECK_FALSE(valid_field_grid(original, original, 0, 0));
    }
    SUBCASE("wrong buffer sizes") {
        const auto small = filled(byte{0x55});
        CHECK_FALSE(valid_field_grid(std::span{small}.first(4999), std::span{small}.first(4999), 4, 4));
        CHECK_FALSE(valid_field_grid(std::span{small}.first(4999), small, 4, 4));
        CHECK_FALSE(valid_field_grid(small, std::span{small}.first(4999), 4, 4));
        const std::vector<byte> large(5001, byte{0x55});
        CHECK_FALSE(valid_field_grid(std::span<const byte>(large), original, 4, 4));
        CHECK_FALSE(valid_field_grid(original, std::span<const byte>(large), 4, 4));
    }
}

} // namespace
