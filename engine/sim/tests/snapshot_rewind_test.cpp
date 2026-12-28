#include <engine/core/random/rng.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/input_frame.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/save_schema.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace save_schema_test_section {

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

} // namespace save_schema_test_section

namespace rewind_test_section {

namespace {

struct RewindStatePod {
    core::f32 x = 0.0f;
    core::u64 tick = 0u;
};

RewindStatePod g_rewind_state{};

bool RewindModLoad(const contract::HostServiceTable*, bool) {
    return true;
}
void RewindModUnload(const contract::HostServiceTable*, bool) {}
void RewindModTick(const contract::HostServiceTable*, core::f64) {}

bool RewindSerialize(const contract::HostServiceTable*, const contract::StateWriter* writer) {
    return writer->write(writer->ctx, 1u, &g_rewind_state, sizeof(g_rewind_state));
}

bool RewindDeserialize(const contract::HostServiceTable*, const contract::StateView* state) {
    if (state->schema_version != 1u || state->size != sizeof(RewindStatePod)) return false;
    std::memcpy(&g_rewind_state, state->data, sizeof(g_rewind_state));
    return true;
}

const contract::GameModuleContract* GetRewindTestModule() {
    static const contract::GameModuleContract api{
        contract::kContractABIVersion,
        static_cast<core::u32>(sizeof(contract::GameModuleContract)),
        1u,
        contract::kModuleFlagStateHandover,
        "rewind.test.module",
        "1.0.0",
        &RewindModLoad,
        nullptr,
        &RewindModUnload,
        &RewindModTick,
        nullptr,
        &RewindSerialize,
        &RewindDeserialize,
    };
    return &api;
}

TEST_CASE("sim::RewindBuffer: ring wraparound, zstd -2 compression, exact rewind, and step-back bytes") {
    sim::RewindBuffer rewind(sim::RewindConfig{.capacity = 8u, .compression_level = -2});
    CHECK(rewind.Empty());
    CHECK_FALSE(rewind.OldestTick().has_value());
    CHECK_FALSE(rewind.LatestTick().has_value());

    for (core::u64 tick = 1u; tick <= 12u; ++tick) {
        const RewindStatePod state{static_cast<core::f32>(tick) * 10.0f, tick};
        const core::ByteSpan raw{reinterpret_cast<const core::byte*>(&state), sizeof(state)};
        REQUIRE(rewind.PushBytes(tick, 2u, raw));
    }

    CHECK(rewind.Size() == 8u);
    REQUIRE(rewind.OldestTick().has_value());
    REQUIRE(rewind.LatestTick().has_value());
    CHECK(*rewind.OldestTick() == 5u);
    CHECK(*rewind.LatestTick() == 12u);
    CHECK(rewind.TotalCompressedBytes() > 0u);

    core::u32 schema = 0u;
    std::vector<core::byte> raw{};
    REQUIRE(rewind.StepBackBytes(schema, raw));
    CHECK(*rewind.LatestTick() == 11u);
    CHECK(schema == 2u);
    REQUIRE(raw.size() == sizeof(RewindStatePod));
    RewindStatePod restored{};
    std::memcpy(&restored, raw.data(), sizeof(restored));
    CHECK(restored.x == doctest::Approx(110.0f));
    CHECK(restored.tick == 11u);

    REQUIRE(rewind.RestoreBytes(7u, schema, raw));
    CHECK(*rewind.LatestTick() == 7u);
    CHECK(rewind.Size() == 3u);
    REQUIRE(raw.size() == sizeof(RewindStatePod));
    std::memcpy(&restored, raw.data(), sizeof(restored));
    CHECK(restored.x == doctest::Approx(70.0f));
    CHECK(restored.tick == 7u);

    CHECK_FALSE(rewind.RestoreBytes(4u, schema, raw));

    rewind.Clear();
    CHECK(rewind.Empty());
    CHECK(rewind.TotalCompressedBytes() == 0u);
}

TEST_CASE("sim::RewindBuffer: GameHost push, rewind, and step-back") {
    sim::SimRuntime runtime;
    sim::GameHost host{runtime};
    REQUIRE(host.LoadStatic(&GetRewindTestModule));

    g_rewind_state = {};
    sim::RewindBuffer rewind(sim::RewindConfig{.capacity = 8u, .compression_level = -2});

    for (core::u64 tick = 1u; tick <= 12u; ++tick) {
        g_rewind_state = {static_cast<core::f32>(tick) * 10.0f, tick};
        REQUIRE(rewind.Push(tick, host));
    }

    CHECK(rewind.Size() == 8u);
    CHECK(*rewind.OldestTick() == 5u);
    CHECK(*rewind.LatestTick() == 12u);

    REQUIRE(rewind.StepBack(host));
    CHECK(*rewind.LatestTick() == 11u);
    CHECK(g_rewind_state.x == doctest::Approx(110.0f));

    REQUIRE(rewind.RewindTo(7u, host));
    CHECK(*rewind.LatestTick() == 7u);
    CHECK(rewind.Size() == 3u);
    CHECK(g_rewind_state.x == doctest::Approx(70.0f));

    CHECK_FALSE(rewind.RewindTo(4u, host));

    host.Unload();
}

TEST_CASE("sim::RewindBuffer: failed RewindTo and StepBack preserve full rewind history") {
    sim::SimRuntime runtime;
    sim::GameHost host{runtime};
    REQUIRE(host.LoadStatic(&GetRewindTestModule));

    g_rewind_state = {};
    sim::RewindBuffer rewind(sim::RewindConfig{.capacity = 8u, .compression_level = -2});

    // Push valid ticks 1..4, then inject an incompatible schema at tick 5 and valid tick 6.
    for (core::u64 tick = 1u; tick <= 4u; ++tick) {
        g_rewind_state = {static_cast<core::f32>(tick) * 10.0f, tick};
        REQUIRE(rewind.Push(tick, host));
    }
    const RewindStatePod bad_state{50.0f, 5u};
    REQUIRE(
        rewind.PushBytes(5u, 999u, core::ByteSpan{reinterpret_cast<const core::byte*>(&bad_state), sizeof(bad_state)}));
    g_rewind_state = {60.0f, 6u};
    REQUIRE(rewind.Push(6u, host));

    const core::usize orig_size = rewind.Size();
    const core::usize orig_bytes = rewind.TotalCompressedBytes();
    const auto orig_oldest = rewind.OldestTick();
    const auto orig_latest = rewind.LatestTick();
    REQUIRE(orig_size == 6u);

    // StepBack targets tick 5 (schema 999 -> deserialize_state returns false): full history MUST remain intact!
    CHECK_FALSE(rewind.StepBack(host));
    CHECK(rewind.Size() == orig_size);
    CHECK(rewind.TotalCompressedBytes() == orig_bytes);
    CHECK(rewind.OldestTick() == orig_oldest);
    CHECK(rewind.LatestTick() == orig_latest);
    CHECK(g_rewind_state.tick == 6u);

    // Direct RewindTo(5) also fails without trimming tick 6!
    CHECK_FALSE(rewind.RewindTo(5u, host));
    CHECK(rewind.Size() == orig_size);
    CHECK(rewind.TotalCompressedBytes() == orig_bytes);
    CHECK(rewind.LatestTick() == orig_latest);

    // Valid RewindTo(3) succeeds and trims ticks 4..6 only AFTER restore succeeds.
    REQUIRE(rewind.RewindTo(3u, host));
    CHECK(rewind.Size() == 3u);
    CHECK(*rewind.LatestTick() == 3u);
    CHECK(g_rewind_state.tick == 3u);
    CHECK(g_rewind_state.x == doctest::Approx(30.0f));

    // Unloaded host rejects restore and preserves remaining ticks 1..3.
    host.Unload();
    const core::usize before_unloaded_size = rewind.Size();
    const core::usize before_unloaded_bytes = rewind.TotalCompressedBytes();
    CHECK_FALSE(rewind.RewindTo(1u, host));
    CHECK(rewind.Size() == before_unloaded_size);
    CHECK(rewind.TotalCompressedBytes() == before_unloaded_bytes);
}

TEST_CASE("sim::SimulationIdentity: order sensitivity, exclusion of per-user settings, and restore rejection") {
    const auto sha_a = core::Sha256(core::StrView{"pack-alpha-bytes"});
    const auto sha_b = core::Sha256(core::StrView{"pack-beta-bytes"});
    const auto startup = core::Sha256(core::StrView{"startup:hard=1"});
    const auto runtime_global = core::Sha256(core::StrView{"global:xp_mult=2"});
    const auto frozen_reg = core::Sha256(core::StrView{"registry:142-protos"});

    const std::array<sim::PackIdentityEntry, 2> order_ab{
        sim::PackIdentityEntry{.id = "alpha", .sha256 = sha_a},
        sim::PackIdentityEntry{.id = "beta", .sha256 = sha_b},
    };
    const std::array<sim::PackIdentityEntry, 2> order_ba{
        sim::PackIdentityEntry{.id = "beta", .sha256 = sha_b},
        sim::PackIdentityEntry{.id = "alpha", .sha256 = sha_a},
    };

    const auto id_ab = sim::ComputeSimulationIdentity(order_ab, startup, runtime_global, frozen_reg);
    const auto id_ab_repeat = sim::ComputeSimulationIdentity(order_ab, startup, runtime_global, frozen_reg);
    const auto id_ba = sim::ComputeSimulationIdentity(order_ba, startup, runtime_global, frozen_reg);
    const auto id_diff_global =
        sim::ComputeSimulationIdentity(order_ab, startup, core::Sha256(core::StrView{"global:xp_mult=3"}), frozen_reg);
    const auto id_diff_reg =
        sim::ComputeSimulationIdentity(order_ab, startup, runtime_global, core::Sha256(core::StrView{"registry:143"}));

    CHECK_FALSE(id_ab.IsZero());
    CHECK(id_ab == id_ab_repeat);
    CHECK(id_ab.ToHex().size() == 64u);
    CHECK(id_ab != id_ba);
    CHECK(id_ab != id_diff_global);
    CHECK(id_ab != id_diff_reg);

    // Per-user local preference changes do not feed ComputeSimulationIdentity, so identity stays identical.
    sim::SimRuntime runtime;
    sim::GameHost host{runtime};
    REQUIRE(host.LoadStatic(&GetRewindTestModule));

    sim::RewindBuffer rewind(sim::RewindConfig{.capacity = 8u});
    rewind.SetSimulationIdentity(id_ab);
    g_rewind_state = {42.0f, 10u};
    REQUIRE(rewind.Push(10u, host));

    // Mismatched expected identity MUST reject restore without mutating host or trimming history.
    g_rewind_state = {99.0f, 15u};
    CHECK_FALSE(rewind.RestoreTo(10u, host, id_ba).has_value());
    CHECK(g_rewind_state.tick == 15u);
    CHECK(rewind.Size() == 1u);

    // Switching active buffer identity without invalidating also rejects restoring older identity entries.
    rewind.SetSimulationIdentity(id_ba);
    CHECK_FALSE(rewind.RewindTo(10u, host));
    CHECK(g_rewind_state.tick == 15u);
    CHECK(rewind.Size() == 1u);

    // Explicit matching identity restores cleanly.
    const auto restored = rewind.RestoreTo(10u, host, id_ab);
    REQUIRE(restored.has_value());
    CHECK(restored->restored_tick == 10u);
    CHECK(restored->identity == id_ab);
    CHECK(g_rewind_state.tick == 10u);

    // InvalidateHistory clears buffer and bumps history generation (e.g. on prototype commit / ReloadMods).
    const core::u64 gen_before = rewind.HistoryGeneration();
    rewind.InvalidateHistory();
    CHECK(rewind.Empty());
    CHECK(rewind.HistoryGeneration() == gen_before + 1u);
    host.Unload();
}

TEST_CASE("sim::CanonicalInputFrame: quantization, bounded ModGuiAction, and binary round-trip") {
    CHECK(sim::CanonicalInputFrame::QuantizeAxis(0.0f) == 0);
    CHECK(sim::CanonicalInputFrame::QuantizeAxis(1.0f) == 32767);
    CHECK(sim::CanonicalInputFrame::QuantizeAxis(-1.0f) == -32767);
    CHECK(sim::CanonicalInputFrame::QuantizeAxis(2.5f) == 32767);
    CHECK(sim::CanonicalInputFrame::DequantizeAxis(16384) == doctest::Approx(0.5f).epsilon(1e-3));

    sim::CanonicalInputFrame frame{};
    frame.tick = 123u;
    frame.peer_mask = 0x3u;
    frame.held_mask = 0x15u;
    frame.pressed_edges = 0x04u;
    frame.move_x = sim::CanonicalInputFrame::QuantizeAxis(0.75f);
    frame.move_y = sim::CanonicalInputFrame::QuantizeAxis(-0.25f);
    frame.cam_yaw = 1024;
    frame.cam_pitch = -512;
    frame.repeat_phase = 2u;

    for (core::u32 i = 0u; i < sim::CanonicalInputFrame::kMaxGuiActions; ++i) {
        CHECK(frame.PushGuiAction(sim::ModGuiAction{
            .element_id = 1000u + i,
            .action_kind = 1u + (i % 3u),
            .value_i32 = static_cast<core::i32>(i * 10u),
            .flags = i,
        }));
    }
    CHECK_FALSE(frame.PushGuiAction(sim::ModGuiAction{.element_id = 9999u}));
    CHECK(frame.GuiActions().size() == sim::CanonicalInputFrame::kMaxGuiActions);

    std::vector<core::byte> encoded{};
    sim::EncodeInputFrame(frame, encoded);

    sim::CanonicalInputFrame decoded{};
    REQUIRE(sim::DecodeInputFrame(encoded, decoded));
    CHECK(decoded == frame);

    // Truncated buffer rejects cleanly.
    CHECK_FALSE(sim::DecodeInputFrame(core::ByteSpan{encoded.data(), encoded.size() - 1u}, decoded));
}

TEST_CASE("sim::RewindBuffer: actual restored tick and deterministic rollback replay equivalence") {
    struct ReplayPod {
        core::u64 tick = 0u;
        core::u64 frame_sum = 0u;
        core::u64 rng_acc = 0u;
        core::i32 pos_x = 0;
        core::i32 cam_yaw_acc = 0;
        core::u32 tap_count = 0u;
        core::u32 gui_action_sum = 0u;
    };

    static ReplayPod g_sim{};
    static core::u32 g_audio_fx_emitted = 0u;
    static core::u32 g_toast_emitted = 0u;

    auto get_replay_module = []() -> const contract::GameModuleContract* {
        static const contract::GameModuleContract api{
            contract::kContractABIVersion,
            static_cast<core::u32>(sizeof(contract::GameModuleContract)),
            1u,
            contract::kModuleFlagStateHandover,
            "rewind.replay.module",
            "1.0.0",
            +[](const contract::HostServiceTable*, bool) { return true; },
            nullptr,
            +[](const contract::HostServiceTable*, bool) {},
            +[](const contract::HostServiceTable*, core::f64) {},
            nullptr,
            +[](const contract::HostServiceTable*, const contract::StateWriter* w) {
                return w->write(w->ctx, 1u, &g_sim, sizeof(g_sim));
            },
            +[](const contract::HostServiceTable*, const contract::StateView* v) {
                if (v->schema_version != 1u || v->size != sizeof(ReplayPod)) return false;
                std::memcpy(&g_sim, v->data, sizeof(ReplayPod));
                return true;
            },
        };
        return &api;
    };

    // Build deterministic 20-tick input timeline containing a short tap, camera yaw turn, and ModGuiAction.
    std::array<sim::CanonicalInputFrame, 20> timeline{};
    for (core::u64 t = 0u; t < timeline.size(); ++t) {
        auto& f = timeline[t];
        f.tick = t;
        f.move_x = sim::CanonicalInputFrame::QuantizeAxis(t >= 3u ? 0.5f : 0.0f);
        if (t == 7u) {
            f.pressed_edges = sim::HostInputConfirm; // Short tap between snapshots
        }
        if (t == 11u) {
            f.cam_yaw = 2048; // Camera yaw turn
        }
        if (t == 14u) {
            REQUIRE(f.PushGuiAction(sim::ModGuiAction{.element_id = 77u, .action_kind = 2u, .value_i32 = 35}));
        }
    }

    auto step_tick = [&](sim::GameHost& host, const sim::CanonicalInputFrame& in) {
        host.Runtime().Memory().BeginFrame(false);
        const auto& svc = host.Services();
        g_sim.tick = in.tick + 1u;
        g_sim.frame_sum += svc.frame_index(svc.host);
        g_sim.rng_acc ^= svc.rng_next_u64(svc.host, core::RNGHub::kStreamBattle.hash);
        g_sim.pos_x += in.move_x / 64;
        g_sim.cam_yaw_acc += in.cam_yaw;
        if ((in.pressed_edges & sim::HostInputConfirm) != 0u) {
            ++g_sim.tap_count;
            if (!sim::ShouldSuppressSideEffects()) ++g_audio_fx_emitted;
        }
        for (const auto& act : in.GuiActions()) {
            g_sim.gui_action_sum += static_cast<core::u32>(act.value_i32) + act.action_kind;
            if (!sim::ShouldSuppressSideEffects()) ++g_toast_emitted;
        }
        std::array<core::byte, sizeof(core::u64)> mod_val{};
        core::StoreLe(mod_val.data(), g_sim.rng_acc);
        host.Runtime().ModSaves().Set("mod.replay", mod_val);
    };

    const auto identity = sim::ComputeSimulationIdentity(
        {}, core::Sha256(core::StrView{"s"}), core::Sha256(core::StrView{"g"}), core::Sha256(core::StrView{"r"}));

    // 1. Uninterrupted reference run (ticks 0..20).
    ReplayPod reference{};
    core::u64 ref_next_rng = 0u;
    {
        sim::SimRuntime runtime;
        core::RNGHub rng{0xCAFEBABE1234ULL};
        sim::GameHost host{runtime, nullptr, nullptr, nullptr, &rng};
        REQUIRE(host.LoadStatic(get_replay_module));
        g_sim = {};
        g_audio_fx_emitted = 0u;
        g_toast_emitted = 0u;
        for (const auto& frame : timeline) {
            step_tick(host, frame);
        }
        reference = g_sim;
        ref_next_rng = host.Services().rng_next_u64(host.Services().host, core::RNGHub::kStreamBattle.hash);
        CHECK(g_audio_fx_emitted == 1u);
        CHECK(g_toast_emitted == 1u);
        host.Unload();
    }

    // 2. Rollback + deterministic replay run: snapshot every 5 ticks (0, 5, 10, 15), rewind to target_tick=12
    //    (must return actual restored_tick == 10 <= 12), replay 10..20 under resimulation suppression!
    {
        sim::SimRuntime runtime;
        core::RNGHub rng{0xCAFEBABE1234ULL};
        sim::GameHost host{runtime, nullptr, nullptr, nullptr, &rng};
        REQUIRE(host.LoadStatic(get_replay_module));

        sim::RewindBuffer rewind(sim::RewindConfig{.capacity = 16u});
        rewind.SetSimulationIdentity(identity);

        g_sim = {};
        g_audio_fx_emitted = 0u;
        g_toast_emitted = 0u;

        for (core::u64 t = 0u; t < timeline.size(); ++t) {
            if (t % 5u == 0u) {
                sim::HostRewindMetadata meta{};
                meta.clock_phase = t * 100u;
                meta.prev_buttons = t > 0u ? timeline[t - 1u].held_mask : 0u;
                meta.repeat_state = sim::RepeatState{.last_held = meta.prev_buttons, .hold_ticks_q16 = t, .phase = 1u};
                meta.pending_edges = timeline[t].pressed_edges;
                REQUIRE(rewind.Push(t, host, meta));
            }
            step_tick(host, timeline[t]);
        }

        const core::u32 audio_before_replay = g_audio_fx_emitted;
        const core::u32 toast_before_replay = g_toast_emitted;

        // Target tick 12 lies between snapshots 10 and 15 -> actual restored tick MUST be 10!
        const auto restored = rewind.RestoreExactOrEarlier(12u, host, identity);
        REQUIRE(restored.has_value());
        CHECK(restored->restored_tick == 10u);
        CHECK(restored->restored_tick <= 12u);
        CHECK(restored->clock_phase == 1000u);
        CHECK(restored->repeat_state.phase == 1u);
        CHECK(restored->identity == identity);
        CHECK_FALSE(restored->host_rng_state.empty());
        CHECK_FALSE(restored->mod_storage_bytes.empty());

        CHECK_FALSE(sim::IsResimulating());
        const core::u64 replayed = rewind.ReplayRange(restored->restored_tick, timeline.size(), [&](core::u64 tick) {
            CHECK(rewind.IsResimulating());
            CHECK(sim::IsResimulating());
            CHECK(sim::ShouldSuppressSideEffects());
            step_tick(host, timeline[tick]);
        });
        CHECK(replayed == 10u);
        CHECK_FALSE(rewind.IsResimulating());
        CHECK_FALSE(sim::IsResimulating());

        // Side effects MUST have been suppressed during rollback replay.
        CHECK(g_audio_fx_emitted == audio_before_replay);
        CHECK(g_toast_emitted == toast_before_replay);

        // Final simulation state, mod storage, and next RNG draw MUST match uninterrupted run bit-for-bit!
        CHECK(g_sim.tick == reference.tick);
        CHECK(g_sim.frame_sum == reference.frame_sum);
        CHECK(g_sim.rng_acc == reference.rng_acc);
        CHECK(g_sim.pos_x == reference.pos_x);
        CHECK(g_sim.cam_yaw_acc == reference.cam_yaw_acc);
        CHECK(g_sim.tap_count == reference.tap_count);
        CHECK(g_sim.gui_action_sum == reference.gui_action_sum);
        const core::u64 replay_next_rng =
            host.Services().rng_next_u64(host.Services().host, core::RNGHub::kStreamBattle.hash);
        CHECK(replay_next_rng == ref_next_rng);
        host.Unload();
    }
}

} // namespace

} // namespace rewind_test_section
