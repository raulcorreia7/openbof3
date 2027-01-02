#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/save/mod_bag_codec.hpp>
#include <engine/core/save_share.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace core;

ByteSpan AsBytes(StrView text) noexcept {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

std::vector<byte> MakePattern(usize count, u8 seed) {
    std::vector<byte> out(count);
    for (usize i = 0u; i < count; ++i) out[i] = static_cast<byte>((static_cast<usize>(seed) + i * 17u) & 0xFFu);
    return out;
}

TEST_CASE("sha256 & hmac-sha256: NIST/RFC 4231 vectors, streaming, move/reset, verify") {
    for (const auto& [in, hex] : std::array<std::pair<StrView, StrView>, 3>{{
             {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
             {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
             {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
         }}) {
        CHECK(Sha256Hex(in) == hex);
    }
    const auto empty_d = Sha256(ByteSpan{});
    CHECK((empty_d.size() == kSha256DigestSize && FormatSha256Hex(empty_d) == Sha256Hex(ByteSpan{})));

    Str msg;
    msg.reserve(512u);
    for (usize i = 0u; i < 512u; ++i) msg.push_back(static_cast<char>('!' + static_cast<char>(i % 90u)));
    const Str exp = Sha256Hex(StrView{msg});
    for (const usize chunk : std::array<usize, 3>{1u, 7u, 64u}) {
        SHA256Hasher h{};
        for (usize off = 0u; off < msg.size(); off += chunk)
            h.Update(AsBytes(StrView{msg.data() + off, std::min(chunk, msg.size() - off)}));
        CHECK(h.FinalizeHex() == exp);
    }

    // One million 'a' bytes + reset/move.
    std::array<char, 1000> blk{};
    blk.fill('a');
    SHA256Hasher h{};
    for (usize i = 0u; i < 1000u; ++i) h.Update(StrView{blk.data(), blk.size()});
    CHECK(h.FinalizeHex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    h.Reset();
    h.Update(StrView{"a"});
    SHA256Hasher moved = std::move(h);
    moved.Update(StrView{"bc"});
    CHECK(moved.FinalizeHex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    moved.Reset();
    CHECK(moved.FinalizeHex() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    // RFC 4231 cases 1, 2, 3, 6.
    std::array<byte, 20> k1{};
    std::array<byte, 20> k3{};
    std::array<byte, 50> d3{};
    std::array<byte, 131> k6{};
    k1.fill(byte{0x0bu});
    k3.fill(byte{0xaau});
    d3.fill(byte{0xddu});
    k6.fill(byte{0xaau});
    CHECK(HmacSha256Hex(k1, AsBytes("Hi There")) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    CHECK(HmacSha256Hex(AsBytes("Jefe"), AsBytes("what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    CHECK(HmacSha256Hex(k3, d3) == "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
    CHECK(HmacSha256Hex(k6, AsBytes("Test Using Larger Than Block-Size Key - Hash Key First")) ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

    const auto dig = HmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"));
    CHECK(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), dig));
    auto bad = dig;
    bad[0] ^= u8{0x01u};
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), bad));
    const ByteSpan full{reinterpret_cast<const byte*>(dig.data()), dig.size()};
    CHECK(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), full.subspan(0u, 16u)));
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), ByteSpan{}));
    std::array<byte, 33> too_long{};
    CHECK_FALSE(VerifyHmacSha256(AsBytes("Jefe"), AsBytes("what do ya want for nothing?"), too_long));
    const std::array<byte, 4> a{byte{1}, byte{2}, byte{3}, byte{4}};
    const std::array<byte, 4> c{byte{1}, byte{2}, byte{3}, byte{5}};
    const std::array<byte, 3> d{byte{1}, byte{2}, byte{3}};
    CHECK(
        (ConstantTimeEqual(a, a) && !ConstantTimeEqual(a, c) && !ConstantTimeEqual(a, d) && ConstantTimeEqual({}, {})));
}

TEST_CASE("save_archive & mod_bag_codec: dynamic slots, errors, memory store, and mod isolation") {
    using namespace io;
    SaveArchive archive;
    archive.profile_id = "player-main";
    archive.UpsertSection({SectionKind::CoreMetadata, 1u, "engine.profile", MakePattern(24u, 3u)});
    constexpr usize kSlots = 40u;
    constexpr usize kLarge = 32u * 1024u;
    for (usize i = 0u; i < kSlots; ++i) {
        SaveSlotRecord slot{.id = "slot-" + std::to_string(i),
                            .title = "Chapter " + std::to_string(i + 1u),
                            .format_version = kSaveArchiveSchemaVersion,
                            .updated_epoch_s = 1700000000ULL + i,
                            .playtime_ms = i * 60000ULL,
                            .payload = MakePattern(i == 0u ? kLarge : 256u + i, static_cast<u8>(i)),
                            .sections = {}};
        if (i == 0u) {
            slot.UpsertSection({SectionKind::ModData, 3u, "mod.balance", MakePattern(48u, 9u)});
            slot.UpsertSection({SectionKind::DlcData, 2u, "dlc.expansion", MakePattern(16u, 5u)});
            slot.UpsertSection({static_cast<SectionKind>(0x9001u), 7u, "custom.vendor", MakePattern(12u, 11u)});
        }
        archive.UpsertSlot(std::move(slot));
    }
    const auto enc = EncodeSaveArchive(archive);
    REQUIRE(enc);
    const auto dec = DecodeSaveArchive(*enc);
    REQUIRE(dec);
    CHECK((dec->schema_version == kSaveArchiveSchemaVersion && dec->profile_id == "player-main" &&
           dec->slots.size() == kSlots &&
           dec->FindSection("engine.profile", SectionKind::CoreMetadata)->data == MakePattern(24u, 3u)));
    const auto* s0 = dec->FindSlot("slot-0");
    REQUIRE(s0 != nullptr);
    CHECK((s0->payload == MakePattern(kLarge, 0u) &&
           s0->FindSection("mod.balance", SectionKind::ModData)->schema_version == 3u &&
           s0->FindSection("dlc.expansion", SectionKind::DlcData)->schema_version == 2u &&
           s0->FindSection("custom.vendor", static_cast<SectionKind>(0x9001u))->data == MakePattern(12u, 11u)));

    // Error paths & MemorySaveSlotStore.
    SaveArchive small;
    small.profile_id = "p";
    small.slots.push_back({.id = "a", .title = "A", .payload = {}, .sections = {}});
    const auto senc = EncodeSaveArchive(small);
    REQUIRE(senc);
    auto mutate_err = [&](usize idx, byte val, bool flip = false) {
        auto b = *senc;
        if (flip)
            b[idx] ^= val;
        else
            b[idx] = val;
        return DecodeSaveArchive(b).error();
    };
    CHECK(mutate_err(0u, byte{'X'}) == SaveArchiveError::InvalidMagic);
    CHECK(mutate_err(4u, byte{2}) == SaveArchiveError::UnsupportedSchema);
    CHECK(mutate_err(senc->size() - 1u, byte{1}, true) == SaveArchiveError::ChecksumMismatch);
    CHECK(DecodeSaveArchive(ByteSpan{*senc}.first(8u)).error() == SaveArchiveError::Truncated);
    CHECK(DecodeSaveArchive(*senc, {.max_archive_bytes = 8u}).error() == SaveArchiveError::SizeLimitExceeded);
    small.slots.push_back({.id = "a", .title = "Dup", .payload = {}, .sections = {}});
    CHECK(EncodeSaveArchive(small).error() == SaveArchiveError::DuplicateSlotID);
    CHECK(SaveArchiveErrorName(SaveArchiveError::ChecksumMismatch) == "ChecksumMismatch");

    MemorySaveSlotStore store{"local"};
    REQUIRE((store.SaveSlot({.id = "s1", .title = "One", .payload = MakePattern(8u, 1u), .sections = {}}) &&
             store.SaveSlot({.id = "s2", .title = "Two", .payload = MakePattern(16u, 2u), .sections = {}})));
    CHECK((store.ListSlotIds().size() == 2u && store.LoadSlot("s2")->title == "Two" && store.DeleteSlot("s1") &&
           !store.DeleteSlot("s1") && !store.LoadSlot("s1").has_value()));

    // ModBag codec roundtrip & isolation.
    memory::ModBag bag;
    bag.Set("mod.alpha", "enabled", true);
    bag.Set("mod.alpha", "score", i64{-9000000000LL});
    bag.Set("mod.alpha", "ratio", 1.75);
    bag.Set("mod.alpha", "label", Str{"ember"});
    bag.Set("mod.beta", "stacks", i64{3});
    SaveSlotRecord mslot{.id = "slot-0", .title = "Save", .payload = MakePattern(16u, 7u), .sections = {}};
    mslot.UpsertSection({SectionKind::CoreMetadata, 1u, "engine.core", MakePattern(8u, 2u)});
    WriteModBagToSlot(mslot, bag);
    SaveArchive ma;
    ma.profile_id = "mod-test";
    ma.UpsertSlot(std::move(mslot));
    const auto mdec = DecodeSaveArchive(*EncodeSaveArchive(ma));
    REQUIRE(mdec);
    const auto* loaded = mdec->FindSlot("slot-0");
    REQUIRE(loaded != nullptr);
    auto restored = ReadModBagFromSlot(*loaded);
    REQUIRE(restored);
    CHECK((restored->ModCount() == 2u && std::get<bool>(*restored->Find("mod.alpha", "enabled")) &&
           std::get<i64>(*restored->Find("mod.alpha", "score")) == -9000000000LL &&
           std::get<f64>(*restored->Find("mod.alpha", "ratio")) == doctest::Approx(1.75) &&
           std::get<Str>(*restored->Find("mod.alpha", "label")) == "ember" &&
           std::get<i64>(*restored->Find("mod.beta", "stacks")) == 3));
    SaveSlotRecord pruned = *loaded;
    REQUIRE(restored->ClearMod("mod.alpha"));
    WriteModBagToSlot(pruned, *restored);
    CHECK((pruned.FindSection("mod.alpha", SectionKind::ModData) == nullptr &&
           pruned.FindSection("mod.beta", SectionKind::ModData) != nullptr &&
           pruned.FindSection("engine.core", SectionKind::CoreMetadata) != nullptr));
}

TEST_CASE("json & toml: escaping, round-trip serialization, and error rejection") {
    Str alias{"~ plain / text ~"};
    json::AppendEscaped(alias, alias);
    CHECK(alias == "~ plain / text ~~ plain / text ~");
    CHECK(json::Escape("a\"b\\c\b\f\n\r\t") == R"(a\"b\\c\b\f\n\r\t)");
    CHECK(json::Escape(StrView{"\x00\x01\x1f", 3u}) == R"(\u0000\u0001\u001f)");
    CHECK(json::Escape("caf\xC3\xA9") == "caf\xC3\xA9");

    json::Writer w;
    w.BeginObject().Key("").value(StrView{}).Key("~").value("/").EndObject();
    CHECK(w.Take() == R"({"":"","~":"/"})");
    w.BeginObject()
        .Key("name")
        .value("hero \"one\"\nline2")
        .Key("flag")
        .value(true)
        .Key("off")
        .value(false)
        .Key("neg")
        .value(i64{-42})
        .Key("big")
        .value(u64{9000000000ULL})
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
    const auto jp = json::ParseText(text);
    REQUIRE((jp && jp->IsObject()));
    CHECK((jp->find("name")->AsString() == StrView{"hero \"one\"\nline2"} && jp->find("flag")->AsBool() == true &&
           jp->find("off")->AsBool() == false && jp->find("neg")->AsI64() == -42 &&
           jp->find("big")->AsU64() == 9000000000ULL && *jp->find("ratio")->AsF64() == doctest::Approx(1.25) &&
           jp->find("missing")->IsNull() && jp->find("cnull")->IsNull() && jp->find("nan_val")->IsNull() &&
           jp->find("inf_val")->IsNull() && jp->find("raw")->find("x")->AsI64() == 3));
    const auto* items = jp->find("items")->AsArray();
    REQUIRE((items && items->size() == 4u));
    CHECK(((*items)[0].AsI64() == 1 && (*items)[1].AsString() == StrView{"two"} && (*items)[2].IsObject() &&
           (*items)[3].IsArray()));
    w.BeginObject().Key("reused").value(true).EndObject();
    CHECK(json::ParseText(w.View())->find("reused")->AsBool() == true);

    for (const StrView bad : {"", "{", "{\"a\":1} trailing", R"("\q")"}) CHECK_FALSE(json::ParseText(bad).has_value());
    Str deep(json::kMaxParseDepth + 8u, '[');
    deep.append(json::kMaxParseDepth + 8u, ']');
    CHECK_FALSE(json::ParseText(deep).has_value());

    toml::Table root;
    toml::Table video;
    root.Set("title", toml::Value{Str{"Engine \"Core\"\nTest"}});
    root.Set("enabled", toml::Value{true});
    root.Set("count", toml::Value{i64{7}});
    root.Set("scale", toml::Value{1.5});
    toml::Array tags;
    tags.emplace_back(Str{"alpha"});
    tags.emplace_back(i64{2});
    root.Set("tags", toml::Value{std::move(tags)});
    video.Set("width", toml::Value{i64{1280}});
    video.Set("height", toml::Value{i64{720}});
    video.Set("weird key", toml::Value{false});
    root.Set("video", toml::Value{std::move(video)});
    const auto tp = toml::ParseText(toml::Serialize(root));
    REQUIRE(tp);
    CHECK((tp->GetString("title") == StrView{"Engine \"Core\"\nTest"} && tp->GetBool("enabled") == true &&
           tp->GetI64("count") == 7 && *tp->GetF64("scale") == doctest::Approx(1.5) &&
           *tp->GetF64("count") == doctest::Approx(7.0) && !tp->GetString("absent").has_value() &&
           !tp->GetBool("title").has_value()));
    const auto* pt = tp->GetArray("tags");
    REQUIRE((pt && pt->size() == 2u));
    CHECK(((*pt)[0].AsString() == StrView{"alpha"} && (*pt)[1].AsI64() == 2));
    const auto* pv = tp->GetTable("video");
    REQUIRE(pv);
    CHECK((pv->GetI64("width") == 1280 && pv->GetI64("height") == 720 && pv->GetBool("weird key") == false));
    for (const StrView bad : {"[unclosed", "a = 1\na = 2\n", "name = \"unterminated"})
        CHECK_FALSE(toml::ParseText(bad).has_value());
}

TEST_CASE("rules: ApplyPatchOperation and DataPipeline stages") {
    using namespace core::rules;
    auto parsed = json::ParseText(R"({"id":"spell.flare","stats":{"hp":80},"tags":["fire"]})");
    REQUIRE(parsed);
    StringSet loaded;
    loaded.emplace("hardmode");
    Str err;
    CHECK(ApplyPatchOperation(*parsed, {PatchOpKind::Replace, "stats.hp", json::Value{i64{140}}, ""}, loaded, &err) ==
          PatchResult::Applied);
    CHECK(ApplyPatchOperation(*parsed, {PatchOpKind::Append, "tags", json::Value{Str{"burn"}}, "hardmode"}, loaded,
                              &err) == PatchResult::Applied);
    CHECK(ApplyPatchOperation(*parsed, {PatchOpKind::Replace, "stats.hp", json::Value{i64{999}}, "missing_mod"}, loaded,
                              &err) == PatchResult::SkippedCondition);
    CHECK(ApplyPatchOperation(*parsed, {PatchOpKind::Add, "meta.tier", json::Value{i64{2}}, ""}, loaded, &err) ==
          PatchResult::Applied);
    CHECK((parsed->find("stats")->find("hp")->AsI64() == 140 &&
           (*parsed->find("tags")->AsArray())[1].AsString() == StrView{"burn"} &&
           parsed->find("meta")->find("tier")->AsI64() == 2));
    CHECK(ApplyPatchOperation(*parsed, {PatchOpKind::Remove, "stats.hp", {}, ""}, loaded, &err) ==
          PatchResult::Applied);
    CHECK(parsed->find("stats")->find("hp") == nullptr);

    DataPipeline pipe;
    CHECK(pipe.Stage() == DataStage::Register);
    auto flare = json::ParseText(R"({"name":"Flare","power":50,"tags":["fire"]})");
    auto ice = json::ParseText(R"({"name":"Ice","power":40,"tags":["ice"]})");
    REQUIRE((flare && ice));
    CHECK((pipe.Extend("spell", "spell/flare", *flare) && pipe.Extend("spell", "spell/ice", *ice)));
    CHECK(pipe.Patch("spell", "spell/flare", {PatchOpKind::Replace, "power", json::Value{i64{80}}, ""}, {}) ==
          PatchResult::Failed);
    REQUIRE(pipe.AdvanceStage(DataStage::Patch));
    CHECK_FALSE(pipe.Extend("spell", "spell/bad", *ice).has_value());
    StringSet mods;
    mods.emplace("mod.a");
    mods.emplace("mod.b");
    CHECK(pipe.Patch("spell", "spell/flare", {PatchOpKind::Replace, "power", json::Value{i64{90}}, "mod.a"}, mods,
                     &err) == PatchResult::Applied);
    CHECK(pipe.Patch("spell", "spell/flare", {PatchOpKind::Append, "tags", json::Value{Str{"burn"}}, "mod.b"}, mods,
                     &err) == PatchResult::Applied);
    REQUIRE(pipe.AdvanceStage(DataStage::FinalFixes));
    CHECK(pipe.Extend("spell", "spell/bolt", *ice).has_value());
    pipe.Freeze();
    CHECK((pipe.Stage() == DataStage::Frozen && !pipe.Extend("spell", "spell/late", *ice) &&
           !pipe.AdvanceStage(DataStage::FinalFixes)));
    const auto all = pipe.Category("spell");
    REQUIRE(all.size() == 3u);
    // Append-only monotonic runtime IDs remain stable across Freeze/Unfreeze/Remove/Extend/Restore.
    CHECK((all[0].id == "spell/flare" && all[0].runtime_id == 0u && all[1].id == "spell/ice" &&
           all[1].runtime_id == 1u && all[2].id == "spell/bolt" && all[2].runtime_id == 2u &&
           pipe.FindByRuntimeId("spell", 0u)->data.find("power")->AsI64() == 90 &&
           pipe.Find("spell", "spell/flare")->data.find("tags")->AsArray()->size() == 2u &&
           pipe.Find("spell", "spell/missing") == nullptr));

    pipe.Unfreeze();
    REQUIRE(pipe.Remove("spell", "spell/ice"));
    CHECK((pipe.Find("spell", "spell/ice") == nullptr && pipe.FindByRuntimeId("spell", 1u) == nullptr &&
           pipe.FindRuntimeId("spell", "spell/ice") == 1u && !pipe.IsActive("spell", "spell/ice")));
    CHECK((pipe.Find("spell", "spell/bolt")->runtime_id == 2u && pipe.Extend("spell", "spell/aero", *ice).has_value() &&
           pipe.Find("spell", "spell/aero")->runtime_id == 3u));
    REQUIRE(pipe.Extend("spell", "spell/ice", *ice).has_value());
    CHECK((pipe.Find("spell", "spell/ice")->runtime_id == 1u && pipe.IsActive("spell", "spell/ice")));
    pipe.Freeze();
    CHECK(pipe.Find("spell", "spell/aero")->runtime_id == 3u);
}

TEST_CASE("save_share: all 4 kinds, card slots, multi-card bundle, security, and offline QR chunking") {
    const SaveShareFormat fmt = SaveShareFormat::ForGameId("demo4.modern");
    CHECK(fmt.prefix == "DEMO4S1:");
    CHECK(fmt.magic == std::array<char, 4u>{'D', '4', 'S', 'V'});
    CHECK(SaveShareFormat::ForGameId("").prefix == "SAVES1:");

    // Build two realistic 128 KiB memory cards with populated single-block saves.
    auto make_card_with_slot = [](u32 slot_1based, StrView filename, u8 seed) {
        std::vector<byte> card(kMemoryCardBytes);
        FormatBlankMemoryCard(card);
        std::vector<byte> slot_payload(kMemoryCardSlotBytes, byte{0u});
        StoreLe<u32>(slot_payload.data(), 0x51u);
        StoreLe<u32>(slot_payload.data() + 4u, static_cast<u32>(kMemoryCardBlockBytes));
        StoreLe<u16>(slot_payload.data() + 8u, 0xFFFFu);
        std::memcpy(slot_payload.data() + 10u, filename.data(), std::min<usize>(filename.size(), 20u));
        u8 sum = 0u;
        for (usize i = 0u; i < kMemoryCardFrameBytes - 1u; ++i) {
            sum = static_cast<u8>(sum ^ std::to_integer<u8>(slot_payload[i]));
        }
        slot_payload[kMemoryCardFrameBytes - 1u] = byte{sum};
        for (usize i = 0u; i < 1024u; ++i) {
            slot_payload[kMemoryCardFrameBytes + i] = static_cast<byte>((seed + i * 13u) & 0xFFu);
        }
        const auto placed = InsertMemoryCardSlot(card, slot_payload, slot_1based);
        REQUIRE((placed && *placed == slot_1based));
        return card;
    };

    const std::vector<byte> card1 = make_card_with_slot(2u, "SAVE_SLOT_A", 0x11u);
    const std::vector<byte> card2 = make_card_with_slot(5u, "SAVE_SLOT_B", 0x42u);
    CHECK(FindFirstOccupiedMemoryCardSlot(card1) == 2u);
    CHECK(FindFirstOccupiedMemoryCardSlot(card2) == 5u);

    // 1. Kind 1: Full 128 KiB memory card round-trip + whitespace-wrapped paste resilience.
    const auto enc_card = EncodeSaveString(SaveShareKind::MemoryCard, card1, fmt);
    REQUIRE(enc_card.has_value());
    CHECK(enc_card->starts_with(fmt.prefix));
    CHECK(enc_card->find('=') == Str::npos);
    CHECK(enc_card->size() < 4096u); // Realistic mostly-zero 128 KiB card compresses tightly under Zstd-19.

    Str wrapped = "  \n" + enc_card->substr(0u, 20u) + "\r\n  " + enc_card->substr(20u, 40u) + "\t" +
                  enc_card->substr(60u) + "\n ";
    const auto dec_card = DecodeSaveString(wrapped, fmt);
    REQUIRE(dec_card.has_value());
    CHECK((dec_card->kind == SaveShareKind::MemoryCard && dec_card->flags == 0u && dec_card->raw_bytes == card1));

    // 2. Kind 2: Single 8,320 B save slot extract -> encode -> decode -> insert into first free slot.
    const auto slot_bytes = ExtractMemoryCardSlot(card1, 2u);
    REQUIRE((slot_bytes && slot_bytes->size() == kMemoryCardSlotBytes));
    const auto enc_slot = EncodeSaveString(SaveShareKind::SaveSlot, *slot_bytes, fmt);
    REQUIRE(enc_slot.has_value());
    const auto dec_slot = DecodeSaveString(*enc_slot, fmt);
    REQUIRE((dec_slot && dec_slot->kind == SaveShareKind::SaveSlot && dec_slot->raw_bytes == *slot_bytes));

    std::vector<byte> target_card(kMemoryCardBytes);
    FormatBlankMemoryCard(target_card);
    const auto auto_slot = InsertMemoryCardSlot(target_card, dec_slot->raw_bytes);
    REQUIRE((auto_slot && *auto_slot == 1u));
    const auto re_extracted = ExtractMemoryCardSlot(target_card, 1u);
    REQUIRE((re_extracted && *re_extracted == *slot_bytes));

    // 3. Kind 3: Save state round-trip.
    const auto state_raw = MakePattern(4096u, 0x5Au);
    const auto enc_state = EncodeSaveString(SaveShareKind::SaveState, state_raw, fmt);
    REQUIRE(enc_state.has_value());
    const auto dec_state = DecodeSaveString(*enc_state, fmt);
    REQUIRE((dec_state && dec_state->kind == SaveShareKind::SaveState && dec_state->raw_bytes == state_raw));

    // 4. Kind 4: Multi-card bundle (Card 1 + Card 2) wire layout and round-trip.
    const std::array<SaveShareCardEntry, 2u> bundle_in{{
        {.card_index = 0u, .bytes = card1},
        {.card_index = 1u, .bytes = card2},
    }};
    const auto packed = PackCardBundle(bundle_in);
    REQUIRE(packed.has_value());
    CHECK(std::to_integer<u8>((*packed)[0u]) == 2u);
    CHECK(packed->size() == 4u + 2u * (8u + kMemoryCardBytes));
    const auto enc_bundle = EncodeSaveString(SaveShareKind::MemoryCardBundle, *packed, fmt);
    REQUIRE(enc_bundle.has_value());
    const auto dec_bundle = DecodeSaveString(*enc_bundle, fmt);
    REQUIRE((dec_bundle && dec_bundle->kind == SaveShareKind::MemoryCardBundle));
    const auto unpacked = UnpackCardBundle(dec_bundle->raw_bytes);
    REQUIRE((unpacked && unpacked->size() == 2u));
    CHECK(((*unpacked)[0u].card_index == 0u && (*unpacked)[0u].bytes == card1));
    CHECK(((*unpacked)[1u].card_index == 1u && (*unpacked)[1u].bytes == card2));

    // 5. Security & corruption rejection: prefix, base64url, CRC, magic, version, flags, zip-bomb.
    CHECK_FALSE(DecodeSaveString("WRONG:" + enc_slot->substr(fmt.prefix.size()), fmt).has_value());
    CHECK_FALSE(DecodeSaveString(fmt.prefix + "bad*char!", fmt).has_value());
    CHECK_FALSE(DecodeSaveString(fmt.prefix + "A", fmt).has_value());

    // Craft corrupt header cases via ZstdCompress directly.
    auto make_raw_frame = [&](std::array<char, 4u> magic, u8 ver, u8 kind, u16 flags, ByteSpan body, u32 crc_xor) {
        std::vector<byte> frame(kSaveShareHeaderBytes + body.size());
        std::memcpy(frame.data(), magic.data(), 4u);
        frame[4u] = byte{ver};
        frame[5u] = byte{kind};
        StoreLe<u16>(frame.data() + 6u, flags);
        StoreLe<u32>(frame.data() + 8u, static_cast<u32>(body.size()));
        StoreLe<u32>(frame.data() + 12u, Crc32(body) ^ crc_xor);
        if (!body.empty()) std::memcpy(frame.data() + kSaveShareHeaderBytes, body.data(), body.size());
        const auto z = io::ZstdCompress(frame, 1);
        REQUIRE(z.has_value());
        // Base64url encode via EncodeSaveString helper on a nested test or direct simple encoder.
        constexpr StrView kAlpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        Str b64 = fmt.prefix;
        usize i = 0u;
        while (i + 3u <= z->size()) {
            const u32 t = (static_cast<u32>(std::to_integer<u8>((*z)[i])) << 16u) |
                          (static_cast<u32>(std::to_integer<u8>((*z)[i + 1u])) << 8u) |
                          static_cast<u32>(std::to_integer<u8>((*z)[i + 2u]));
            b64.push_back(kAlpha[(t >> 18u) & 63u]);
            b64.push_back(kAlpha[(t >> 12u) & 63u]);
            b64.push_back(kAlpha[(t >> 6u) & 63u]);
            b64.push_back(kAlpha[t & 63u]);
            i += 3u;
        }
        const usize r = z->size() - i;
        if (r == 1u) {
            const u32 b0 = std::to_integer<u8>((*z)[i]);
            b64.push_back(kAlpha[b0 >> 2u]);
            b64.push_back(kAlpha[(b0 << 4u) & 63u]);
        } else if (r == 2u) {
            const u32 b0 = std::to_integer<u8>((*z)[i]);
            const u32 b1 = std::to_integer<u8>((*z)[i + 1u]);
            b64.push_back(kAlpha[b0 >> 2u]);
            b64.push_back(kAlpha[((b0 << 4u) | (b1 >> 4u)) & 63u]);
            b64.push_back(kAlpha[(b1 << 2u) & 63u]);
        }
        return b64;
    };

    const auto small_body = AsBytes("save-check");
    CHECK(DecodeSaveString(make_raw_frame(fmt.magic, 1u, 3u, 0u, small_body, 0u), fmt).has_value());
    CHECK_FALSE(DecodeSaveString(make_raw_frame(fmt.magic, 1u, 3u, 0u, small_body, 1u), fmt).has_value());
    CHECK_FALSE(DecodeSaveString(make_raw_frame({'B', 'A', 'D', '!'}, 1u, 3u, 0u, small_body, 0u), fmt).has_value());
    CHECK_FALSE(DecodeSaveString(make_raw_frame(fmt.magic, 2u, 3u, 0u, small_body, 0u), fmt).has_value());
    CHECK_FALSE(DecodeSaveString(make_raw_frame(fmt.magic, 1u, 9u, 0u, small_body, 0u), fmt).has_value());
    CHECK_FALSE(DecodeSaveString(make_raw_frame(fmt.magic, 1u, 3u, 1u, small_body, 0u), fmt).has_value());

    // Zip-bomb: 2 MiB zeros compresses tiny, must be rejected by kSaveShareMaxDecompressedBytes cap.
    const std::vector<byte> bomb_body(2u * 1024u * 1024u, byte{0u});
    CHECK_FALSE(DecodeSaveString(make_raw_frame(fmt.magic, 1u, 3u, 0u, bomb_body, 0u), fmt).has_value());

    // 6. Offline QR encoding, single-QR vs paged QR chunking (<=2200 single, 1500-char pages), and out-of-order
    // reassembly.
    CHECK(fmt.page_prefix == "DEMO4P1:");
    const auto single_pages = SplitSaveStringForQr(*enc_slot, fmt);
    REQUIRE((single_pages && single_pages->size() == 1u && (*single_pages)[0u] == *enc_slot));
    const auto qr = EncodeQrCode((*single_pages)[0u]);
    REQUIRE((qr && qr->module_size >= 21u && qr->quiet_zone == kSaveShareQrQuietZone));
    u32 rgba_w = 0u;
    u32 rgba_h = 0u;
    const auto rgba = RenderQrCodeRgba8(*qr, 2u, rgba_w, rgba_h);
    const u32 expected_dim = (qr->module_size + 2u * kSaveShareQrQuietZone) * 2u;
    CHECK((rgba_w == expected_dim && rgba_h == expected_dim && rgba.size() == usize{rgba_w} * rgba_h * 4u));
    // Verify 4-module pure white quiet zone top-left and bottom-right corners.
    CHECK((rgba[0u] == 255u && rgba[1u] == 255u && rgba[2u] == 255u && rgba[3u] == 255u));
    CHECK((rgba[rgba.size() - 4u] == 255u && rgba[rgba.size() - 1u] == 255u));

    // Larger high-entropy payload (> 2200 chars) splits into 1500-char pages with 8-hex CRC-32 id.
    std::vector<byte> dense_state(4096u);
    u32 lcg = 0x12345678u;
    for (byte& b : dense_state) {
        lcg = lcg * 1664525u + 1013904223u;
        b = static_cast<byte>((lcg >> 24u) & 0xFFu);
    }
    const auto enc_large = EncodeSaveString(SaveShareKind::SaveState, dense_state, fmt);
    REQUIRE((enc_large && enc_large->size() > kSaveShareSingleQrMaxChars));
    const auto paged = SplitSaveStringForQr(*enc_large, fmt);
    REQUIRE((paged && paged->size() >= 3u));
    for (usize i = 0u; i < paged->size(); ++i) {
        const auto parsed = ParseSaveShareQrPage((*paged)[i], fmt);
        REQUIRE((parsed && parsed->index == i + 1u && parsed->total == paged->size()));
        CHECK(EncodeQrCode((*paged)[i]).has_value());
    }

    // Reassemble pages out-of-order (reverse order + duplicate page) and verify exact match + mismatched session
    // rejection.
    SaveShareQrAssembler assembler;
    for (usize rev = paged->size(); rev > 1u; --rev) {
        const auto r = assembler.Feed((*paged)[rev - 1u], fmt);
        REQUIRE((r && !r->complete));
    }
    // Duplicate chunk is idempotent.
    const auto dup = assembler.Feed(paged->back(), fmt);
    REQUIRE((dup && !dup->complete && dup->received == paged->size() - 1u));
    // Mismatched session id is rejected while in progress.
    CHECK_FALSE(assembler.Feed("DEMO4P1:1/2:deadbeef:abc", fmt).has_value());
    // Final missing page completes reassembly and matches original string byte-for-byte.
    const auto done = assembler.Feed(paged->front(), fmt);
    REQUIRE((done && done->complete && done->reassembled == *enc_large));
    const auto dec_large = DecodeSaveString(done->reassembled, fmt);
    REQUIRE((dec_large && dec_large->kind == SaveShareKind::SaveState && dec_large->raw_bytes == dense_state));
}

} // namespace
