#include <engine/sim/save_schema.hpp>

#include <array>
#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace {

using namespace sim;

std::vector<byte> Payload(std::string_view text) {
    std::vector<byte> out(text.size());
    for (usize i = 0u; i < text.size(); ++i) out[i] = static_cast<byte>(text[i]);
    return out;
}

} // namespace

TEST_CASE("save_schema encodes deterministically regardless of insertion order") {
    SaveEnvelope a;
    a.created_at = 1700000000ULL;
    a.play_seconds = 12345ULL;
    a.mods.push_back(SaveModRef{"pack.zeta", "2.0.0", "sha_z"});
    a.mods.push_back(SaveModRef{"pack.alpha", "1.0.0", "sha_a"});
    REQUIRE(a.UpsertRecord(SaveRecord{"world.flags", 2u, Payload("flags")}).has_value());
    REQUIRE(a.UpsertRecord(SaveRecord{"party.roster", 1u, Payload("roster")}).has_value());

    SaveEnvelope b;
    b.created_at = 1700000000ULL;
    b.play_seconds = 12345ULL;
    b.mods.push_back(SaveModRef{"pack.alpha", "1.0.0", "sha_a"});
    b.mods.push_back(SaveModRef{"pack.zeta", "2.0.0", "sha_z"});
    REQUIRE(b.UpsertRecord(SaveRecord{"party.roster", 1u, Payload("roster")}).has_value());
    REQUIRE(b.UpsertRecord(SaveRecord{"world.flags", 2u, Payload("flags")}).has_value());

    const auto bytes_a = EncodeSave(a);
    const auto bytes_b = EncodeSave(b);
    REQUIRE(bytes_a.has_value());
    REQUIRE(bytes_b.has_value());
    CHECK(*bytes_a == *bytes_b);

    const auto decoded = DecodeSave(*bytes_a);
    REQUIRE(decoded.has_value());
    CHECK(decoded->magic == kSaveSchemaMagic);
    CHECK(decoded->schema == kSaveSchemaVersion);
    CHECK(decoded->created_at == 1700000000ULL);
    CHECK(decoded->play_seconds == 12345ULL);
    REQUIRE(decoded->mods.size() == 2u);
    CHECK(decoded->mods[0].pack_id == "pack.alpha");
    CHECK(decoded->mods[1].pack_id == "pack.zeta");
    REQUIRE(decoded->records.size() == 2u);
    CHECK(decoded->records[0].id == "party.roster");
    CHECK(decoded->records[1].id == "world.flags");
}

TEST_CASE("save_schema supports string-id record CRUD") {
    SaveEnvelope env;
    CHECK(env.UpsertRecord(SaveRecord{"", 1u, Payload("bad")}) == std::unexpected(SaveSchemaError::InvalidRecord));
    REQUIRE(env.UpsertRecord(SaveRecord{"inv.items", 10u, Payload("v1")}).has_value());
    REQUIRE(env.UpsertRecord(SaveRecord{"inv.items", 11u, Payload("v2")}).has_value());

    const auto* found = env.FindRecord("inv.items");
    REQUIRE(found != nullptr);
    CHECK(found->type_tag == 11u);
    CHECK(found->payload == Payload("v2"));
    CHECK(env.records.size() == 1u);

    CHECK(env.RemoveRecord("inv.items"));
    CHECK(env.FindRecord("inv.items") == nullptr);
    CHECK_FALSE(env.RemoveRecord("inv.items"));
}

TEST_CASE("save_schema diffs missing, changed, and added mods deterministically") {
    SaveEnvelope env;
    env.mods = {
        SaveModRef{"pack.missing", "1.0.0", "h1"},
        SaveModRef{"pack.changed_ver", "1.0.0", "h2"},
        SaveModRef{"pack.changed_sha", "1.0.0", "h3"},
        SaveModRef{"pack.same", "1.0.0", "h4"},
    };
    const std::vector<SaveModRef> active = {
        SaveModRef{"pack.added", "3.0.0", "h9"},
        SaveModRef{"pack.same", "1.0.0", "h4"},
        SaveModRef{"pack.changed_sha", "1.0.0", "h3_new"},
        SaveModRef{"pack.changed_ver", "1.1.0", "h2"},
    };

    const auto report = env.Diff(active);
    CHECK_FALSE(report.Compatible());
    CHECK_FALSE(report.empty());
    REQUIRE(report.missing.size() == 1u);
    CHECK(report.missing[0].pack_id == "pack.missing");
    CHECK(report.missing[0].kind == SaveModDiffKind::Missing);

    REQUIRE(report.changed.size() == 2u);
    CHECK(report.changed[0].pack_id == "pack.changed_sha");
    CHECK(report.changed[1].pack_id == "pack.changed_ver");

    REQUIRE(report.added.size() == 1u);
    CHECK(report.added[0].pack_id == "pack.added");
    CHECK(report.added[0].kind == SaveModDiffKind::Added);

    const std::vector<SaveModRef> compatible_active = {
        SaveModRef{"pack.missing", "1.0.0", "h1"},     SaveModRef{"pack.changed_ver", "1.0.0", "h2"},
        SaveModRef{"pack.changed_sha", "1.0.0", "h3"}, SaveModRef{"pack.same", "1.0.0", "h4"},
        SaveModRef{"pack.extra", "0.1.0", "h5"},
    };
    const auto ok_report = env.Diff(compatible_active);
    CHECK(ok_report.Compatible());
    CHECK_FALSE(ok_report.empty());
    CHECK(ok_report.added.size() == 1u);
}

TEST_CASE("save_schema reports all encode and decode errors") {
    SaveEnvelope bad_magic;
    bad_magic.magic = {'N', 'O', 'P', 'E'};
    CHECK(EncodeSave(bad_magic) == std::unexpected(SaveSchemaError::BadMagic));

    SaveEnvelope bad_schema;
    bad_schema.schema = 99u;
    CHECK(EncodeSave(bad_schema) == std::unexpected(SaveSchemaError::UnsupportedSchema));

    SaveEnvelope dup_mod;
    dup_mod.mods = {SaveModRef{"dup", "1.0", "a"}, SaveModRef{"dup", "1.0", "b"}};
    CHECK(EncodeSave(dup_mod) == std::unexpected(SaveSchemaError::DuplicateMod));

    SaveEnvelope bad_mod;
    bad_mod.mods = {SaveModRef{"", "1.0", "a"}};
    CHECK(EncodeSave(bad_mod) == std::unexpected(SaveSchemaError::InvalidModRef));

    SaveEnvelope dup_key;
    dup_key.records = {SaveRecord{"k", 1u, {}}, SaveRecord{"k", 2u, {}}};
    CHECK(EncodeSave(dup_key) == std::unexpected(SaveSchemaError::DuplicateKey));

    SaveEnvelope valid;
    valid.created_at = 42u;
    REQUIRE(valid.UpsertRecord(SaveRecord{"slot.0", 1u, Payload("hello")}).has_value());
    const auto encoded = EncodeSave(valid);
    REQUIRE(encoded.has_value());

    CHECK(DecodeSave(*encoded, encoded->size() - 1u) == std::unexpected(SaveSchemaError::SizeLimitExceeded));
    CHECK(DecodeSave(ByteSpan{encoded->data(), 2u}) == std::unexpected(SaveSchemaError::Truncated));
    CHECK(DecodeSave(ByteSpan{encoded->data(), 40u}) == std::unexpected(SaveSchemaError::Truncated));
    CHECK(DecodeSave(ByteSpan{encoded->data(), encoded->size() - 4u}) ==
          std::unexpected(SaveSchemaError::ChecksumMismatch));

    auto tampered_magic = *encoded;
    tampered_magic[0] = byte{'X'};
    CHECK(DecodeSave(tampered_magic) == std::unexpected(SaveSchemaError::BadMagic));

    auto tampered_schema = *encoded;
    tampered_schema[4] = byte{9u};
    CHECK(DecodeSave(tampered_schema) == std::unexpected(SaveSchemaError::UnsupportedSchema));

    auto tampered_body = *encoded;
    tampered_body[12] = static_cast<byte>(static_cast<u8>(tampered_body[12]) ^ u8{1u});
    CHECK(DecodeSave(tampered_body) == std::unexpected(SaveSchemaError::ChecksumMismatch));
}

TEST_CASE("save_schema matches frozen OBS1 v1 golden fixture and rejects legacy v2/corrupt inputs") {
    static constexpr std::array<u8, 123u> kGoldenObs1 = {
        0x4Fu, 0x42u, 0x53u, 0x31u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0xF1u, 0x53u, 0x65u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x39u, 0x30u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Au, 0x00u, 0x00u, 0x00u,
        0x70u, 0x61u, 0x63u, 0x6Bu, 0x2Eu, 0x61u, 0x6Cu, 0x70u, 0x68u, 0x61u, 0x05u, 0x00u, 0x00u, 0x00u, 0x31u, 0x2Eu,
        0x30u, 0x2Eu, 0x30u, 0x05u, 0x00u, 0x00u, 0x00u, 0x73u, 0x68u, 0x61u, 0x5Fu, 0x61u, 0x01u, 0x00u, 0x00u, 0x00u,
        0x0Cu, 0x00u, 0x00u, 0x00u, 0x70u, 0x61u, 0x72u, 0x74u, 0x79u, 0x2Eu, 0x72u, 0x6Fu, 0x73u, 0x74u, 0x65u, 0x72u,
        0x07u, 0x00u, 0x00u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u, 0x61u, 0x62u, 0x63u, 0x50u, 0xCDu, 0xABu, 0xC0u, 0x3Bu,
        0xADu, 0xF2u, 0x05u, 0xCFu, 0xE3u, 0xE9u, 0x30u, 0x37u, 0xC4u, 0x33u, 0x7Du, 0xB9u, 0x2Eu, 0x11u, 0xB2u, 0x6Bu,
        0x6Cu, 0x1Fu, 0xC8u, 0x57u, 0x3Bu, 0xEBu, 0x54u, 0x25u, 0x91u, 0x58u, 0x72u,
    };

    std::vector<byte> expected(kGoldenObs1.size());
    for (usize i = 0u; i < kGoldenObs1.size(); ++i) expected[i] = static_cast<byte>(kGoldenObs1[i]);

    SaveEnvelope env;
    env.created_at = 1700000000ULL;
    env.play_seconds = 12345ULL;
    env.mods.push_back(SaveModRef{"pack.alpha", "1.0.0", "sha_a"});
    REQUIRE(env.UpsertRecord(SaveRecord{"party.roster", 7u, Payload("abc")}).has_value());
    const auto encoded = EncodeSave(env);
    REQUIRE(encoded.has_value());
    CHECK(*encoded == expected);

    const auto decoded = DecodeSave(expected);
    REQUIRE(decoded.has_value());
    CHECK(decoded->magic == std::array<u8, 4>{'O', 'B', 'S', '1'});
    CHECK(decoded->schema == 1u);
    CHECK(decoded->created_at == 1700000000ULL);
    CHECK(decoded->play_seconds == 12345ULL);
    REQUIRE(decoded->mods.size() == 1u);
    CHECK(decoded->mods[0] == SaveModRef{"pack.alpha", "1.0.0", "sha_a"});
    REQUIRE(decoded->records.size() == 1u);
    CHECK(decoded->records[0] == SaveRecord{"party.roster", 7u, Payload("abc")});

    // Reject legacy OBS2 magic and schema version 2.
    auto legacy_magic = expected;
    legacy_magic[3] = byte{'2'};
    CHECK(DecodeSave(legacy_magic) == std::unexpected(SaveSchemaError::BadMagic));
    auto legacy_schema = expected;
    legacy_schema[4] = byte{2u};
    CHECK(DecodeSave(legacy_schema) == std::unexpected(SaveSchemaError::UnsupportedSchema));
}
