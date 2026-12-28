#include <engine/core/json/json.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/save/mod_bag_codec.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/toml/toml.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace sha256_section {

namespace {

using core::byte;
using core::ByteSpan;
using core::ConstantTimeEqual;
using core::FormatSha256Hex;
using core::HmacSha256;
using core::HmacSha256Hex;
using core::kSha256DigestSize;
using core::Sha256;
using core::SHA256Hasher;
using core::Sha256Hex;
using core::Str;
using core::StrView;
using core::u8;
using core::usize;
using core::VerifyHmacSha256;

ByteSpan AsBytes(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

TEST_CASE("sha256: NIST test vectors") {
    CHECK(Sha256Hex(StrView{""}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256Hex(StrView{"abc"}) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    constexpr StrView kPaddingBoundary = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    REQUIRE(kPaddingBoundary.size() == 56u);
    CHECK(Sha256Hex(kPaddingBoundary) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    const auto empty_digest = Sha256(ByteSpan{});
    CHECK(empty_digest.size() == kSha256DigestSize);
    CHECK(FormatSha256Hex(empty_digest) == Sha256Hex(ByteSpan{}));
}

TEST_CASE("sha256: streaming matches one-shot across chunk sizes") {
    Str message;
    message.reserve(512u);
    for (usize i = 0u; i < 512u; ++i) {
        message.push_back(static_cast<char>('!' + static_cast<char>(i % 90u)));
    }
    const Str expected = Sha256Hex(StrView{message});

    for (const usize chunk_size : std::array<usize, 3>{1u, 7u, 64u}) {
        SHA256Hasher hasher{};
        for (usize offset = 0u; offset < message.size(); offset += chunk_size) {
            const usize remaining = message.size() - offset;
            const usize take = remaining < chunk_size ? remaining : chunk_size;
            hasher.Update(AsBytes(StrView{message.data() + offset, take}));
        }
        CHECK(hasher.FinalizeHex() == expected);
    }
}

TEST_CASE("sha256: one million 'a' bytes NIST vector") {
    std::array<char, 1000> block{};
    block.fill('a');
    SHA256Hasher hasher{};
    for (usize i = 0u; i < 1000u; ++i) {
        hasher.Update(StrView{block.data(), block.size()});
    }
    CHECK(hasher.FinalizeHex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("sha256: reset and move preserve deterministic digests") {
    SHA256Hasher hasher{};
    hasher.Update(StrView{"abc"});
    const Str first = hasher.FinalizeHex();
    CHECK(first == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    hasher.Reset();
    hasher.Update(StrView{"a"});
    SHA256Hasher moved = std::move(hasher);
    moved.Update(StrView{"bc"});
    CHECK(moved.FinalizeHex() == first);

    moved.Reset();
    CHECK(moved.FinalizeHex() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST_CASE("hmac-sha256: RFC 4231 test cases 1, 2, 3, and 6") {
    // Case 1: 20-byte key 0x0b..., data "Hi There"
    std::array<byte, 20> key1{};
    key1.fill(byte{0x0bu});
    CHECK(HmacSha256Hex(key1, AsBytes("Hi There")) ==
          "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

    // Case 2: key "Jefe", data "what do ya want for nothing?"
    CHECK(HmacSha256Hex(AsBytes("Jefe"), AsBytes("what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    // Case 3: 20-byte key 0xaa..., 50-byte data 0xdd...
    std::array<byte, 20> key3{};
    key3.fill(byte{0xaau});
    std::array<byte, 50> data3{};
    data3.fill(byte{0xddu});
    CHECK(HmacSha256Hex(key3, data3) == "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");

    // Case 6: 131-byte key 0xaa... (> 64-byte block size -> hashed first)
    std::array<byte, 131> key6{};
    key6.fill(byte{0xaau});
    CHECK(HmacSha256Hex(key6, AsBytes("Test Using Larger Than Block-Size Key - Hash Key First")) ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

TEST_CASE("hmac-sha256: ConstantTimeEqual and VerifyHmacSha256") {
    const auto digest = HmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"));
    CHECK(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), digest));

    auto tampered = digest;
    tampered[0] ^= u8{0x01u};
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), tampered));

    const ByteSpan full_span{reinterpret_cast<const byte*>(digest.data()), digest.size()};
    const ByteSpan trunc16 = full_span.subspan(0u, 16u);
    CHECK(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), trunc16));
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), ByteSpan{}));

    std::array<byte, 33> too_long{};
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), too_long));

    const std::array<byte, 4> a{byte{1}, byte{2}, byte{3}, byte{4}};
    const std::array<byte, 4> b{byte{1}, byte{2}, byte{3}, byte{4}};
    const std::array<byte, 4> c{byte{1}, byte{2}, byte{3}, byte{5}};
    const std::array<byte, 3> d{byte{1}, byte{2}, byte{3}};
    CHECK(ConstantTimeEqual(a, b));
    CHECK_FALSE(ConstantTimeEqual(a, c));
    CHECK_FALSE(ConstantTimeEqual(a, d));
    CHECK(ConstantTimeEqual(ByteSpan{}, ByteSpan{}));
}

} // namespace

} // namespace sha256_section

namespace save_archive_section {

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

} // namespace save_archive_section

namespace json_toml_test_section {

TEST_CASE("json::escape follows RFC 8259 control and delimiter rules") {
    CHECK(core::json::Escape("plain utf8") == "plain utf8");
    CHECK(core::json::Escape("a\"b\\c\b\f\n\r\t") == R"(a\"b\\c\b\f\n\r\t)");

    Str controls;
    controls.push_back('\x00');
    controls.push_back('\x01');
    controls.push_back('\x1f');
    CHECK(core::json::Escape(controls) == R"(\u0000\u0001\u001f)");

    const Str utf8 = "caf\xC3\xA9";
    CHECK(core::json::Escape(utf8) == utf8);
}

TEST_CASE("json::Writer round-trips nested values through parse_text") {
    core::json::Writer w;
    w.BeginObject()
        .Key("name")
        .value("hero \"one\"\nline2")
        .Key("flag")
        .value(true)
        .Key("off")
        .value(false)
        .Key("neg")
        .value(static_cast<i64>(-42))
        .Key("big")
        .value(static_cast<u64>(9000000000ULL))
        .Key("ratio")
        .value(1.25)
        .Key("missing")
        .NullValue()
        .Key("cnull")
        .value(static_cast<cstr>(nullptr))
        .Key("nan_val")
        .value(std::numeric_limits<f64>::quiet_NaN())
        .Key("inf_val")
        .value(std::numeric_limits<f64>::infinity())
        .Key("raw")
        .RawJson(R"({"x":3})")
        .Key("items")
        .BeginArray()
        .value(1)
        .value("two")
        .BeginObject()
        .EndObject()
        .BeginArray()
        .EndArray()
        .EndArray()
        .EndObject();

    const Str text = w.Take();
    CHECK(w.View().empty());

    const auto parsed = core::json::ParseText(text);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->IsObject());

    CHECK(parsed->find("name")->AsString() == StrView{"hero \"one\"\nline2"});
    CHECK(parsed->find("flag")->AsBool() == true);
    CHECK(parsed->find("off")->AsBool() == false);
    CHECK(parsed->find("neg")->AsI64() == -42);
    CHECK(parsed->find("big")->AsU64() == 9000000000ULL);
    REQUIRE(parsed->find("ratio")->AsF64().has_value());
    CHECK(*parsed->find("ratio")->AsF64() == doctest::Approx(1.25));
    CHECK(parsed->find("missing")->IsNull());
    CHECK(parsed->find("cnull")->IsNull());
    CHECK(parsed->find("nan_val")->IsNull());
    CHECK(parsed->find("inf_val")->IsNull());

    const auto* raw = parsed->find("raw");
    REQUIRE(raw != nullptr);
    CHECK(raw->find("x")->AsI64() == 3);

    const auto* items = parsed->find("items")->AsArray();
    REQUIRE(items != nullptr);
    REQUIRE(items->size() == 4u);
    CHECK((*items)[0].AsI64() == 1);
    CHECK((*items)[1].AsString() == StrView{"two"});
    CHECK((*items)[2].IsObject());
    CHECK((*items)[3].IsArray());

    // Reusing the writer after take() emits a clean standalone payload.
    w.BeginObject().Key("reused").value(true).EndObject();
    const auto reused = core::json::ParseText(w.View());
    REQUIRE(reused.has_value());
    CHECK(reused->find("reused")->AsBool() == true);
}

TEST_CASE("json::parse_text rejects malformed and overly nested input") {
    CHECK_FALSE(core::json::ParseText("").has_value());
    CHECK_FALSE(core::json::ParseText("{").has_value());
    CHECK_FALSE(core::json::ParseText("{\"a\":1} trailing").has_value());
    CHECK_FALSE(core::json::ParseText(R"("\q")").has_value());

    Str deep;
    constexpr usize kDepth = core::json::kMaxParseDepth + 8u;
    deep.append(kDepth, '[');
    deep.append(kDepth, ']');
    CHECK_FALSE(core::json::ParseText(deep).has_value());
}

TEST_CASE("toml::parse_text and serialize round-trip tables and typed getters") {
    core::toml::Table root;
    root.Set("title", core::toml::Value{Str{"Engine \"Core\"\nTest"}});
    root.Set("enabled", core::toml::Value{true});
    root.Set("count", core::toml::Value{static_cast<i64>(7)});
    root.Set("scale", core::toml::Value{1.5});
    core::toml::Array tags;
    tags.emplace_back(Str{"alpha"});
    tags.emplace_back(static_cast<i64>(2));
    root.Set("tags", core::toml::Value{std::move(tags)});

    core::toml::Table video;
    video.Set("width", core::toml::Value{static_cast<i64>(1280)});
    video.Set("height", core::toml::Value{static_cast<i64>(720)});
    video.Set("weird key", core::toml::Value{false});
    root.Set("video", core::toml::Value{std::move(video)});

    const Str serialized = core::toml::Serialize(root);
    const auto parsed = core::toml::ParseText(serialized);
    REQUIRE(parsed.has_value());

    CHECK(parsed->GetString("title") == StrView{"Engine \"Core\"\nTest"});
    CHECK(parsed->GetBool("enabled") == true);
    CHECK(parsed->GetI64("count") == 7);
    REQUIRE(parsed->GetF64("scale").has_value());
    CHECK(*parsed->GetF64("scale") == doctest::Approx(1.5));
    CHECK(*parsed->GetF64("count") == doctest::Approx(7.0));
    CHECK_FALSE(parsed->GetString("absent").has_value());
    CHECK_FALSE(parsed->GetBool("title").has_value());

    const auto* parsed_tags = parsed->GetArray("tags");
    REQUIRE(parsed_tags != nullptr);
    REQUIRE(parsed_tags->size() == 2u);
    CHECK((*parsed_tags)[0].AsString() == StrView{"alpha"});
    CHECK((*parsed_tags)[1].AsI64() == 2);

    const auto* parsed_video = parsed->GetTable("video");
    REQUIRE(parsed_video != nullptr);
    CHECK(parsed_video->GetI64("width") == 1280);
    CHECK(parsed_video->GetI64("height") == 720);
    CHECK(parsed_video->GetBool("weird key") == false);
}

TEST_CASE("toml::parse_text reports syntax and schema errors without throwing") {
    CHECK_FALSE(core::toml::ParseText("[unclosed").has_value());
    CHECK_FALSE(core::toml::ParseText("a = 1\na = 2\n").has_value());
    CHECK_FALSE(core::toml::ParseText("name = \"unterminated").has_value());
}

TEST_CASE("rules::ApplyPatchOperation mutates JSON prototypes non-destructively") {
    auto parsed = core::json::ParseText(R"({"id":"spell.flare","stats":{"hp":80},"tags":["fire"]})");
    REQUIRE(parsed.has_value());
    StringSet loaded;
    loaded.emplace("hardmode");

    Str err;
    CHECK(core::rules::ApplyPatchOperation(
              *parsed, {core::rules::PatchOpKind::Replace, "stats.hp", core::json::Value{i64{140}}, ""}, loaded,
              &err) == core::rules::PatchResult::Applied);
    CHECK(parsed->find("stats")->find("hp")->AsI64() == 140);

    CHECK(core::rules::ApplyPatchOperation(
              *parsed, {core::rules::PatchOpKind::Append, "tags", core::json::Value{Str{"burn"}}, "hardmode"}, loaded,
              &err) == core::rules::PatchResult::Applied);
    REQUIRE(parsed->find("tags")->AsArray()->size() == 2u);
    CHECK((*parsed->find("tags")->AsArray())[1].AsString() == StrView{"burn"});

    CHECK(core::rules::ApplyPatchOperation(
              *parsed, {core::rules::PatchOpKind::Replace, "stats.hp", core::json::Value{i64{999}}, "missing_mod"},
              loaded, &err) == core::rules::PatchResult::SkippedCondition);
    CHECK(parsed->find("stats")->find("hp")->AsI64() == 140);

    CHECK(core::rules::ApplyPatchOperation(*parsed,
                                           {core::rules::PatchOpKind::Add, "meta.tier", core::json::Value{i64{2}}, ""},
                                           loaded, &err) == core::rules::PatchResult::Applied);
    CHECK(parsed->find("meta")->find("tier")->AsI64() == 2);

    CHECK(core::rules::ApplyPatchOperation(*parsed, {core::rules::PatchOpKind::Remove, "stats.hp", {}, ""}, loaded,
                                           &err) == core::rules::PatchResult::Applied);
    CHECK(parsed->find("stats")->find("hp") == nullptr);
}

TEST_CASE("rules::DataPipeline stages Register, Patch, FinalFixes, and Freeze") {
    core::rules::DataPipeline pipe;
    CHECK(pipe.Stage() == core::rules::DataStage::Register);

    auto flare = core::json::ParseText(R"({"name":"Flare","power":50,"tags":["fire"]})");
    auto ice = core::json::ParseText(R"({"name":"Ice","power":40,"tags":["ice"]})");
    REQUIRE(flare.has_value());
    REQUIRE(ice.has_value());

    CHECK(pipe.Extend("spell", "spell/flare", *flare).has_value());
    CHECK(pipe.Extend("spell", "spell/ice", *ice).has_value());
    CHECK(pipe.Patch("spell", "spell/flare",
                     {core::rules::PatchOpKind::Replace, "power", core::json::Value{i64{80}}, ""},
                     {}) == core::rules::PatchResult::Failed);

    REQUIRE(pipe.AdvanceStage(core::rules::DataStage::Patch));
    CHECK_FALSE(pipe.Extend("spell", "spell/bad", *ice).has_value());

    StringSet mods;
    mods.emplace("mod.a");
    mods.emplace("mod.b");
    Str err;
    CHECK(pipe.Patch("spell", "spell/flare",
                     {core::rules::PatchOpKind::Replace, "power", core::json::Value{i64{90}}, "mod.a"}, mods,
                     &err) == core::rules::PatchResult::Applied);
    CHECK(pipe.Patch("spell", "spell/flare",
                     {core::rules::PatchOpKind::Append, "tags", core::json::Value{Str{"burn"}}, "mod.b"}, mods,
                     &err) == core::rules::PatchResult::Applied);

    REQUIRE(pipe.AdvanceStage(core::rules::DataStage::FinalFixes));
    CHECK(pipe.Extend("spell", "spell/bolt", *ice).has_value());

    pipe.Freeze();
    CHECK(pipe.Stage() == core::rules::DataStage::Frozen);
    CHECK_FALSE(pipe.Extend("spell", "spell/late", *ice).has_value());
    CHECK_FALSE(pipe.AdvanceStage(core::rules::DataStage::FinalFixes));

    // Sorted lexicographically: bolt (0), flare (1), ice (2).
    const auto all = pipe.Category("spell");
    REQUIRE(all.size() == 3u);
    CHECK(all[0].id == "spell/bolt");
    CHECK(all[0].runtime_id == 0u);
    CHECK(all[1].id == "spell/flare");
    CHECK(all[1].runtime_id == 1u);
    CHECK(pipe.FindByRuntimeId("spell", 1u)->data.find("power")->AsI64() == 90);
    CHECK(pipe.Find("spell", "spell/flare")->data.find("tags")->AsArray()->size() == 2u);
    CHECK(pipe.Find("spell", "spell/missing") == nullptr);
}

} // namespace json_toml_test_section
