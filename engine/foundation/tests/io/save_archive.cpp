#include <foundation/io/save_archive.hpp>

#include <doctest/doctest.h>
#include <string>
#include <vector>

using namespace foundation::io;

namespace {

std::vector<byte> make_pattern(usize count, u8 seed) {
    std::vector<byte> out(count);
    for (usize i = 0; i < count; ++i) {
        out[i] = static_cast<byte>((static_cast<usize>(seed) + (i * 17U)) & 0xFFU);
    }
    return out;
}

} // namespace

TEST_CASE("foundation_io_save_archive_dynamic_slots_and_sections") {
    SaveArchive archive;
    archive.profile_id = "player-main";
    archive.upsert_section({
        .kind = SectionKind::CoreMetadata,
        .schema_version = 1U,
        .namespace_id = "engine.profile",
        .data = make_pattern(24U, 3U),
    });

    // Exceeds classic 15-slot and 8 KiB limits cleanly.
    constexpr usize kSlotCount = 40U;
    constexpr usize kLargePayload = 32U * 1024U;
    for (usize i = 0; i < kSlotCount; ++i) {
        SaveSlotRecord slot{
            .id = "slot-" + std::to_string(i),
            .title = "Chapter " + std::to_string(i + 1U),
            .format_version = kSaveArchiveSchemaVersion,
            .updated_epoch_s = 1700000000ULL + i,
            .playtime_ms = i * 60000ULL,
            .payload = make_pattern(i == 0U ? kLargePayload : 256U + i, static_cast<u8>(i)),
            .sections = {},
        };
        if (i == 0U) {
            slot.upsert_section({
                .kind = SectionKind::ModData,
                .schema_version = 3U,
                .namespace_id = "mod.balance",
                .data = make_pattern(48U, 9U),
            });
            slot.upsert_section({
                .kind = SectionKind::DlcData,
                .schema_version = 2U,
                .namespace_id = "dlc.expansion",
                .data = make_pattern(16U, 5U),
            });
            slot.upsert_section({
                .kind = static_cast<SectionKind>(0x9001U),
                .schema_version = 7U,
                .namespace_id = "custom.vendor",
                .data = make_pattern(12U, 11U),
            });
        }
        archive.upsert_slot(std::move(slot));
    }

    const auto encoded = encode_save_archive(archive);
    REQUIRE(encoded.has_value());

    const auto decoded = decode_save_archive(*encoded);
    REQUIRE(decoded.has_value());
    CHECK(decoded->schema_version == kSaveArchiveSchemaVersion);
    CHECK(decoded->profile_id == "player-main");
    REQUIRE(decoded->slots.size() == kSlotCount);
    CHECK(decoded->find_section("engine.profile", SectionKind::CoreMetadata)->data == make_pattern(24U, 3U));

    const SaveSlotRecord* s0 = decoded->find_slot("slot-0");
    REQUIRE(s0 != nullptr);
    CHECK(s0->payload.size() == kLargePayload);
    CHECK(s0->payload == make_pattern(kLargePayload, 0U));
    CHECK(s0->find_section("mod.balance", SectionKind::ModData)->schema_version == 3U);
    CHECK(s0->find_section("dlc.expansion", SectionKind::DlcData)->schema_version == 2U);
    const SaveSection* custom = s0->find_section("custom.vendor", static_cast<SectionKind>(0x9001U));
    REQUIRE(custom != nullptr);
    CHECK(custom->schema_version == 7U);
    CHECK(custom->data == make_pattern(12U, 11U));
}

TEST_CASE("foundation_io_save_archive_errors_and_memory_store") {
    SaveArchive archive;
    archive.profile_id = "p";
    archive.slots.push_back({.id = "a", .title = "A", .payload = {}, .sections = {}});
    const auto encoded = encode_save_archive(archive);
    REQUIRE(encoded.has_value());

    // Bad magic.
    {
        auto bad = *encoded;
        bad[0] = byte{'X'};
        const auto res = decode_save_archive(bad);
        REQUIRE_FALSE(res.has_value());
        CHECK(res.error() == SaveArchiveError::InvalidMagic);
    }
    // Unsupported schema.
    {
        auto bad = *encoded;
        bad[4] = byte{2};
        const auto res = decode_save_archive(bad);
        REQUIRE_FALSE(res.has_value());
        CHECK(res.error() == SaveArchiveError::UnsupportedSchema);
    }
    // Bit-flip CRC mismatch.
    {
        auto bad = *encoded;
        bad.back() ^= byte{0x01};
        const auto res = decode_save_archive(bad);
        REQUIRE_FALSE(res.has_value());
        CHECK(res.error() == SaveArchiveError::ChecksumMismatch);
    }
    // Truncated stream and size limit.
    CHECK(decode_save_archive(ByteSpan{*encoded}.first(8U)).error() == SaveArchiveError::Truncated);
    CHECK(decode_save_archive(*encoded, {.max_archive_bytes = 8U}).error() == SaveArchiveError::SizeLimitExceeded);

    // Duplicate slot ID rejected on encode.
    archive.slots.push_back({.id = "a", .title = "Dup", .payload = {}, .sections = {}});
    CHECK(encode_save_archive(archive).error() == SaveArchiveError::DuplicateSlotId);

    // MemorySaveSlotStore CRUD.
    MemorySaveSlotStore store{"local"};
    REQUIRE(store.save_slot({.id = "s1", .title = "One", .payload = make_pattern(8U, 1U), .sections = {}}).has_value());
    REQUIRE(
        store.save_slot({.id = "s2", .title = "Two", .payload = make_pattern(16U, 2U), .sections = {}}).has_value());
    CHECK(store.list_slot_ids().size() == 2U);
    CHECK(store.load_slot("s2")->title == "Two");
    CHECK(store.delete_slot("s1"));
    CHECK_FALSE(store.delete_slot("s1"));
    CHECK_FALSE(store.load_slot("s1").has_value());
    CHECK(save_archive_error_name(SaveArchiveError::ChecksumMismatch) == "ChecksumMismatch");
}
