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
    for (u32 i = 0u; i < CanonicalInputFrame::kMaxGuiActions; ++i) {
        CHECK(f.PushGuiAction({1000u + i, 1u + (i % 3u), static_cast<i32>(i * 10u), i}));
    }
    CHECK_FALSE(f.PushGuiAction({.element_id = 9999u}));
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

} // namespace
