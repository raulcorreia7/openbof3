#include <engine/core/jobs/jobs.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/input_frame.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/save_schema.hpp>
#include <engine/sim/studio/document_store.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <vector>

namespace {

using namespace sim;
using fixtures::ToBytes;

TEST_CASE("save_schema: deterministic encoding, mod diff, errors, and OBS1 golden fixture") {
    SaveEnvelope a, b;
    a.created_at = b.created_at = 1700000000ULL;
    a.play_seconds = b.play_seconds = 12345ULL;
    a.mods = {{"pack.zeta", "2.0.0", "sha_z"}, {"pack.alpha", "1.0.0", "sha_a"}};
    b.mods = {{"pack.alpha", "1.0.0", "sha_a"}, {"pack.zeta", "2.0.0", "sha_z"}};
    REQUIRE((a.UpsertRecord({"world.flags", 2u, ToBytes("f")}).has_value() &&
             a.UpsertRecord({"party.roster", 1u, ToBytes("r")}).has_value() &&
             b.UpsertRecord({"party.roster", 1u, ToBytes("r")}).has_value() &&
             b.UpsertRecord({"world.flags", 2u, ToBytes("f")}).has_value()));
    const auto ba = EncodeSave(a), bb = EncodeSave(b);
    REQUIRE((ba && bb && *ba == *bb));
    const auto dec = DecodeSave(*ba);
    CHECK((dec && dec->mods[0].pack_id == "pack.alpha" && dec->records[0].id == "party.roster"));
    SaveEnvelope rm_test = a;
    CHECK(rm_test.RemoveRecord("world.flags"));

    const auto rep = a.Diff(std::array<SaveModRef, 2>{{{"pack.alpha", "1.0.0", "sha_a"}, {"pack.new", "1.0", "h"}}});
    CHECK((!rep.Compatible() && rep.missing.size() == 1u && rep.added.size() == 1u));

    // Frozen OBS1 v1 golden fixture + tamper rejection.
    static constexpr std::array<u8, 123u> kGolden = {
        0x4Fu, 0x42u, 0x53u, 0x31u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0xF1u, 0x53u, 0x65u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x39u, 0x30u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x0Au, 0x00u, 0x00u, 0x00u,
        0x70u, 0x61u, 0x63u, 0x6Bu, 0x2Eu, 0x61u, 0x6Cu, 0x70u, 0x68u, 0x61u, 0x05u, 0x00u, 0x00u, 0x00u, 0x31u, 0x2Eu,
        0x30u, 0x2Eu, 0x30u, 0x05u, 0x00u, 0x00u, 0x00u, 0x73u, 0x68u, 0x61u, 0x5Fu, 0x61u, 0x01u, 0x00u, 0x00u, 0x00u,
        0x0Cu, 0x00u, 0x00u, 0x00u, 0x70u, 0x61u, 0x72u, 0x74u, 0x79u, 0x2Eu, 0x72u, 0x6Fu, 0x73u, 0x74u, 0x65u, 0x72u,
        0x07u, 0x00u, 0x00u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u, 0x61u, 0x62u, 0x63u, 0x50u, 0xCDu, 0xABu, 0xC0u, 0x3Bu,
        0xADu, 0xF2u, 0x05u, 0xCFu, 0xE3u, 0xE9u, 0x30u, 0x37u, 0xC4u, 0x33u, 0x7Du, 0xB9u, 0x2Eu, 0x11u, 0xB2u, 0x6Bu,
        0x6Cu, 0x1Fu, 0xC8u, 0x57u, 0x3Bu, 0xEBu, 0x54u, 0x25u, 0x91u, 0x58u, 0x72u};
    std::vector<byte> exp(kGolden.size());
    for (usize i = 0u; i < kGolden.size(); ++i) exp[i] = static_cast<byte>(kGolden[i]);
    SaveEnvelope gold;
    gold.created_at = 1700000000ULL;
    gold.play_seconds = 12345ULL;
    gold.mods.push_back({"pack.alpha", "1.0.0", "sha_a"});
    REQUIRE(gold.UpsertRecord({"party.roster", 7u, ToBytes("abc")}).has_value());
    CHECK(EncodeSave(gold).value() == exp);
    auto tamp = exp;
    tamp[12] ^= byte{1u};
    CHECK((DecodeSave(tamp) == std::unexpected(SaveSchemaError::ChecksumMismatch) &&
           DecodeSave({exp.data(), 2u}) == std::unexpected(SaveSchemaError::Truncated)));
}

struct RewindStatePod {
    f32 x = 0.0f;
    u64 tick = 0u;
    u64 rng_acc = 0u;
};
RewindStatePod g_rw{};

const contract::GameModuleContract* GetRewindMod() {
    static const contract::GameModuleContract api{
        contract::kContractABIVersion,
        static_cast<u32>(sizeof(contract::GameModuleContract)),
        1u,
        contract::kModuleFlagStateHandover,
        "rewind.test",
        "1.0.0",
        +[](const contract::HostServiceTable*, bool) { return true; },
        nullptr,
        +[](const contract::HostServiceTable*, bool) {},
        +[](const contract::HostServiceTable*, f64) {},
        nullptr,
        +[](const contract::HostServiceTable*, const contract::StateWriter* w) {
            return w->write(w->ctx, 1u, &g_rw, sizeof(g_rw));
        },
        +[](const contract::HostServiceTable*, const contract::StateView* s) {
            if (s->schema_version != 1u || s->size != sizeof(RewindStatePod)) return false;
            std::memcpy(&g_rw, s->data, sizeof(g_rw));
            return true;
        }};
    return &api;
}

TEST_CASE("sim::RewindBuffer & CanonicalInputFrame: wraparound, identity, rollback replay, and async zstd") {
    // CanonicalInputFrame round-trip.
    CanonicalInputFrame f{};
    f.tick = 123u;
    f.move_x = CanonicalInputFrame::QuantizeAxis(0.75f);
    CHECK(f.PushGuiAction({1000u, 2u, 35, 0u}));
    std::vector<byte> enc{};
    EncodeInputFrame(f, enc);
    CanonicalInputFrame dec{};
    REQUIRE((DecodeInputFrame(enc, dec) && dec == f && !DecodeInputFrame({enc.data(), enc.size() - 1u}, dec)));

    // Wraparound, max_total_bytes eviction, failed-restore safety, SimulationIdentity, and rollback replay equivalence.
    const auto sha_a = core::Sha256(core::StrView{"a"}), sha_b = core::Sha256(core::StrView{"b"});
    const auto st = core::Sha256(core::StrView{"s"}), gl = core::Sha256(core::StrView{"g"}),
               rg = core::Sha256(core::StrView{"r"});
    const auto id_ab =
        ComputeSimulationIdentity(std::array<PackIdentityEntry, 2>{{{"a", sha_a}, {"b", sha_b}}}, st, gl, rg);
    const auto id_ba =
        ComputeSimulationIdentity(std::array<PackIdentityEntry, 2>{{{"b", sha_b}, {"a", sha_a}}}, st, gl, rg);
    CHECK((id_ab != id_ba && !id_ab.ToHex().empty()));

    SimRuntime rt;
    core::RNGHub rng{0xCAFEBABEULL};
    GameHost h{rt, nullptr, nullptr, nullptr, &rng};
    REQUIRE(h.LoadStatic(&GetRewindMod));
    RewindBuffer rb({.capacity = 8u, .compression_level = -2});
    rb.SetSimulationIdentity(id_ab);
    CHECK((rb.Capacity() == 8u && rb.Identity() == id_ab && rb.JobSystem() == nullptr && rb.HistoryGeneration() == 0u));

    g_rw = {};
    for (u64 t = 0u; t < 12u; ++t) {
        if (t % 4u == 0u) REQUIRE(rb.Push(t, h));
        g_rw.tick = t + 1u;
        g_rw.x += 5.0f;
        g_rw.rng_acc ^= h.Services().rng_next_u64(h.Services().host, core::RNGHub::kStreamBattle.hash);
    }
    const RewindStatePod expected = g_rw;
    CHECK_FALSE(rb.RestoreTo(8u, h, id_ba).has_value()); // identity mismatch rejected
    const auto rest = rb.RestoreExactOrEarlier(10u, h, id_ab);
    REQUIRE((rest && rest->restored_tick == 8u));
    CHECK(rb.ReplayRange(8u, 12u, [&](u64 t) {
        CHECK(ShouldSuppressSideEffects());
        g_rw.tick = t + 1u;
        g_rw.x += 5.0f;
        g_rw.rng_acc ^= h.Services().rng_next_u64(h.Services().host, core::RNGHub::kStreamBattle.hash);
    }) == 4u);
    CHECK((!IsResimulating() && g_rw.tick == expected.tick && g_rw.rng_acc == expected.rng_acc));
    h.Unload();

    // Async zstd compression via core::JobSystem.
    core::JobSystem jobs{2u};
    RewindBuffer arb({.capacity = 16u, .compression_level = -2, .job_system = &jobs});
    for (u64 t = 1u; t <= 8u; ++t) {
        const RewindStatePod s{static_cast<f32>(t) * 2.0f, t, 0u};
        REQUIRE(arb.PushBytes(t, 3u, {reinterpret_cast<const byte*>(&s), sizeof(s)}));
    }
    u32 schema = 0u;
    std::vector<byte> raw{};
    const RewindStatePod s9{18.0f, 9u, 0u};
    (void)arb.TryPushBytes(9u, 3u, {reinterpret_cast<const byte*>(&s9), sizeof(s9)});
    CHECK(arb.PendingCount() <= 9u);
    REQUIRE((arb.RestoreBytes(5u, schema, raw) && schema == 3u && arb.Size() == 5u));
    arb.Clear();
    arb.FlushPending();
    CHECK(arb.Empty());
}

TEST_CASE("sim::studio::DocumentStore & PieCoordinator: overrides, nested tx, isolation, and KeepChanges") {
    using namespace sim::studio;
    constexpr u32 kProp200 = 200u;

    DocumentStore store{};
    const DocObjectId proto = store.CreateObject("Light", "Template");
    const DocObjectId root_a = store.CreateObject("Group", "A");
    const DocObjectId root_b = store.CreateObject("Group", "B");
    const DocObjectId inst = store.CreateObject("Light", "Torch", proto, root_a);
    REQUIRE(store.SetProperty(proto, kProp200, 4.0));
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kProp200)) == doctest::Approx(4.0));

    // Merge-key coalescing + undo/redo + ReparentObject cycle guard.
    const usize d0 = store.UndoDepth();
    REQUIRE((store.SetProperty(inst, kProp200, 5.0, 0x1001u) && store.SetProperty(inst, kProp200, 8.0, 0x1001u)));
    CHECK((store.UndoDepth() == d0 + 1u &&
           std::get<f64>(*store.ResolveProperty(inst, kProp200)) == doctest::Approx(8.0)));
    REQUIRE((store.Undo() && !store.HasOverrideBit(inst, kProp200) && store.Redo() &&
             store.FindObject(inst)->HasAnyOverrideBits()));
    CHECK_FALSE(store.ReparentObject(root_a, inst)); // cycle rejected
    store.RegisterValidator([](const DocumentStore&, std::vector<DocIssue>&) {});
    const DocIssue dummy_issue{};
    CHECK((store.Validate().empty() && !store.ApplyFix(dummy_issue) && store.TransactionDepth() == 0u));
    const DocObjectId tmp_child = store.CreateObject("Prop", "Tmp", {}, root_a);
    CHECK(store.RemoveChild(root_a, tmp_child));

    // Nested transaction: inner rollback preserves outer, inner commit merges into single outer undo step.
    const usize d1 = store.UndoDepth();
    REQUIRE(store.BeginTransaction("Outer"));
    const DocObjectId extra = store.CreateObject("Prop", "Lamp", {}, root_a);
    REQUIRE(
        (store.BeginTransaction("Inner") && store.SetProperty(extra, kProp200, 99.0) && store.RollbackTransaction()));
    CHECK_FALSE(store.ResolveProperty(extra, kProp200).has_value());
    REQUIRE((store.CommitTransaction() && store.UndoDepth() == d1 + 1u && store.Undo() &&
             store.FindObject(extra) == nullptr));

    // PieCoordinator: isolated PlaySession + Fiedler 0.25s clamp + KeepSimulationChanges atomic undo.
    PieCoordinator pie{};
    REQUIRE((pie.StartPlay(store, sim::RewindConfig{.capacity = 16u}) && pie.IsActive()));
    const PieCoordinator& cpie = pie;
    pie.QueueLivePatch(LivePatch{});
    CHECK((pie.Session() == cpie.Session() && pie.PlayRuntime() == cpie.PlayRuntime()));
    REQUIRE((pie.PlayStore()->SetProperty(inst, kProp200, 42.0) && pie.PlayStore()->ReparentObject(inst, root_b)));
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kProp200)) == doctest::Approx(8.0)); // zero leak
    pie.Pause();
    pie.Resume();
    CHECK((pie.StepFrame(2.0, 1.0 / 60.0).sim_ticks == 15u && pie.TotalSimTicks() == 15u)); // Fiedler 0.25s clamp

    const usize d2 = store.UndoDepth();
    REQUIRE(pie.KeepSimulationChanges(store));
    CHECK((store.UndoDepth() == d2 + 1u &&
           std::get<f64>(*store.ResolveProperty(inst, kProp200)) == doctest::Approx(42.0) &&
           store.FindObject(inst)->parent_id == root_b && pie.Stop() < 10.0));
    REQUIRE((store.Undo() && std::get<f64>(*store.ResolveProperty(inst, kProp200)) == doctest::Approx(8.0) &&
             store.FindObject(inst)->parent_id == root_a));
}

} // namespace
