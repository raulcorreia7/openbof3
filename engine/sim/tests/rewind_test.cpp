#include <engine/sim/game_host.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>

#include <cstring>
#include <doctest/doctest.h>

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

} // namespace
