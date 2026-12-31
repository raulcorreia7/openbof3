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

TEST_CASE("save_schema: deterministic encoding, CRUD, mod diff, error cases, and OBS1 golden fixture") {
    SaveEnvelope a;
    SaveEnvelope b;
    a.created_at = b.created_at = 1700000000ULL;
    a.play_seconds = b.play_seconds = 12345ULL;
    a.mods = {{"pack.zeta", "2.0.0", "sha_z"}, {"pack.alpha", "1.0.0", "sha_a"}};
    b.mods = {{"pack.alpha", "1.0.0", "sha_a"}, {"pack.zeta", "2.0.0", "sha_z"}};
    REQUIRE((a.UpsertRecord({"world.flags", 2u, ToBytes("flags")}).has_value() &&
             a.UpsertRecord({"party.roster", 1u, ToBytes("roster")}).has_value() &&
             b.UpsertRecord({"party.roster", 1u, ToBytes("roster")}).has_value() &&
             b.UpsertRecord({"world.flags", 2u, ToBytes("flags")}).has_value()));

    const auto ba = EncodeSave(a);
    const auto bb = EncodeSave(b);
    REQUIRE((ba.has_value() && bb.has_value() && *ba == *bb));
    const auto dec = DecodeSave(*ba);
    REQUIRE((dec.has_value() && dec->magic == kSaveSchemaMagic && dec->schema == kSaveSchemaVersion &&
             dec->mods.size() == 2u && dec->mods[0].pack_id == "pack.alpha" && dec->records[0].id == "party.roster"));

    // Record CRUD.
    SaveEnvelope crud;
    CHECK(crud.UpsertRecord({"", 1u, ToBytes("bad")}) == std::unexpected(SaveSchemaError::InvalidRecord));
    REQUIRE((crud.UpsertRecord({"inv.items", 10u, ToBytes("v1")}).has_value() &&
             crud.UpsertRecord({"inv.items", 11u, ToBytes("v2")}).has_value()));
    CHECK((crud.FindRecord("inv.items")->type_tag == 11u && crud.FindRecord("inv.items")->payload == ToBytes("v2") &&
           crud.records.size() == 1u && crud.RemoveRecord("inv.items") && !crud.RemoveRecord("inv.items")));

    // Mod diff.
    SaveEnvelope diff_env;
    diff_env.mods = {{"pack.missing", "1.0.0", "h1"},
                     {"pack.changed_ver", "1.0.0", "h2"},
                     {"pack.changed_sha", "1.0.0", "h3"},
                     {"pack.same", "1.0.0", "h4"}};
    const std::array<SaveModRef, 4> active_mods{{{"pack.added", "3.0.0", "h9"},
                                                 {"pack.same", "1.0.0", "h4"},
                                                 {"pack.changed_sha", "1.0.0", "h3_new"},
                                                 {"pack.changed_ver", "1.1.0", "h2"}}};
    const auto rep = diff_env.Diff(active_mods);
    CHECK((!rep.Compatible() && rep.missing.size() == 1u && rep.missing[0].pack_id == "pack.missing" &&
           rep.changed.size() == 2u && rep.added.size() == 1u && rep.added[0].pack_id == "pack.added"));
    auto compat = diff_env.mods;
    compat.push_back({"pack.extra", "0.1.0", "h5"});
    CHECK((diff_env.Diff(compat).Compatible() && diff_env.Diff(compat).added.size() == 1u));

    // Encode/decode error matrix.
    SaveEnvelope bad_m;
    bad_m.magic = {'N', 'O', 'P', 'E'};
    CHECK(EncodeSave(bad_m) == std::unexpected(SaveSchemaError::BadMagic));
    SaveEnvelope bad_s;
    bad_s.schema = 99u;
    CHECK(EncodeSave(bad_s) == std::unexpected(SaveSchemaError::UnsupportedSchema));
    SaveEnvelope dup_m;
    dup_m.mods = {{"dup", "1.0", "a"}, {"dup", "1.0", "b"}};
    CHECK(EncodeSave(dup_m) == std::unexpected(SaveSchemaError::DuplicateMod));
    SaveEnvelope inv_m;
    inv_m.mods = {{"", "1.0", "a"}};
    CHECK(EncodeSave(inv_m) == std::unexpected(SaveSchemaError::InvalidModRef));
    SaveEnvelope dup_k;
    dup_k.records = {{"k", 1u, {}}, {"k", 2u, {}}};
    CHECK(EncodeSave(dup_k) == std::unexpected(SaveSchemaError::DuplicateKey));

    // Frozen OBS1 v1 golden fixture + tamper/legacy rejections.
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
    const auto gdec = DecodeSave(exp);
    REQUIRE((gdec.has_value() && gdec->mods[0] == SaveModRef{"pack.alpha", "1.0.0", "sha_a"} &&
             gdec->records[0] == SaveRecord{"party.roster", 7u, ToBytes("abc")}));

    CHECK(DecodeSave(exp, exp.size() - 1u) == std::unexpected(SaveSchemaError::SizeLimitExceeded));
    CHECK(DecodeSave({exp.data(), 2u}) == std::unexpected(SaveSchemaError::Truncated));
    CHECK(DecodeSave({exp.data(), exp.size() - 4u}) == std::unexpected(SaveSchemaError::ChecksumMismatch));
    auto t1 = exp;
    t1[3] = byte{'2'};
    CHECK(DecodeSave(t1) == std::unexpected(SaveSchemaError::BadMagic));
    auto t2 = exp;
    t2[4] = byte{2u};
    CHECK(DecodeSave(t2) == std::unexpected(SaveSchemaError::UnsupportedSchema));
    auto t3 = exp;
    t3[12] ^= byte{1u};
    CHECK(DecodeSave(t3) == std::unexpected(SaveSchemaError::ChecksumMismatch));
}

struct RewindStatePod {
    f32 x = 0.0f;
    u64 tick = 0u;
};
RewindStatePod g_rewind_state{};

const contract::GameModuleContract* GetRewindTestModule() {
    static const contract::GameModuleContract api{
        contract::kContractABIVersion,
        static_cast<u32>(sizeof(contract::GameModuleContract)),
        1u,
        contract::kModuleFlagStateHandover,
        "rewind.test.module",
        "1.0.0",
        +[](const contract::HostServiceTable*, bool) { return true; },
        nullptr,
        +[](const contract::HostServiceTable*, bool) {},
        +[](const contract::HostServiceTable*, f64) {},
        nullptr,
        +[](const contract::HostServiceTable*, const contract::StateWriter* w) {
            return w->write(w->ctx, 1u, &g_rewind_state, sizeof(g_rewind_state));
        },
        +[](const contract::HostServiceTable*, const contract::StateView* s) {
            if (s->schema_version != 1u || s->size != sizeof(RewindStatePod)) return false;
            std::memcpy(&g_rewind_state, s->data, sizeof(g_rewind_state));
            return true;
        }};
    return &api;
}

TEST_CASE("sim::RewindBuffer: wraparound, GameHost rewind, failed-restore safety, and SimulationIdentity") {
    RewindBuffer rb({.capacity = 8u, .compression_level = -2});
    CHECK((rb.Empty() && !rb.OldestTick().has_value() && !rb.LatestTick().has_value()));
    for (u64 t = 1u; t <= 12u; ++t) {
        const RewindStatePod s{static_cast<f32>(t) * 10.0f, t};
        REQUIRE(rb.PushBytes(t, 2u, {reinterpret_cast<const byte*>(&s), sizeof(s)}));
    }
    CHECK((rb.Size() == 8u && *rb.OldestTick() == 5u && *rb.LatestTick() == 12u && rb.TotalCompressedBytes() > 0u));

    u32 schema = 0u;
    std::vector<byte> raw{};
    RewindStatePod out{};
    REQUIRE((rb.StepBackBytes(schema, raw) && *rb.LatestTick() == 11u && schema == 2u));
    std::memcpy(&out, raw.data(), sizeof(out));
    CHECK((out.x == doctest::Approx(110.0f) && out.tick == 11u));
    REQUIRE((rb.RestoreBytes(7u, schema, raw) && *rb.LatestTick() == 7u && rb.Size() == 3u));
    CHECK_FALSE(rb.RestoreBytes(4u, schema, raw));
    rb.Clear();
    CHECK((rb.Empty() && rb.TotalCompressedBytes() == 0u));

    // GameHost push/rewind/step-back + failed restore preserves history.
    SimRuntime runtime;
    GameHost host{runtime};
    REQUIRE(host.LoadStatic(&GetRewindTestModule));
    for (u64 t = 1u; t <= 4u; ++t) {
        g_rewind_state = {static_cast<f32>(t) * 10.0f, t};
        REQUIRE(rb.Push(t, host));
    }
    const RewindStatePod bad{50.0f, 5u};
    REQUIRE(rb.PushBytes(5u, 999u, {reinterpret_cast<const byte*>(&bad), sizeof(bad)}));
    g_rewind_state = {60.0f, 6u};
    REQUIRE(rb.Push(6u, host));
    const usize orig_sz = rb.Size();
    const usize orig_b = rb.TotalCompressedBytes();
    CHECK((!rb.StepBack(host) && !rb.RewindTo(5u, host) && rb.Size() == orig_sz &&
           rb.TotalCompressedBytes() == orig_b && g_rewind_state.tick == 6u));
    REQUIRE((rb.RewindTo(3u, host) && rb.Size() == 3u && g_rewind_state.tick == 3u));

    // SimulationIdentity order sensitivity & restore rejection.
    const auto sha_a = core::Sha256(core::StrView{"a"});
    const auto sha_b = core::Sha256(core::StrView{"b"});
    const auto st = core::Sha256(core::StrView{"s"});
    const auto gl = core::Sha256(core::StrView{"g"});
    const auto rg = core::Sha256(core::StrView{"r"});
    const std::array<PackIdentityEntry, 2> ab{{{"alpha", sha_a}, {"beta", sha_b}}};
    const std::array<PackIdentityEntry, 2> ba{{{"beta", sha_b}, {"alpha", sha_a}}};
    const auto id_ab = ComputeSimulationIdentity(ab, st, gl, rg);
    const auto id_ba = ComputeSimulationIdentity(ba, st, gl, rg);
    CHECK((!id_ab.IsZero() && id_ab.ToHex().size() == 64u && id_ab != id_ba &&
           id_ab != ComputeSimulationIdentity(ab, st, core::Sha256(core::StrView{"g2"}), rg)));

    rb.Clear();
    rb.SetSimulationIdentity(id_ab);
    g_rewind_state = {42.0f, 10u};
    REQUIRE(rb.Push(10u, host));
    g_rewind_state = {99.0f, 15u};
    CHECK_FALSE(rb.RestoreTo(10u, host, id_ba).has_value());
    CHECK((g_rewind_state.tick == 15u && g_rewind_state.x == doctest::Approx(99.0f) && rb.Size() == 1u));
    rb.SetSimulationIdentity(id_ba);
    CHECK_FALSE(rb.RewindTo(10u, host));
    CHECK((g_rewind_state.tick == 15u && g_rewind_state.x == doctest::Approx(99.0f) && rb.Size() == 1u));
    const auto ok = rb.RestoreTo(10u, host, id_ab);
    REQUIRE((ok.has_value() && ok->restored_tick == 10u && ok->identity == id_ab && g_rewind_state.tick == 10u));
    const u64 gen = rb.HistoryGeneration();
    rb.InvalidateHistory();
    CHECK((rb.Empty() && rb.HistoryGeneration() == gen + 1u));

    // Capacity 0 disables rewind capture with zero entries and zero compressed bytes.
    RewindBuffer disabled_rb({.capacity = 0u, .compression_level = -2});
    CHECK((disabled_rb.Capacity() == 0u && disabled_rb.Size() == 0u && disabled_rb.TotalCompressedBytes() == 0u));
    const RewindStatePod zero_pod{1.0f, 1u};
    CHECK_FALSE(disabled_rb.PushBytes(1u, 1u, {reinterpret_cast<const byte*>(&zero_pod), sizeof(zero_pod)}));
    CHECK_FALSE(disabled_rb.Push(1u, host));
    CHECK((disabled_rb.Size() == 0u && disabled_rb.Empty() && disabled_rb.TotalCompressedBytes() == 0u));

    // max_total_bytes evicts oldest entries cleanly and rejects single entries exceeding budget.
    RewindBuffer probe_rb({.capacity = 4u, .compression_level = -2});
    REQUIRE(probe_rb.PushBytes(1u, 1u, {reinterpret_cast<const byte*>(&zero_pod), sizeof(zero_pod)}));
    const usize one_entry_bytes = probe_rb.TotalCompressedBytes();
    REQUIRE(one_entry_bytes > 0u);

    RewindBuffer tight_rb({.capacity = 16u, .compression_level = -2, .max_total_bytes = one_entry_bytes - 1u});
    CHECK_FALSE(tight_rb.PushBytes(1u, 1u, {reinterpret_cast<const byte*>(&zero_pod), sizeof(zero_pod)}));
    CHECK((tight_rb.Empty() && tight_rb.TotalCompressedBytes() == 0u));

    const usize budget_bytes = (one_entry_bytes * 2u) + 16u;
    RewindBuffer bounded_rb({.capacity = 16u, .compression_level = -2, .max_total_bytes = budget_bytes});
    for (u64 t = 1u; t <= 6u; ++t) {
        const RewindStatePod s{static_cast<f32>(t) * 3.0f, t};
        REQUIRE(bounded_rb.PushBytes(t, 1u, {reinterpret_cast<const byte*>(&s), sizeof(s)}));
        CHECK(bounded_rb.TotalCompressedBytes() <= budget_bytes);
    }
    CHECK((bounded_rb.Size() >= 1u && bounded_rb.Size() < 6u && *bounded_rb.OldestTick() > 1u &&
           *bounded_rb.LatestTick() == 6u && bounded_rb.TotalCompressedBytes() <= budget_bytes));

    host.Unload();
    CHECK_FALSE(rb.RewindTo(1u, host));
}

TEST_CASE("sim::CanonicalInputFrame & RewindBuffer: quantization, round-trip, and rollback replay equivalence") {
    CHECK((CanonicalInputFrame::QuantizeAxis(0.0f) == 0 && CanonicalInputFrame::QuantizeAxis(1.0f) == 32767 &&
           CanonicalInputFrame::QuantizeAxis(-1.0f) == -32767 && CanonicalInputFrame::QuantizeAxis(2.5f) == 32767 &&
           CanonicalInputFrame::DequantizeAxis(16384) == doctest::Approx(0.5f).epsilon(1e-3)));

    CanonicalInputFrame f{};
    f.tick = 123u;
    f.peer_mask = 3u;
    f.held_mask = 0x15u;
    f.pressed_edges = 4u;
    f.move_x = CanonicalInputFrame::QuantizeAxis(0.75f);
    f.move_y = CanonicalInputFrame::QuantizeAxis(-0.25f);
    f.cam_yaw = 1024;
    f.cam_pitch = -512;
    f.repeat_phase = 2u;
    for (u32 i = 0u; i < 32u; ++i) {
        CHECK(f.PushGuiAction({1000u + i, 1u + (i % 3u), static_cast<i32>(i * 10u), i}));
    }
    CHECK(f.GuiActions().size() == 32u);
    std::vector<byte> enc{};
    EncodeInputFrame(f, enc);
    CanonicalInputFrame dec{};
    REQUIRE((DecodeInputFrame(enc, dec) && dec == f));
    CHECK_FALSE(DecodeInputFrame({enc.data(), enc.size() - 1u}, dec));

    struct ReplayPod {
        u64 tick = 0u, frame_sum = 0u, rng_acc = 0u;
        i32 pos_x = 0, cam_yaw_acc = 0;
        u32 tap_count = 0u, gui_sum = 0u;
    };
    static ReplayPod g_sim{};
    static u32 g_audio = 0u;
    static u32 g_toast = 0u;
    auto get_mod = []() -> const contract::GameModuleContract* {
        static const contract::GameModuleContract api{
            contract::kContractABIVersion,
            static_cast<u32>(sizeof(contract::GameModuleContract)),
            1u,
            contract::kModuleFlagStateHandover,
            "rewind.replay",
            "1.0.0",
            +[](const contract::HostServiceTable*, bool) { return true; },
            nullptr,
            +[](const contract::HostServiceTable*, bool) {},
            +[](const contract::HostServiceTable*, f64) {},
            nullptr,
            +[](const contract::HostServiceTable*, const contract::StateWriter* w) {
                return w->write(w->ctx, 1u, &g_sim, sizeof(g_sim));
            },
            +[](const contract::HostServiceTable*, const contract::StateView* v) {
                if (v->schema_version != 1u || v->size != sizeof(ReplayPod)) return false;
                std::memcpy(&g_sim, v->data, sizeof(ReplayPod));
                return true;
            }};
        return &api;
    };

    std::array<CanonicalInputFrame, 20> tl{};
    for (u64 t = 0u; t < tl.size(); ++t) {
        tl[t].tick = t;
        tl[t].move_x = CanonicalInputFrame::QuantizeAxis(t >= 3u ? 0.5f : 0.0f);
        if (t == 7u) tl[t].pressed_edges = HostInputConfirm;
        if (t == 11u) tl[t].cam_yaw = 2048;
        if (t == 14u) REQUIRE(tl[t].PushGuiAction({.element_id = 77u, .action_kind = 2u, .value_i32 = 35}));
    }
    auto step = [&](GameHost& h, const CanonicalInputFrame& in) {
        h.Runtime().Memory().BeginFrame(false);
        const auto& svc = h.Services();
        g_sim.tick = in.tick + 1u;
        g_sim.frame_sum += svc.frame_index(svc.host);
        g_sim.rng_acc ^= svc.rng_next_u64(svc.host, core::RNGHub::kStreamBattle.hash);
        g_sim.pos_x += in.move_x / 64;
        g_sim.cam_yaw_acc += in.cam_yaw;
        if ((in.pressed_edges & HostInputConfirm) != 0u) {
            ++g_sim.tap_count;
            if (!ShouldSuppressSideEffects()) ++g_audio;
        }
        for (const auto& act : in.GuiActions()) {
            g_sim.gui_sum += static_cast<u32>(act.value_i32) + act.action_kind;
            if (!ShouldSuppressSideEffects()) ++g_toast;
        }
        std::array<byte, sizeof(u64)> mv{};
        core::StoreLe(mv.data(), g_sim.rng_acc);
        h.Runtime().ModSaves().Set("mod.replay", mv);
    };

    const auto id = ComputeSimulationIdentity({}, core::Sha256(core::StrView{"s"}), core::Sha256(core::StrView{"g"}),
                                              core::Sha256(core::StrView{"r"}));

    // Reference uninterrupted run.
    ReplayPod ref{};
    u64 ref_rng = 0u;
    {
        SimRuntime rt;
        core::RNGHub rng{0xCAFEBABE1234ULL};
        GameHost h{rt, nullptr, nullptr, nullptr, &rng};
        REQUIRE(h.LoadStatic(get_mod));
        g_sim = {};
        g_audio = g_toast = 0u;
        for (const auto& fr : tl) step(h, fr);
        ref = g_sim;
        ref_rng = h.Services().rng_next_u64(h.Services().host, core::RNGHub::kStreamBattle.hash);
        CHECK((g_audio == 1u && g_toast == 1u));
        h.Unload();
    }

    // Rollback + deterministic replay under resimulation suppression.
    SimRuntime rt;
    core::RNGHub rng{0xCAFEBABE1234ULL};
    GameHost h{rt, nullptr, nullptr, nullptr, &rng};
    REQUIRE(h.LoadStatic(get_mod));
    RewindBuffer rb({.capacity = 16u});
    rb.SetSimulationIdentity(id);
    g_sim = {};
    g_audio = g_toast = 0u;
    for (u64 t = 0u; t < tl.size(); ++t) {
        if (t % 5u == 0u) {
            HostRewindMetadata meta{};
            meta.clock_phase = t * 100u;
            meta.prev_buttons = t > 0u ? tl[t - 1u].held_mask : 0u;
            meta.repeat_state = {meta.prev_buttons, t, 1u};
            meta.pending_edges = tl[t].pressed_edges;
            REQUIRE(rb.Push(t, h, meta));
        }
        step(h, tl[t]);
    }
    const u32 a0 = g_audio;
    const u32 t0 = g_toast;
    const auto rest = rb.RestoreExactOrEarlier(12u, h, id);
    REQUIRE((rest.has_value() && rest->restored_tick == 10u && rest->clock_phase == 1000u &&
             rest->repeat_state.phase == 1u && !rest->host_rng_state.empty() && !rest->mod_storage_bytes.empty()));
    CHECK(rb.ReplayRange(rest->restored_tick, tl.size(), [&](u64 tick) {
        CHECK((rb.IsResimulating() && IsResimulating() && ShouldSuppressSideEffects()));
        step(h, tl[tick]);
    }) == 10u);
    CHECK((!IsResimulating() && g_audio == a0 && g_toast == t0));
    CHECK((g_sim.tick == ref.tick && g_sim.frame_sum == ref.frame_sum && g_sim.rng_acc == ref.rng_acc &&
           g_sim.pos_x == ref.pos_x && g_sim.cam_yaw_acc == ref.cam_yaw_acc && g_sim.tap_count == ref.tap_count &&
           g_sim.gui_sum == ref.gui_sum &&
           h.Services().rng_next_u64(h.Services().host, core::RNGHub::kStreamBattle.hash) == ref_rng));
    h.Unload();
}

TEST_CASE("sim::studio::DocumentStore: prototypes, overrides, tombstones, merge_key undo/redo, and ApplyFix") {
    using namespace sim::studio;
    constexpr u32 kPropRadius = 0u;
    constexpr u32 kPropIntensity = 1u;
    constexpr u64 kSliderMergeKey = 0x1001u;

    DocumentStore store{};
    const DocObjectId proto = store.CreateObject("Light", "Torch Template");
    const DocObjectId proto_child_a = store.CreateObject("Emitter", "Flame", {}, proto);
    const DocObjectId proto_child_b = store.CreateObject("Emitter", "Smoke", {}, proto);
    REQUIRE((proto.Valid() && proto_child_a.Valid() && proto_child_b.Valid()));
    REQUIRE(store.SetProperty(proto, kPropRadius, 4.0));
    REQUIRE(store.SetProperty(proto, kPropIntensity, 1.5));

    const DocObjectId inst = store.CreateObject("Light", "Hallway Torch", proto);
    REQUIRE(inst.Valid());
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kPropRadius)) == doctest::Approx(4.0));
    CHECK_FALSE(store.FindObject(inst)->HasAnyOverrideBits());

    // Override + drag coalescing via merge_key collapses consecutive slider edits into 1 undo step.
    const usize depth_before_drag = store.UndoDepth();
    REQUIRE(store.SetProperty(inst, kPropRadius, 5.0, kSliderMergeKey));
    REQUIRE(store.SetProperty(inst, kPropRadius, 6.5, kSliderMergeKey));
    REQUIRE(store.SetProperty(inst, kPropRadius, 8.0, kSliderMergeKey));
    CHECK((store.UndoDepth() == depth_before_drag + 1u && store.RedoDepth() == 0u));
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kPropRadius)) == doctest::Approx(8.0));
    CHECK(store.FindObject(inst)->HasOverrideBit(kPropRadius));

    // Undo restores prototype inheritance; Redo reapplies coalesced final value.
    REQUIRE(store.Undo());
    CHECK((store.UndoDepth() == depth_before_drag && store.RedoDepth() == 1u));
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kPropRadius)) == doctest::Approx(4.0));
    CHECK_FALSE(store.FindObject(inst)->HasAnyOverrideBits());
    REQUIRE(store.Redo());
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kPropRadius)) == doctest::Approx(8.0));

    // Revert clears override bit so prototype value shines through; Rollback discards uncommitted edits.
    REQUIRE(store.RevertProperty(inst, kPropRadius));
    CHECK((!store.FindObject(inst)->HasAnyOverrideBits() &&
           std::get<f64>(*store.ResolveProperty(inst, kPropRadius)) == doctest::Approx(4.0)));
    REQUIRE(store.BeginTransaction("Cancel Edit"));
    REQUIRE(store.SetProperty(inst, kPropIntensity, 9.0));
    REQUIRE(store.RollbackTransaction());
    CHECK(std::get<f64>(*store.ResolveProperty(inst, kPropIntensity)) == doctest::Approx(1.5));

    // Tombstone hides inherited prototype child on instance without mutating prototype.
    REQUIRE(store.RemoveChild(inst, proto_child_b));
    CHECK((store.FindObject(inst)->removed_children.size() == 1u && store.EffectiveChildren(inst).size() == 1u &&
           store.EffectiveChildren(inst)[0] == proto_child_a && store.FindObject(proto)->children.size() == 2u));

    // Plain-language validation + 1-click undoable ApplyFix.
    REQUIRE(store.SetProperty(inst, kPropIntensity, -2.0));
    store.RegisterValidator([](const DocumentStore& doc, std::vector<DocIssue>& out) {
        for (const DocObjectId id : doc.AllObjectIds()) {
            const auto val = doc.ResolveProperty(id, kPropIntensity);
            if (val.has_value() && std::holds_alternative<f64>(*val) && std::get<f64>(*val) <= 0.0) {
                out.push_back(DocIssue{
                    .severity = DocIssue::Severity::Warning,
                    .object_id = id,
                    .plain_summary = "Light brightness is turned off or negative.",
                    .plain_cause = "Lights with zero or negative brightness will not illuminate the scene.",
                    .fix_label = "Reset brightness to default",
                    .apply_fix = [id](DocumentStore& target) { (void)target.RevertProperty(id, kPropIntensity); },
                });
            }
        }
    });
    const auto issues = store.Validate();
    REQUIRE((issues.size() == 1u && issues[0].object_id == inst));
    const usize depth_before_fix = store.UndoDepth();
    REQUIRE(store.ApplyFix(issues[0]));
    CHECK((store.UndoDepth() == depth_before_fix + 1u && store.Validate().empty() &&
           std::get<f64>(*store.ResolveProperty(inst, kPropIntensity)) == doctest::Approx(1.5)));
    REQUIRE(store.Undo());
    CHECK(store.Validate().size() == 1u);
}

TEST_CASE(
    "sim::studio::PieCoordinator: isolation, Eject/Possess, PreSim patches, KeepChanges, clamp, and rewind guard") {
    using namespace sim::studio;
    constexpr u32 kPropPos = 0u;
    constexpr u32 kPropSpeed = 1u;

    DocumentStore edit_store{};
    const DocObjectId actor = edit_store.CreateObject("Actor", "Scout");
    REQUIRE(actor.Valid());
    REQUIRE(edit_store.SetProperty(actor, kPropPos, core::Vec3{1.0f, 2.0f, 3.0f}));
    REQUIRE(edit_store.SetProperty(actor, kPropSpeed, 5.0));

    // Edit -> Play -> mutate play store -> Stop guarantees zero leak into edit_store and < 10 ms teardown.
    PieCoordinator pie{};
    CHECK(pie.Mode() == PieMode::Edit);
    REQUIRE(pie.StartPlay(edit_store));
    CHECK((pie.Mode() == PieMode::Play && !pie.IsStudioCameraActive()));
    REQUIRE(pie.PlayStore()->SetProperty(actor, kPropSpeed, 99.0));
    CHECK(std::get<f64>(*edit_store.ResolveProperty(actor, kPropSpeed)) == doctest::Approx(5.0));

    // Simulate Eject/Possess + Pause/Resume transitions.
    REQUIRE(pie.Eject());
    CHECK((pie.Mode() == PieMode::Simulate && pie.IsStudioCameraActive()));
    REQUIRE(pie.Pause());
    CHECK((pie.Mode() == PieMode::Paused && pie.StepFrame(0.05).sim_ticks == 0u));
    REQUIRE(pie.Resume());
    CHECK(pie.Mode() == PieMode::Simulate);
    REQUIRE(pie.Possess());
    CHECK(pie.Mode() == PieMode::Play);

    // PreSim live patches apply atomically on StepFrame into m_play_store only.
    pie.QueueLivePatch(LivePatch{actor, kPropPos, core::Vec3{10.0f, 0.0f, -4.0f}});
    CHECK(pie.PendingPatchCount() == 1u);
    const PieStepResult step1 = pie.StepFrame(1.0 / 30.0, 1.0 / 60.0);
    CHECK((step1.sim_ticks == 2u && pie.PendingPatchCount() == 0u));
    CHECK(std::get<core::Vec3>(*pie.PlayStore()->ResolveProperty(actor, kPropPos)) == core::Vec3{10.0f, 0.0f, -4.0f});
    CHECK(std::get<core::Vec3>(*edit_store.ResolveProperty(actor, kPropPos)) == core::Vec3{1.0f, 2.0f, 3.0f});

    // Fiedler <= 0.25 s clamp: 2.0 s hitch is clamped to 0.25 s -> 15 ticks at 60 Hz.
    const PieStepResult clamped = pie.StepFrame(2.0, 1.0 / 60.0);
    CHECK((clamped.sim_ticks == 15u && clamped.render_alpha >= 0.0 && clamped.render_alpha < 1.0));

    // ScopedResimulation suppresses side effects across both PieCoordinator and sim::ShouldSuppressSideEffects().
    CHECK_FALSE((pie.IsResimulating() || sim::ShouldSuppressSideEffects()));
    {
        sim::studio::ScopedResimulation guard{pie};
        CHECK((pie.IsResimulating() && sim::ShouldSuppressSideEffects()));
        const PieStepResult resim_step = pie.StepFrame(1.0 / 60.0, 1.0 / 60.0);
        CHECK(resim_step.resimulating);
    }
    CHECK_FALSE((pie.IsResimulating() || sim::ShouldSuppressSideEffects()));

    // KeepSimulationChanges promotes all play edits into edit_store as ONE single undoable transaction.
    const usize edit_undo_before = edit_store.UndoDepth();
    REQUIRE(pie.KeepSimulationChanges(edit_store));
    CHECK(edit_store.UndoDepth() == edit_undo_before + 1u);
    CHECK(std::get<f64>(*edit_store.ResolveProperty(actor, kPropSpeed)) == doctest::Approx(99.0));
    CHECK(std::get<core::Vec3>(*edit_store.ResolveProperty(actor, kPropPos)) == core::Vec3{10.0f, 0.0f, -4.0f});

    // Stop tears down play store in < 10 ms and leaves edit_store cleanly undoable.
    const f64 teardown_ms = pie.Stop();
    CHECK((pie.Mode() == PieMode::Edit && pie.PlayStore() == nullptr && teardown_ms < 10.0));
    REQUIRE(edit_store.Undo());
    CHECK(std::get<f64>(*edit_store.ResolveProperty(actor, kPropSpeed)) == doctest::Approx(5.0));
    CHECK(std::get<core::Vec3>(*edit_store.ResolveProperty(actor, kPropPos)) == core::Vec3{1.0f, 2.0f, 3.0f});

    // StartSimulate begins directly in Simulate mode with isolated snapshot and zero leak on Stop.
    REQUIRE(pie.StartSimulate(edit_store));
    CHECK((pie.Mode() == PieMode::Simulate && pie.IsStudioCameraActive()));
    REQUIRE((pie.Session() != nullptr && pie.PlayRuntime() != nullptr && pie.PlayRewind() != nullptr));
    REQUIRE(pie.PlayStore()->SetProperty(actor, kPropSpeed, 42.0));
    CHECK(pie.Stop() < 10.0);
    CHECK((pie.Session() == nullptr && pie.PlayRuntime() == nullptr && pie.PlayRewind() == nullptr));
    CHECK(std::get<f64>(*edit_store.ResolveProperty(actor, kPropSpeed)) == doctest::Approx(5.0));
}

TEST_CASE("sim::studio::DocumentStore: unlimited override bitset, Create/Destroy/Reparent undo/redo, and nested tx") {
    using namespace sim::studio;
    constexpr u32 kPropHigh200 = 200u;
    constexpr u32 kPropHigh1024 = 1024u;

    DocumentStore store{};
    const DocObjectId proto = store.CreateObject("Archetype", "Hero Template");
    REQUIRE(proto.Valid());
    REQUIRE(store.SetProperty(proto, kPropHigh200, core::Str{"default_200"}));
    REQUIRE(store.SetProperty(proto, kPropHigh1024, i64{777}));
    CHECK((store.HasOverrideBit(proto, kPropHigh200) && store.HasOverrideBit(proto, kPropHigh1024)));

    const DocObjectId root_a = store.CreateObject("Group", "RootA");
    const DocObjectId root_b = store.CreateObject("Group", "RootB");
    const DocObjectId inst = store.CreateObject("Hero", "Hero Instance", proto, root_a);
    REQUIRE((root_a.Valid() && root_b.Valid() && inst.Valid()));
    CHECK(store.ObjectCount() == 4u);

    // Unlimited property index inheritance + override + undo/redo + revert.
    CHECK(std::get<core::Str>(*store.ResolveProperty(inst, kPropHigh200)) == "default_200");
    CHECK(std::get<i64>(*store.ResolveProperty(inst, kPropHigh1024)) == 777);
    CHECK_FALSE(store.HasOverrideBit(inst, kPropHigh200));

    REQUIRE(store.SetProperty(inst, kPropHigh200, core::Str{"override_200"}));
    REQUIRE(store.SetProperty(inst, kPropHigh1024, i64{999}));
    CHECK((store.HasOverrideBit(inst, kPropHigh200) && store.HasOverrideBit(inst, kPropHigh1024)));
    CHECK(std::get<core::Str>(*store.ResolveProperty(inst, kPropHigh200)) == "override_200");
    CHECK(std::get<i64>(*store.ResolveProperty(inst, kPropHigh1024)) == 999);

    REQUIRE(store.Undo());
    CHECK((!store.HasOverrideBit(inst, kPropHigh1024) &&
           std::get<i64>(*store.ResolveProperty(inst, kPropHigh1024)) == 777));
    REQUIRE(store.Redo());
    CHECK((store.HasOverrideBit(inst, kPropHigh1024) &&
           std::get<i64>(*store.ResolveProperty(inst, kPropHigh1024)) == 999));
    REQUIRE(store.RevertProperty(inst, kPropHigh200));
    CHECK((!store.HasOverrideBit(inst, kPropHigh200) &&
           std::get<core::Str>(*store.ResolveProperty(inst, kPropHigh200)) == "default_200"));

    // ReparentObject: cycle rejection + full undo/redo chain.
    CHECK_FALSE(store.ReparentObject(root_a, root_a));
    CHECK_FALSE(store.ReparentObject(root_a, inst));
    REQUIRE(store.ReparentObject(inst, root_b));
    CHECK((store.FindObject(inst)->parent_id == root_b && store.FindObject(root_a)->children.empty() &&
           store.FindObject(root_b)->children.size() == 1u && store.FindObject(root_b)->children[0] == inst));
    REQUIRE(store.Undo());
    CHECK((store.FindObject(inst)->parent_id == root_a && store.FindObject(root_b)->children.empty() &&
           store.FindObject(root_a)->children.size() == 1u && store.FindObject(root_a)->children[0] == inst));
    REQUIRE(store.Redo());
    CHECK(store.FindObject(inst)->parent_id == root_b);

    // DestroyObject prototype + Undo restores exact generational handle & prototype inheritance.
    REQUIRE(store.DestroyObject(proto));
    CHECK((store.FindObject(proto) == nullptr && store.ObjectCount() == 3u));
    CHECK_FALSE(store.ResolveProperty(inst, kPropHigh200).has_value());
    REQUIRE(store.Undo());
    CHECK((store.FindObject(proto) != nullptr && store.ObjectCount() == 4u));
    CHECK(std::get<core::Str>(*store.ResolveProperty(inst, kPropHigh200)) == "default_200");
    REQUIRE(store.Redo());
    CHECK((store.FindObject(proto) == nullptr && store.ObjectCount() == 3u));
    REQUIRE(store.Undo());
    CHECK(store.ObjectCount() == 4u);

    // DestroyObject parent detaches child and Undo restores exact parent/child links.
    REQUIRE(store.DestroyObject(root_b));
    CHECK((store.FindObject(root_b) == nullptr && store.FindObject(inst)->parent_id == DocObjectId{}));
    REQUIRE(store.Undo());
    CHECK((store.FindObject(root_b) != nullptr && store.FindObject(inst)->parent_id == root_b &&
           store.FindObject(root_b)->children.size() == 1u && store.FindObject(root_b)->children[0] == inst));

    // CreateObject undo & redo restores exact generational DocObjectId.
    const DocObjectId leaf = store.CreateObject("Prop", "Crate", {}, root_b);
    REQUIRE(leaf.Valid());
    CHECK((store.ObjectCount() == 5u && store.FindObject(root_b)->children.size() == 2u));
    REQUIRE(store.Undo());
    CHECK((store.FindObject(leaf) == nullptr && store.ObjectCount() == 4u &&
           store.FindObject(root_b)->children.size() == 1u));
    REQUIRE(store.Redo());
    CHECK((store.FindObject(leaf) != nullptr && store.ObjectCount() == 5u &&
           store.FindObject(leaf)->parent_id == root_b && store.FindObject(root_b)->children.size() == 2u));

    // Nested transactions: inner rollback preserves outer; inner commit merges into single outer undo step.
    const usize undo_before_nested = store.UndoDepth();
    REQUIRE(store.BeginTransaction("Outer"));
    CHECK(store.TransactionDepth() == 1u);
    const DocObjectId extra = store.CreateObject("Prop", "Lamp", {}, root_a);
    REQUIRE(extra.Valid());

    REQUIRE(store.BeginTransaction("InnerCancel"));
    CHECK(store.TransactionDepth() == 2u);
    REQUIRE(store.SetProperty(extra, kPropHigh200, core::Str{"canceled"}));
    REQUIRE(store.ReparentObject(extra, root_b));
    REQUIRE(store.RollbackTransaction());
    CHECK((store.TransactionDepth() == 1u && store.FindObject(extra)->parent_id == root_a &&
           !store.ResolveProperty(extra, kPropHigh200).has_value()));

    REQUIRE(store.BeginTransaction("InnerCommit"));
    REQUIRE(store.SetProperty(extra, kPropHigh200, core::Str{"committed_200"}));
    REQUIRE(store.CommitTransaction());
    CHECK(store.TransactionDepth() == 1u);
    REQUIRE(store.CommitTransaction());
    CHECK((store.TransactionDepth() == 0u && store.UndoDepth() == undo_before_nested + 1u));
    CHECK(std::get<core::Str>(*store.ResolveProperty(extra, kPropHigh200)) == "committed_200");

    // Single Undo reverses the entire nested transaction atomically.
    REQUIRE(store.Undo());
    CHECK((store.FindObject(extra) == nullptr && store.ObjectCount() == 5u));
    REQUIRE(store.Redo());
    CHECK((store.FindObject(extra) != nullptr &&
           std::get<core::Str>(*store.ResolveProperty(extra, kPropHigh200)) == "committed_200"));
}

TEST_CASE("sim::studio::PieCoordinator: isolated PlaySession runtime/rewind and KeepChanges structural diffs") {
    using namespace sim::studio;
    constexpr u32 kProp200 = 200u;

    DocumentStore edit_store{};
    const DocObjectId group_a = edit_store.CreateObject("Group", "A");
    const DocObjectId group_b = edit_store.CreateObject("Group", "B");
    const DocObjectId actor = edit_store.CreateObject("Actor", "Knight", {}, group_a);
    const DocObjectId prop = edit_store.CreateObject("Prop", "Barrel", {}, group_a);
    REQUIRE(edit_store.SetProperty(actor, kProp200, i64{10}));

    PieCoordinator pie{};
    REQUIRE(pie.StartPlay(edit_store, sim::RewindConfig{.capacity = 16u}));
    REQUIRE((pie.PlayRuntime() != nullptr && pie.PlayRewind() != nullptr && pie.PlayRewind()->Capacity() == 16u));

    // Mutate PlayStore (high prop index, reparent, destroy) and step isolated SimRuntime.
    REQUIRE(pie.PlayStore()->SetProperty(actor, kProp200, i64{42}));
    REQUIRE(pie.PlayStore()->ReparentObject(actor, group_b));
    REQUIRE(pie.PlayStore()->DestroyObject(prop));
    const PieStepResult res = pie.StepFrame(1.0 / 30.0, 1.0 / 60.0);
    CHECK((res.sim_ticks == 2u && pie.TotalSimTicks() == 2u));

    // ScopedResimulation activates PlayRewind()->IsResimulating() as well as global sim::IsResimulating().
    {
        sim::studio::ScopedResimulation guard{pie};
        CHECK((pie.IsResimulating() && pie.PlayRewind()->IsResimulating() && sim::IsResimulating()));
    }
    CHECK_FALSE((pie.IsResimulating() || pie.PlayRewind()->IsResimulating() || sim::IsResimulating()));

    // Edit store remains completely untouched before KeepSimulationChanges.
    CHECK((std::get<i64>(*edit_store.ResolveProperty(actor, kProp200)) == 10 &&
           edit_store.FindObject(actor)->parent_id == group_a && edit_store.FindObject(prop) != nullptr));

    const usize undo_before = edit_store.UndoDepth();
    REQUIRE(pie.KeepSimulationChanges(edit_store));
    CHECK(edit_store.UndoDepth() == undo_before + 1u);
    CHECK((std::get<i64>(*edit_store.ResolveProperty(actor, kProp200)) == 42 &&
           edit_store.FindObject(actor)->parent_id == group_b && edit_store.FindObject(prop) == nullptr));
    CHECK(pie.Stop() < 10.0);

    // One Undo reverts all promoted property + reparent + destroy changes together.
    REQUIRE(edit_store.Undo());
    CHECK((std::get<i64>(*edit_store.ResolveProperty(actor, kProp200)) == 10 &&
           edit_store.FindObject(actor)->parent_id == group_a && edit_store.FindObject(prop) != nullptr));
}

TEST_CASE("sim::RewindBuffer: async zstd compression via core::JobSystem and double-buffered staging") {
    core::JobSystem jobs{2u};
    RewindBuffer rb({.capacity = 32u, .compression_level = -2, .job_system = &jobs});
    CHECK(rb.JobSystem() == &jobs);

    // Non-blocking TryPushBytes enqueues into double-buffered staging; FlushPending commits in exact order.
    usize accepted = 0u;
    for (u64 t = 1u; t <= 16u; ++t) {
        const RewindStatePod s{static_cast<f32>(t) * 5.0f, t};
        if (rb.TryPushBytes(t, 1u, {reinterpret_cast<const byte*>(&s), sizeof(s)})) {
            ++accepted;
        }
    }
    CHECK(accepted >= 2u);
    rb.FlushPending();
    CHECK((rb.PendingCount() == 0u && rb.Size() == accepted && rb.TotalCompressedBytes() > 0u));

    // Blocking PushBytes with JobSystem* waits only when both staging slots are busy and preserves every tick.
    rb.Clear();
    for (u64 t = 1u; t <= 12u; ++t) {
        const RewindStatePod s{static_cast<f32>(t) * 2.0f, t};
        REQUIRE(rb.PushBytes(t, 3u, {reinterpret_cast<const byte*>(&s), sizeof(s)}));
    }
    u32 schema = 0u;
    std::vector<byte> raw{};
    REQUIRE(rb.RestoreBytes(7u, schema, raw));
    REQUIRE((schema == 3u && raw.size() == sizeof(RewindStatePod)));
    RewindStatePod out{};
    std::memcpy(&out, raw.data(), sizeof(out));
    CHECK((out.tick == 7u && out.x == doctest::Approx(14.0f) && rb.Size() == 7u));

    // Clear() invalidates in-flight async compressions without resurrecting stale ticks.
    for (u64 t = 100u; t <= 104u; ++t) {
        const RewindStatePod s{static_cast<f32>(t), t};
        (void)rb.TryPushBytes(t, 1u, {reinterpret_cast<const byte*>(&s), sizeof(s)});
    }
    rb.Clear();
    rb.FlushPending();
    CHECK((rb.Empty() && rb.TotalCompressedBytes() == 0u));
}

} // namespace
