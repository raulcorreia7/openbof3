#include <engine/sim/save_schema.hpp>

#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace {

using namespace sim;

std::vector<byte> payload(std::string_view text) {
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
    REQUIRE(a.upsert_record(SaveRecord{"world.flags", 2u, payload("flags")}).has_value());
    REQUIRE(a.upsert_record(SaveRecord{"party.roster", 1u, payload("roster")}).has_value());

    SaveEnvelope b;
    b.created_at = 1700000000ULL;
    b.play_seconds = 12345ULL;
    b.mods.push_back(SaveModRef{"pack.alpha", "1.0.0", "sha_a"});
    b.mods.push_back(SaveModRef{"pack.zeta", "2.0.0", "sha_z"});
    REQUIRE(b.upsert_record(SaveRecord{"party.roster", 1u, payload("roster")}).has_value());
    REQUIRE(b.upsert_record(SaveRecord{"world.flags", 2u, payload("flags")}).has_value());

    const auto bytes_a = encode_save_v2(a);
    const auto bytes_b = encode_save_v2(b);
    REQUIRE(bytes_a.has_value());
    REQUIRE(bytes_b.has_value());
    CHECK(*bytes_a == *bytes_b);

    const auto decoded = decode_save_v2(*bytes_a);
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
    CHECK(env.upsert_record(SaveRecord{"", 1u, payload("bad")}) == std::unexpected(SaveSchemaError::InvalidRecord));
    REQUIRE(env.upsert_record(SaveRecord{"inv.items", 10u, payload("v1")}).has_value());
    REQUIRE(env.upsert_record(SaveRecord{"inv.items", 11u, payload("v2")}).has_value());

    const auto* found = env.find_record("inv.items");
    REQUIRE(found != nullptr);
    CHECK(found->type_tag == 11u);
    CHECK(found->payload == payload("v2"));
    CHECK(env.records.size() == 1u);

    CHECK(env.remove_record("inv.items"));
    CHECK(env.find_record("inv.items") == nullptr);
    CHECK_FALSE(env.remove_record("inv.items"));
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

    const auto report = env.diff(active);
    CHECK_FALSE(report.compatible());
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
    const auto ok_report = env.diff(compatible_active);
    CHECK(ok_report.compatible());
    CHECK_FALSE(ok_report.empty());
    CHECK(ok_report.added.size() == 1u);
}

TEST_CASE("save_schema reports all encode and decode errors") {
    SaveEnvelope bad_magic;
    bad_magic.magic = {'N', 'O', 'P', 'E'};
    CHECK(encode_save_v2(bad_magic) == std::unexpected(SaveSchemaError::BadMagic));

    SaveEnvelope bad_schema;
    bad_schema.schema = 99u;
    CHECK(encode_save_v2(bad_schema) == std::unexpected(SaveSchemaError::UnsupportedSchema));

    SaveEnvelope dup_mod;
    dup_mod.mods = {SaveModRef{"dup", "1.0", "a"}, SaveModRef{"dup", "1.0", "b"}};
    CHECK(encode_save_v2(dup_mod) == std::unexpected(SaveSchemaError::DuplicateMod));

    SaveEnvelope bad_mod;
    bad_mod.mods = {SaveModRef{"", "1.0", "a"}};
    CHECK(encode_save_v2(bad_mod) == std::unexpected(SaveSchemaError::InvalidModRef));

    SaveEnvelope dup_key;
    dup_key.records = {SaveRecord{"k", 1u, {}}, SaveRecord{"k", 2u, {}}};
    CHECK(encode_save_v2(dup_key) == std::unexpected(SaveSchemaError::DuplicateKey));

    SaveEnvelope valid;
    valid.created_at = 42u;
    REQUIRE(valid.upsert_record(SaveRecord{"slot.0", 1u, payload("hello")}).has_value());
    const auto encoded = encode_save_v2(valid);
    REQUIRE(encoded.has_value());

    CHECK(decode_save_v2(*encoded, encoded->size() - 1u) == std::unexpected(SaveSchemaError::SizeLimitExceeded));
    CHECK(decode_save_v2(ByteSpan{encoded->data(), 2u}) == std::unexpected(SaveSchemaError::Truncated));
    CHECK(decode_save_v2(ByteSpan{encoded->data(), 40u}) == std::unexpected(SaveSchemaError::Truncated));
    CHECK(decode_save_v2(ByteSpan{encoded->data(), encoded->size() - 4u}) ==
          std::unexpected(SaveSchemaError::ChecksumMismatch));

    auto tampered_magic = *encoded;
    tampered_magic[0] = byte{'X'};
    CHECK(decode_save_v2(tampered_magic) == std::unexpected(SaveSchemaError::BadMagic));

    auto tampered_schema = *encoded;
    tampered_schema[4] = byte{9u};
    CHECK(decode_save_v2(tampered_schema) == std::unexpected(SaveSchemaError::UnsupportedSchema));

    auto tampered_body = *encoded;
    tampered_body[12] = static_cast<byte>(static_cast<u8>(tampered_body[12]) ^ u8{1u});
    CHECK(decode_save_v2(tampered_body) == std::unexpected(SaveSchemaError::ChecksumMismatch));
}
