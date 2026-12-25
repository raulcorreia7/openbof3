#include <bof3/assets/formats/memcard.hpp>
#include <bof3/assets/formats/memcard_save_bridge.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

using namespace bof3::assets::formats;

TEST_CASE("bof3_retail_memcard") {
    auto card = MakeBlankMemcard();
    REQUIRE(card.size() == kMemcardSize);
    CHECK(ValidateMemcard(card));

    const auto frame0 = std::span<const std::byte, kMemcardFrameSize>(card.data(), kMemcardFrameSize);
    const auto frame1 =
        std::span<const std::byte, kMemcardFrameSize>(card.data() + kMemcardFrameSize, kMemcardFrameSize);
    CHECK(MemcardFrameChecksum(frame0) == 0x0EU);
    CHECK(MemcardFrameChecksum(frame1) == 0xA0U);

    const auto blank_slot1 = ReadMemcardSlot(card, 1U);
    CHECK_FALSE(blank_slot1.info.occupied);
    CHECK(blank_slot1.info.state == kMemcardStateFree);
    CHECK(blank_slot1.info.filename.empty());

    std::array<std::byte, kMemcardBlockSize> payload{};
    payload[0] = std::byte{'S'};
    payload[1] = std::byte{'C'};
    payload[kMemcardBlockSize - 1U] = std::byte{0x5AU};

    WriteMemcardSlot(card, 1U, "BASLUS-00422TEST", payload);
    CHECK(ValidateMemcard(card));

    const auto written = ReadMemcardSlot(card, 1U);
    CHECK(written.info.occupied);
    CHECK(written.info.state == kMemcardStateInUseFirst);
    CHECK(written.info.size == kMemcardBlockSize);
    CHECK(written.info.next_block == kMemcardNextBlockEnd);
    CHECK(written.info.filename == "BASLUS-00422TEST");
    CHECK(written.data == payload);

    // Overwriting an existing single-block slot with empty payload clears its data block.
    WriteMemcardSlot(card, 1U, "BASLUS-00422TEST");
    CHECK(ValidateMemcard(card));
    const auto cleared = ReadMemcardSlot(card, 1U);
    CHECK(cleared.data[0] == std::byte{0});
    CHECK(cleared.data[kMemcardBlockSize - 1U] == std::byte{0});

    // Corruption detection: bad magic, bad frame checksum, bad test-sector mirror, bad directory state.
    {
        auto bad = card;
        bad[0] = std::byte{'X'};
        CHECK_FALSE(ValidateMemcard(bad));
    }
    {
        auto bad = card;
        bad[kMemcardFrameSize + 5U] ^= std::byte{0x01};
        CHECK_FALSE(ValidateMemcard(bad));
        CHECK_THROWS_AS(ReadMemcardSlot(bad, 1U), std::runtime_error);
    }
    {
        auto bad = card;
        bad[63U * kMemcardFrameSize] ^= std::byte{0x01};
        CHECK_FALSE(ValidateMemcard(bad));
    }
    {
        auto bad = card;
        bad[kMemcardFrameSize] = std::byte{0x77};
        bad[kMemcardFrameSize + kMemcardFrameSize - 1U] = std::byte{MemcardFrameChecksum(
            std::span<const std::byte, kMemcardFrameSize>(bad.data() + kMemcardFrameSize, kMemcardFrameSize))};
        CHECK_FALSE(ValidateMemcard(bad));
    }
    {
        auto multi = MakeBlankMemcard();
        multi[kMemcardFrameSize] = std::byte{0x52};
        multi[kMemcardFrameSize + kMemcardFrameSize - 1U] = std::byte{MemcardFrameChecksum(
            std::span<const std::byte, kMemcardFrameSize>(multi.data() + kMemcardFrameSize, kMemcardFrameSize))};
        CHECK_THROWS_AS(WriteMemcardSlot(multi, 1U, "BASLUS-00422TEST"), std::runtime_error);
    }

    CHECK_FALSE(ValidateMemcard(std::span<const std::byte>(card).first(kMemcardSize - 1U)));
    CHECK_THROWS_AS(ReadMemcardSlotInfo(card, 0U), std::out_of_range);
    CHECK_THROWS_AS(ReadMemcardSlotInfo(card, 16U), std::out_of_range);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, ""), std::invalid_argument);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, "123456789012345678901"), std::invalid_argument);
    CHECK_THROWS_AS(WriteMemcardSlot(card, 1U, "BASLUS-00422TEST", std::span<const std::byte>(payload).first(16U)),
                    std::invalid_argument);
}

TEST_CASE("bof3_retail_memcard_multiblock_and_bridge") {
    CHECK(DetectMemcardImageFormat("slot1.mcr") == MemCardImageFormat::Mcr);
    CHECK(DetectMemcardImageFormat("CARD.MCD") == MemCardImageFormat::Mcd);
    CHECK(DetectMemcardImageFormat("game.Srm") == MemCardImageFormat::Srm);
    CHECK(DetectMemcardImageFormat("save.bin") == MemCardImageFormat::Unknown);

    auto make_bytes = [](usize n, u8 seed) {
        std::vector<std::byte> out(n);
        for (usize i = 0; i < n; ++i) {
            out[i] = static_cast<std::byte>((static_cast<usize>(seed) + (i * 13U)) & 0xFFU);
        }
        return out;
    };

    auto card = MakeBlankMemcard();
    const auto save_a = make_bytes(kMemcardBlockSize, 1U);
    const auto save_b = make_bytes(kMemcardBlockSize * 2U + 123U, 7U); // 3 blocks
    const u32 slot_a = WriteMemcardSave(card, "BASLUS-00422A", save_a, 1U);
    const u32 slot_b = WriteMemcardSave(card, "BASLUS-00422B", save_b);
    CHECK(slot_a == 1U);
    CHECK(slot_b == 2U);
    CHECK(ValidateMemcard(card));

    const auto loaded_b = ReadMemcardSave(card, slot_b);
    CHECK(loaded_b.blocks.size() == 3U);
    CHECK(loaded_b.data.size() == kMemcardBlockSize * 3U);
    CHECK(std::equal(save_b.begin(), save_b.end(), loaded_b.data.begin()));

    // Delete slot 1, then allocate a 2-block save that fragments across slot 1 -> slot 5.
    DeleteMemcardSave(card, slot_a);
    CHECK(ValidateMemcard(card));
    const auto save_c = make_bytes(kMemcardBlockSize + 50U, 19U);
    const u32 slot_c = WriteMemcardSave(card, "BASLUS-00422C", save_c);
    CHECK(slot_c == 1U);
    CHECK(ValidateMemcard(card));
    const auto loaded_c = ReadMemcardSave(card, slot_c);
    CHECK(loaded_c.blocks == std::vector<u32>{1U, 5U});
    CHECK(std::equal(save_c.begin(), save_c.end(), loaded_c.data.begin()));

    // Cyclic chain corruption is rejected.
    {
        auto cyclic = card;
        constexpr usize kFrame1Next = kMemcardFrameSize + 8U;
        cyclic[kFrame1Next] = std::byte{0x00};
        cyclic[kFrame1Next + 1U] = std::byte{0x00};
        cyclic[kMemcardFrameSize + kMemcardFrameSize - 1U] = std::byte{MemcardFrameChecksum(
            std::span<const std::byte, kMemcardFrameSize>(cyclic.data() + kMemcardFrameSize, kMemcardFrameSize))};
        CHECK_THROWS_AS((void)ReadMemcardSave(cyclic, 1U), std::runtime_error);
    }

    // Full bridge round-trip: PS1 card -> SaveArchive (+ModData/+DlcData) -> encode/decode -> PS1 card.
    auto imported = ImportMemcardToArchive(card, "retro-profile");
    REQUIRE(imported.has_value());
    CHECK(imported->schema_version == io::kSaveArchiveSchemaVersion);
    REQUIRE(imported->slots.size() == 2U);
    imported->slots[0].UpsertSection({
        .kind = io::SectionKind::ModData,
        .schema_version = 1U,
        .namespace_id = "mod.extra",
        .data = make_bytes(16U, 99U),
    });

    const auto archive_bytes = io::EncodeSaveArchive(*imported);
    REQUIRE(archive_bytes.has_value());
    const auto redecoded = io::DecodeSaveArchive(*archive_bytes);
    REQUIRE(redecoded.has_value());

    const auto exported_card = ExportArchiveToMemcard(*redecoded);
    REQUIRE(exported_card.has_value());
    CHECK(ValidateMemcard(*exported_card));
    const auto reimported = ImportMemcardToArchive(*exported_card);
    REQUIRE(reimported.has_value());
    REQUIRE(reimported->slots.size() == 2U);
    CHECK(reimported->FindSlot("BASLUS-00422B")->payload == loaded_b.data);
    CHECK(reimported->FindSlot("BASLUS-00422C")->payload == loaded_c.data);

    // Over-capacity archive fails cleanly instead of silently truncating.
    io::SaveArchive big;
    for (u32 i = 0; i < 16U; ++i) {
        big.slots.push_back(
            {.id = "s" + std::to_string(i), .title = "S", .payload = make_bytes(64U, static_cast<u8>(i))});
    }
    CHECK_FALSE(ExportArchiveToMemcard(big).has_value());
}
