#include <bof3/ui_utilities.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>

namespace {

using bof3::u16;
using bof3::u32;
using bof3::u8;

TEST_CASE("ui_utilities clear_format_buffer zeroes only the first 32 bytes") {
    std::array<u8, 48> buffer{};
    buffer.fill(0xA5u);

    bof3::ui::clear_format_buffer(std::span<u8, bof3::ui::kTextFormatBufferBytes>{
        buffer.data(), bof3::ui::kTextFormatBufferBytes});

    for (std::size_t i = 0; i < 32u; ++i) {
        CHECK(buffer[i] == 0u);
    }
    for (std::size_t i = 32u; i < buffer.size(); ++i) {
        CHECK(buffer[i] == 0xA5u);
    }
}

TEST_CASE("ui_utilities set_message_variable clamps at 31 bytes and always NUL-terminates") {
    std::array<u8, bof3::ui::kTextVariableSlots * bof3::ui::kTextVariableLength> vars{};
    vars.fill(0xCCu);

    std::array<u8, 40> src{};
    for (std::size_t i = 0; i < src.size(); ++i) {
        src[i] = static_cast<u8>('A' + (i % 26));
    }

    // Zero length writes only NUL terminator in target slot.
    bof3::ui::set_message_variable(vars.data(), 2u, 0u, src.data());
    CHECK(vars[2u * 32u] == 0u);
    CHECK(vars[2u * 32u + 1u] == 0xCCu);
    CHECK(vars[1u * 32u + 31u] == 0xCCu);

    // Normal length copies exact bytes plus terminator.
    bof3::ui::set_message_variable(vars.data(), 0u, 8u, src.data());
    CHECK(std::memcmp(vars.data(), src.data(), 8u) == 0);
    CHECK(vars[8] == 0u);
    CHECK(vars[9] == 0xCCu);

    // Exact boundary length 31.
    bof3::ui::set_message_variable(vars.data(), 5u, 31u, src.data());
    CHECK(std::memcmp(vars.data() + 5u * 32u, src.data(), 31u) == 0);
    CHECK(vars[5u * 32u + 31u] == 0u);

    // Length 32 and 255 clamp to 31 so slot terminator stays in bounds.
    bof3::ui::set_message_variable(vars.data(), 15u, 32u, src.data());
    CHECK(std::memcmp(vars.data() + 15u * 32u, src.data(), 31u) == 0);
    CHECK(vars[15u * 32u + 31u] == 0u);

    vars.fill(0xDDu);
    bof3::ui::set_message_variable(vars.data(), 3u, 255u, src.data());
    CHECK(std::memcmp(vars.data() + 3u * 32u, src.data(), 31u) == 0);
    CHECK(vars[3u * 32u + 31u] == 0u);
    CHECK(vars[4u * 32u] == 0xDDu);

    // Overlapping forward copy matches byte-by-byte retail loop.
    std::array<u8, 64> overlap{};
    overlap[0] = 0x42u;
    overlap[1] = 0x01u;
    overlap[2] = 0x02u;
    bof3::ui::set_message_variable(overlap.data(), 0u, 4u, overlap.data());
    CHECK(overlap[0] == 0x42u);
    CHECK(overlap[1] == 0x01u);
    CHECK(overlap[2] == 0x02u);
    CHECK(overlap[3] == 0x00u);
    CHECK(overlap[4] == 0x00u);

    bof3::ui::set_message_variable(overlap.data(), 0u, 4u, overlap.data() + 1u);
    CHECK(overlap[0] == 0x01u);
    CHECK(overlap[1] == 0x02u);
    CHECK(overlap[2] == 0x00u);
    CHECK(overlap[3] == 0x00u);
    CHECK(overlap[4] == 0x00u);

    std::array<u8, 64> propagate{};
    propagate[31] = 0x11u;
    propagate[32] = 0x22u;
    propagate[33] = 0x33u;
    bof3::ui::set_message_variable(propagate.data(), 1u, 3u, propagate.data() + 31u);
    CHECK(propagate[32] == 0x11u);
    CHECK(propagate[33] == 0x11u);
    CHECK(propagate[34] == 0x11u);
    CHECK(propagate[35] == 0x00u);
}

TEST_CASE("ui_utilities resolve_shared_message decodes group and string offsets little-endian") {
    auto write_u32 = [](u8* p, u32 v) {
        p[0] = static_cast<u8>(v & 0xFFu);
        p[1] = static_cast<u8>((v >> 8u) & 0xFFu);
        p[2] = static_cast<u8>((v >> 16u) & 0xFFu);
        p[3] = static_cast<u8>((v >> 24u) & 0xFFu);
    };
    auto write_u16 = [](u8* p, u16 v) {
        p[0] = static_cast<u8>(v & 0xFFu);
        p[1] = static_cast<u8>((v >> 8u) & 0xFFu);
    };

    std::array<u8, 64> table{};
    write_u32(table.data() + 0u, 16u);
    write_u32(table.data() + 4u, 32u);
    write_u32(table.data() + 8u, 48u);
    write_u32(table.data() + 12u, 48u);

    // Group 0: two strings at relative offsets 4 and 8.
    write_u16(table.data() + 16u, 4u);
    write_u16(table.data() + 18u, 8u);
    std::memcpy(table.data() + 20u, "HI\0", 3u);
    std::memcpy(table.data() + 24u, "OK\0", 3u);

    // Group 1: index 0 points to relative offset 4.
    write_u16(table.data() + 32u, 4u);
    std::memcpy(table.data() + 36u, "GO\0", 3u);

    const auto entry0 = bof3::ui::resolve_shared_message(table.data(), 0x0001u);
    CHECK(entry0.group == 0u);
    CHECK(entry0.index == 1u);
    CHECK(entry0.text == table.data() + 24u);
    CHECK(std::strcmp(reinterpret_cast<const char*>(entry0.text), "OK") == 0);

    // Group 1 with high bits above bit 15 masked out (group & 3).
    const auto entry1 = bof3::ui::resolve_shared_message(table.data(), 0x14000u);
    CHECK(entry1.group == 1u);
    CHECK(entry1.index == 0u);
    CHECK(entry1.text == table.data() + 36u);
    CHECK(std::strcmp(reinterpret_cast<const char*>(entry1.text), "GO") == 0);
}

TEST_CASE("ui_utilities step_scroll_list matches scroll down, up, idle and byte wrap behavior") {
    // Scroll down full 3-step cycle (hi=1): 0x10 -> 0x14 -> 0x18 -> 0x00.
    u8 first_row = 5u;
    u8 scroll_y = 99u;
    u8 extra_rows = 99u;
    u8 scroll = 0x10u;

    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 5);
    CHECK(first_row == 6u);
    CHECK(scroll_y == static_cast<u8>(-4));
    CHECK(extra_rows == 1u);
    CHECK(scroll == 0x14u);

    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 5);
    CHECK(first_row == 6u);
    CHECK(scroll_y == static_cast<u8>(-8));
    CHECK(extra_rows == 1u);
    CHECK(scroll == 0x18u);

    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 6);
    CHECK(first_row == 6u);
    CHECK(scroll_y == 0u);
    CHECK(extra_rows == 0u);
    CHECK(scroll == 0x00u);

    // Idle preserves scroll nibble state and clears scroll_y/extra_rows.
    scroll = 0x25u;
    scroll_y = 7u;
    extra_rows = 1u;
    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 6);
    CHECK(scroll_y == 0u);
    CHECK(extra_rows == 0u);
    CHECK(scroll == 0x25u);

    // Scroll up full 3-step cycle (hi=0xF): 0xF0 -> 0xF8 -> 0xF4 -> 0x00.
    scroll = 0xF0u;
    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 5);
    CHECK(first_row == 5u);
    CHECK(scroll_y == static_cast<u8>(-8));
    CHECK(extra_rows == 1u);
    CHECK(scroll == 0xF8u);

    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 5);
    CHECK(first_row == 5u);
    CHECK(scroll_y == static_cast<u8>(-4));
    CHECK(extra_rows == 1u);
    CHECK(scroll == 0xF4u);

    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 5);
    CHECK(first_row == 5u);
    CHECK(scroll_y == 0u);
    CHECK(extra_rows == 0u);
    CHECK(scroll == 0x00u);

    // Row 0 wraps to 255 on scroll up and back to 0 on scroll down.
    first_row = 0u;
    scroll = 0xF0u;
    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 255);
    CHECK(first_row == 255u);
    scroll = 0x10u;
    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 255);
    CHECK(first_row == 0u);

    // Non-multiple-of-4 upward nibble wraps u8 cleanly.
    first_row = 3u;
    scroll = 0xF2u;
    CHECK(bof3::ui::step_scroll_list(first_row, scroll_y, extra_rows, scroll) == 3);
    CHECK(scroll_y == 2u);
    CHECK(extra_rows == 1u);
    CHECK(scroll == 0xEEu);
}

} // namespace
