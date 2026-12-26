#include <engine/core/save/mod_bag_codec.hpp>
#include <engine/core/save/save_archive.hpp>

#include <doctest/doctest.h>
#include <string>
#include <vector>

using namespace io;

namespace {

std::vector<byte> MakePattern(usize count, u8 seed) {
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
    archive.UpsertSection({
        .kind = SectionKind::CoreMetadata,
        .schema_version = 1U,
        .namespace_id = "engine.profile",
        .data = MakePattern(24U, 3U),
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
            .payload = MakePattern(i == 0U ? kLargePayload : 256U + i, static_cast<u8>(i)),
            .sections = {},
        };
        if (i == 0U) {
            slot.UpsertSection({
                .kind = SectionKind::ModData,
                .schema_version = 3U,
                .namespace_id = "mod.balance",
                .data = MakePattern(48U, 9U),
            });
            slot.UpsertSection({
                .kind = SectionKind::DlcData,
                .schema_version = 2U,
                .namespace_id = "dlc.expansion",
                .data = MakePattern(16U, 5U),
            });
            slot.UpsertSection({
                .kind = static_cast<SectionKind>(0x9001U),
                .schema_version = 7U,
                .namespace_id = "custom.vendor",
                .data = MakePattern(12U, 11U),
            });
        }
        archive.UpsertSlot(std::move(slot));
    }

    const auto encoded = EncodeSaveArchive(archive);
    REQUIRE(encoded.has_value());

    const auto decoded = DecodeSaveArchive(*encoded);
    REQUIRE(decoded.has_value());
    CHECK(decoded->schema_version == kSaveArchiveSchemaVersion);
    CHECK(decoded->profile_id == "player-main");
    REQUIRE(decoded->slots.size() == kSlotCount);
    CHECK(decoded->FindSection("engine.profile", SectionKind::CoreMetadata)->data == MakePattern(24U, 3U));

    const SaveSlotRecord* s0 = decoded->FindSlot("slot-0");
    REQUIRE(s0 != nullptr);
    CHECK(s0->payload.size() == kLargePayload);
    CHECK(s0->payload == MakePattern(kLargePayload, 0U));
    CHECK(s0->FindSection("mod.balance", SectionKind::ModData)->schema_version == 3U);
    CHECK(s0->FindSection("dlc.expansion", SectionKind::DlcData)->schema_version == 2U);
    const SaveSection* custom = s0->FindSection("custom.vendor", static_cast<SectionKind>(0x9001U));
    REQUIRE(custom != nullptr);
    CHECK(custom->schema_version == 7U);
    CHECK(custom->data == MakePattern(12U, 11U));
}

TEST_CASE("foundation_io_save_archive_errors_and_memory_store") {
    SaveArchive archive;
    archive.profile_id = "p";
    archive.slots.push_back({.id = "a", .title = "A", .payload = {}, .sections = {}});
    const auto encoded = EncodeSaveArchive(archive);
    REQUIRE(encoded.has_value());

    // Bad magic.
    {
        auto bad = *encoded;
        bad[0] = byte{'X'};
        const auto res = DecodeSaveArchive(bad);
        REQUIRE_FALSE(res.has_value());
        CHECK(res.error() == SaveArchiveError::InvalidMagic);
    }
    // Unsupported schema.
    {
        auto bad = *encoded;
        bad[4] = byte{2};
        const auto res = DecodeSaveArchive(bad);
        REQUIRE_FALSE(res.has_value());
        CHECK(res.error() == SaveArchiveError::UnsupportedSchema);
    }
    // Bit-flip CRC mismatch.
    {
        auto bad = *encoded;
        REQUIRE(!bad.empty());
        if (!bad.empty()) bad[bad.size() - 1u] ^= byte{0x01};
        const auto res = DecodeSaveArchive(bad);
        REQUIRE_FALSE(res.has_value());
        CHECK(res.error() == SaveArchiveError::ChecksumMismatch);
    }
    // Truncated stream and size limit.
    CHECK(DecodeSaveArchive(ByteSpan{*encoded}.first(8U)).error() == SaveArchiveError::Truncated);
    CHECK(DecodeSaveArchive(*encoded, {.max_archive_bytes = 8U}).error() == SaveArchiveError::SizeLimitExceeded);

    // Duplicate slot ID rejected on encode.
    archive.slots.push_back({.id = "a", .title = "Dup", .payload = {}, .sections = {}});
    CHECK(EncodeSaveArchive(archive).error() == SaveArchiveError::DuplicateSlotID);

    // MemorySaveSlotStore CRUD.
    MemorySaveSlotStore store{"local"};
    REQUIRE(store.SaveSlot({.id = "s1", .title = "One", .payload = MakePattern(8U, 1U), .sections = {}}).has_value());
    REQUIRE(store.SaveSlot({.id = "s2", .title = "Two", .payload = MakePattern(16U, 2U), .sections = {}}).has_value());
    CHECK(store.ListSlotIds().size() == 2U);
    CHECK(store.LoadSlot("s2")->title == "Two");
    CHECK(store.DeleteSlot("s1"));
    CHECK_FALSE(store.DeleteSlot("s1"));
    CHECK_FALSE(store.LoadSlot("s1").has_value());
    CHECK(SaveArchiveErrorName(SaveArchiveError::ChecksumMismatch) == "ChecksumMismatch");
}

TEST_CASE("foundation_io_mod_bag_codec_roundtrip_and_isolation") {
    core::memory::ModBag bag;
    bag.Set("mod.alpha", "enabled", true);
    bag.Set("mod.alpha", "score", i64{-9000000000LL});
    bag.Set("mod.alpha", "ratio", 1.75);
    bag.Set("mod.alpha", "label", Str{"ember"});
    bag.Set("mod.beta", "stacks", i64{3});

    SaveArchive archive;
    archive.profile_id = "mod-test";
    SaveSlotRecord slot{
        .id = "slot-0",
        .title = "Save",
        .payload = MakePattern(16U, 7U),
        .sections = {},
    };
    slot.UpsertSection({
        .kind = SectionKind::CoreMetadata,
        .schema_version = 1U,
        .namespace_id = "engine.core",
        .data = MakePattern(8U, 2U),
    });

    WriteModBagToSlot(slot, bag);
    archive.UpsertSlot(std::move(slot));

    const auto encoded = EncodeSaveArchive(archive);
    REQUIRE(encoded.has_value());
    const auto decoded = DecodeSaveArchive(*encoded);
    REQUIRE(decoded.has_value());

    const SaveSlotRecord* loaded_slot = decoded->FindSlot("slot-0");
    REQUIRE(loaded_slot != nullptr);
    CHECK(loaded_slot->payload == MakePattern(16U, 7U));
    CHECK(loaded_slot->FindSection("engine.core", SectionKind::CoreMetadata) != nullptr);

    auto restored = ReadModBagFromSlot(*loaded_slot);
    REQUIRE(restored.has_value());
    CHECK(restored->ModCount() == 2u);
    CHECK(std::get<bool>(*restored->Find("mod.alpha", "enabled")) == true);
    CHECK(std::get<i64>(*restored->Find("mod.alpha", "score")) == -9000000000LL);
    CHECK(std::get<core::f64>(*restored->Find("mod.alpha", "ratio")) == doctest::Approx(1.75));
    CHECK(std::get<Str>(*restored->Find("mod.alpha", "label")) == "ember");
    CHECK(std::get<i64>(*restored->Find("mod.beta", "stacks")) == 3);

    // Removing one mod leaves sibling namespaces and core sections untouched.
    SaveSlotRecord pruned = *loaded_slot;
    REQUIRE(restored->ClearMod("mod.alpha"));
    WriteModBagToSlot(pruned, *restored);
    CHECK(pruned.FindSection("mod.alpha", SectionKind::ModData) == nullptr);
    CHECK(pruned.FindSection("mod.beta", SectionKind::ModData) != nullptr);
    CHECK(pruned.FindSection("engine.core", SectionKind::CoreMetadata) != nullptr);
}
