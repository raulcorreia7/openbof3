#include <content/retail/memcard.hpp>
#include <content/retail/memcard_save_bridge.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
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
        bad[memcard_frame_size + memcard_frame_size - 1U] = std::byte{memcard_frame_checksum(
            std::span<const std::byte, memcard_frame_size>(bad.data() + memcard_frame_size, memcard_frame_size))};
        CHECK_FALSE(validate_memcard(bad));
    }
    {
        auto multi = make_blank_memcard();
        multi[memcard_frame_size] = std::byte{0x52};
        multi[memcard_frame_size + memcard_frame_size - 1U] = std::byte{memcard_frame_checksum(
            std::span<const std::byte, memcard_frame_size>(multi.data() + memcard_frame_size, memcard_frame_size))};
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

TEST_CASE("sdk_content_retail_memcard_multiblock_and_bridge") {
    CHECK(detect_memcard_image_format("slot1.mcr") == MemCardImageFormat::Mcr);
    CHECK(detect_memcard_image_format("CARD.MCD") == MemCardImageFormat::Mcd);
    CHECK(detect_memcard_image_format("game.Srm") == MemCardImageFormat::Srm);
    CHECK(detect_memcard_image_format("save.bin") == MemCardImageFormat::Unknown);

    auto make_bytes = [](usize n, u8 seed) {
        std::vector<std::byte> out(n);
        for (usize i = 0; i < n; ++i) {
            out[i] = static_cast<std::byte>((static_cast<usize>(seed) + (i * 13U)) & 0xFFU);
        }
        return out;
    };

    auto card = make_blank_memcard();
    const auto save_a = make_bytes(memcard_block_size, 1U);
    const auto save_b = make_bytes(memcard_block_size * 2U + 123U, 7U); // 3 blocks
    const u32 slot_a = write_memcard_save(card, "BASLUS-00422A", save_a, 1U);
    const u32 slot_b = write_memcard_save(card, "BASLUS-00422B", save_b);
    CHECK(slot_a == 1U);
    CHECK(slot_b == 2U);
    CHECK(validate_memcard(card));

    const auto loaded_b = read_memcard_save(card, slot_b);
    CHECK(loaded_b.blocks.size() == 3U);
    CHECK(loaded_b.data.size() == memcard_block_size * 3U);
    CHECK(std::equal(save_b.begin(), save_b.end(), loaded_b.data.begin()));

    // Delete slot 1, then allocate a 2-block save that fragments across slot 1 -> slot 5.
    delete_memcard_save(card, slot_a);
    CHECK(validate_memcard(card));
    const auto save_c = make_bytes(memcard_block_size + 50U, 19U);
    const u32 slot_c = write_memcard_save(card, "BASLUS-00422C", save_c);
    CHECK(slot_c == 1U);
    CHECK(validate_memcard(card));
    const auto loaded_c = read_memcard_save(card, slot_c);
    CHECK(loaded_c.blocks == std::vector<u32>{1U, 5U});
    CHECK(std::equal(save_c.begin(), save_c.end(), loaded_c.data.begin()));

    // Cyclic chain corruption is rejected.
    {
        auto cyclic = card;
        constexpr usize kFrame1Next = memcard_frame_size + 8U;
        cyclic[kFrame1Next] = std::byte{0x00};
        cyclic[kFrame1Next + 1U] = std::byte{0x00};
        cyclic[memcard_frame_size + memcard_frame_size - 1U] = std::byte{memcard_frame_checksum(
            std::span<const std::byte, memcard_frame_size>(cyclic.data() + memcard_frame_size, memcard_frame_size))};
        CHECK_THROWS_AS((void)read_memcard_save(cyclic, 1U), std::runtime_error);
    }

    // Full bridge round-trip: PS1 card -> SaveArchive (+ModData/+DlcData) -> encode/decode -> PS1 card.
    auto imported = import_memcard_to_archive(card, "retro-profile");
    REQUIRE(imported.has_value());
    CHECK(imported->schema_version == foundation::io::kSaveArchiveSchemaVersion);
    REQUIRE(imported->slots.size() == 2U);
    imported->slots[0].upsert_section({
        .kind = foundation::io::SectionKind::ModData,
        .schema_version = 1U,
        .namespace_id = "mod.extra",
        .data = make_bytes(16U, 99U),
    });

    const auto archive_bytes = foundation::io::encode_save_archive(*imported);
    REQUIRE(archive_bytes.has_value());
    const auto redecoded = foundation::io::decode_save_archive(*archive_bytes);
    REQUIRE(redecoded.has_value());

    const auto exported_card = export_archive_to_memcard(*redecoded);
    REQUIRE(exported_card.has_value());
    CHECK(validate_memcard(*exported_card));
    const auto reimported = import_memcard_to_archive(*exported_card);
    REQUIRE(reimported.has_value());
    REQUIRE(reimported->slots.size() == 2U);
    CHECK(reimported->find_slot("BASLUS-00422B")->payload == loaded_b.data);
    CHECK(reimported->find_slot("BASLUS-00422C")->payload == loaded_c.data);

    // Over-capacity archive fails cleanly instead of silently truncating.
    foundation::io::SaveArchive big;
    for (u32 i = 0; i < 16U; ++i) {
        big.slots.push_back(
            {.id = "s" + std::to_string(i), .title = "S", .payload = make_bytes(64U, static_cast<u8>(i))});
    }
    CHECK_FALSE(export_archive_to_memcard(big).has_value());
}
