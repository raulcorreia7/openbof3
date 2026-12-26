#include <engine/sim/rewind.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>

namespace {

TEST_CASE("sim::RewindBuffer: ring wraparound, zstd -2 compression, exact rewind, and step-back") {
    sim::SimWorld world;
    const sim::Entity actor = world.Registry().create();
    auto& tf = world.Registry().emplace<sim::Transform>(actor);
    tf.position = {0.0f, 0.0f, 0.0f};

    sim::RewindBuffer rewind(sim::RewindConfig{.capacity = 8u, .compression_level = -2});
    CHECK(rewind.Empty());
    CHECK_FALSE(rewind.OldestTick().has_value());
    CHECK_FALSE(rewind.LatestTick().has_value());

    for (core::u64 tick = 1u; tick <= 12u; ++tick) {
        world.Registry().get<sim::Transform>(actor).position.x = static_cast<core::f32>(tick) * 10.0f;
        REQUIRE(rewind.Push(tick, world));
    }

    CHECK(rewind.Size() == 8u);
    REQUIRE(rewind.OldestTick().has_value());
    REQUIRE(rewind.LatestTick().has_value());
    CHECK(*rewind.OldestTick() == 5u);
    CHECK(*rewind.LatestTick() == 12u);
    CHECK(rewind.TotalCompressedBytes() > 0u);

    // StepBack restores tick 11.
    REQUIRE(rewind.StepBack(world));
    CHECK(*rewind.LatestTick() == 11u);
    CHECK(world.Registry().get<sim::Transform>(actor).position.x == doctest::Approx(110.0f));

    // RewindTo restores exact tick 7 and truncates newer entries.
    REQUIRE(rewind.RewindTo(7u, world));
    CHECK(*rewind.LatestTick() == 7u);
    CHECK(rewind.Size() == 3u);
    CHECK(world.Registry().get<sim::Transform>(actor).position.x == doctest::Approx(70.0f));

    // Rewinding older than oldest tick fails safely.
    CHECK_FALSE(rewind.RewindTo(4u, world));

    rewind.Clear();
    CHECK(rewind.Empty());
    CHECK(rewind.TotalCompressedBytes() == 0u);
}

} // namespace
