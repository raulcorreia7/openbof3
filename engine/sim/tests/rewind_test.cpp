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

} // namespace
