#include <content/retail/memcard.hpp>

#include <doctest/doctest.h>

#include <array>
#include <stdexcept>
#include <vector>

using namespace content::retail;

TEST_CASE("sdk_content_retail_memcard") {
    auto card = make_blank_memcard();
    REQUIRE(card.size() == memcard_size);
    CHECK(validate_memcard(card));

    const auto frame0 = std::span<const std::byte, memcard_frame_size>(card.data(), memcard_frame_size);
    const auto frame1 =
        std::span<const std::byte, memcard_frame_size>(card.data() + memcard_frame_size, memcard_frame_size);
    CHECK(memcard_frame_checksum(frame0) == 0x0EU);
    CHECK(memcard_frame_checksum(frame1) == 0xA0U);

    const auto blank_slot1 = read_memcard_slot(card, 1U);
    CHECK_FALSE(blank_slot1.info.occupied);
    CHECK(blank_slot1.info.state == memcard_state_free);
    CHECK(blank_slot1.info.filename.empty());

    std::array<std::byte, memcard_block_size> payload{};
    payload[0] = std::byte{'S'};
    payload[1] = std::byte{'C'};
    payload[memcard_block_size - 1U] = std::byte{0x5AU};

    write_memcard_slot(card, 1U, "BASLUS-00422TEST", payload);
    CHECK(validate_memcard(card));

    const auto written = read_memcard_slot(card, 1U);
    CHECK(written.info.occupied);
    CHECK(written.info.state == memcard_state_in_use_first);
    CHECK(written.info.size == memcard_block_size);
    CHECK(written.info.next_block == memcard_next_block_end);
    CHECK(written.info.filename == "BASLUS-00422TEST");
    CHECK(written.data == payload);

    // Overwriting an existing single-block slot with empty payload clears its data block.
    write_memcard_slot(card, 1U, "BASLUS-00422TEST");
    CHECK(validate_memcard(card));
    const auto cleared = read_memcard_slot(card, 1U);
    CHECK(cleared.data[0] == std::byte{0});
    CHECK(cleared.data[memcard_block_size - 1U] == std::byte{0});

    // Corruption detection: bad magic, bad frame checksum, bad test-sector mirror, bad directory state.
    {
        auto bad = card;
        bad[0] = std::byte{'X'};
        CHECK_FALSE(validate_memcard(bad));
    }
    {
        auto bad = card;
        bad[memcard_frame_size + 5U] ^= std::byte{0x01};
        CHECK_FALSE(validate_memcard(bad));
        CHECK_THROWS_AS(read_memcard_slot(bad, 1U), std::runtime_error);
    }
    {
        auto bad = card;
        bad[63U * memcard_frame_size] ^= std::byte{0x01};
        CHECK_FALSE(validate_memcard(bad));
    }
    {
        auto bad = card;
        bad[memcard_frame_size] = std::byte{0x77};
        bad[memcard_frame_size + memcard_frame_size - 1U] = std::byte{
            memcard_frame_checksum(std::span<const std::byte, memcard_frame_size>(
                bad.data() + memcard_frame_size, memcard_frame_size))};
        CHECK_FALSE(validate_memcard(bad));
    }
    {
        auto multi = make_blank_memcard();
        multi[memcard_frame_size] = std::byte{0x52};
        multi[memcard_frame_size + memcard_frame_size - 1U] = std::byte{
            memcard_frame_checksum(std::span<const std::byte, memcard_frame_size>(
                multi.data() + memcard_frame_size, memcard_frame_size))};
        CHECK_THROWS_AS(write_memcard_slot(multi, 1U, "BASLUS-00422TEST"), std::runtime_error);
    }

    CHECK_FALSE(validate_memcard(std::span<const std::byte>(card).first(memcard_size - 1U)));
    CHECK_THROWS_AS(read_memcard_slot_info(card, 0U), std::out_of_range);
    CHECK_THROWS_AS(read_memcard_slot_info(card, 16U), std::out_of_range);
    CHECK_THROWS_AS(write_memcard_slot(card, 1U, ""), std::invalid_argument);
    CHECK_THROWS_AS(write_memcard_slot(card, 1U, "123456789012345678901"), std::invalid_argument);
    CHECK_THROWS_AS(write_memcard_slot(card, 1U, "BASLUS-00422TEST", std::span<const std::byte>(payload).first(16U)),
                    std::invalid_argument);
}
