#include <engine/client/particles.hpp>

#include <bit>
#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <vector>

namespace {

using namespace client;
using namespace core;

TEST_CASE("particles: deterministic spawn and simulation produce bit-identical output") {
    constexpr usize kCap = 256u;
    constexpr f32 kDt = 1.0f / 60.0f;

    EmitterConfig cfg{};
    cfg.spawn_rate = 120.0f;
    cfg.life_min = 0.4f;
    cfg.life_max = 1.2f;
    cfg.speed_min = 1.5f;
    cfg.speed_max = 4.5f;
    cfg.size_start = 0.8f;
    cfg.size_end = 0.1f;
    cfg.drag = 0.5f;
    cfg.start_color = LinearColor{1.0f, 0.3f, 0.1f, 1.0f};
    cfg.end_color = LinearColor{0.1f, 0.4f, 1.0f, 0.0f};
    cfg.gradient_space = GradientSpace::Oklab;
    cfg.emissive_start = 2.0f;
    cfg.emissive_end = 0.0f;
    cfg.shape = EmitterShape::Cone;
    cfg.cone_half_angle_rad = 0.35f;
    cfg.bindless_texture = 7u;

    ParticlePool a;
    ParticlePool b;
    a.reserve(kCap);
    b.reserve(kCap);

    Xoshiro256PlusPlus rng_a{0xCAFEBABE12345678ULL};
    Xoshiro256PlusPlus rng_b{0xCAFEBABE12345678ULL};

    CHECK(a.emit_from_config(Vec3{1.0f, 2.0f, 3.0f}, 32u, cfg, rng_a) == 32u);
    CHECK(b.emit_from_config(Vec3{1.0f, 2.0f, 3.0f}, 32u, cfg, rng_b) == 32u);

    for (int frame = 0; frame < 60; ++frame) {
        a.simulate(kDt, cfg, rng_a);
        b.simulate(kDt, cfg, rng_b);
    }

    REQUIRE(a.live_count() == b.live_count());
    REQUIRE(a.live_count() > 0u);
    for (usize i = 0u; i < a.live_count(); ++i) {
        CHECK(std::bit_cast<u32>(a.pos_x()[i]) == std::bit_cast<u32>(b.pos_x()[i]));
        CHECK(std::bit_cast<u32>(a.pos_y()[i]) == std::bit_cast<u32>(b.pos_y()[i]));
        CHECK(std::bit_cast<u32>(a.pos_z()[i]) == std::bit_cast<u32>(b.pos_z()[i]));
        CHECK(std::bit_cast<u32>(a.vel_x()[i]) == std::bit_cast<u32>(b.vel_x()[i]));
        CHECK(std::bit_cast<u32>(a.color_r()[i]) == std::bit_cast<u32>(b.color_r()[i]));
        CHECK(std::bit_cast<u32>(a.color_g()[i]) == std::bit_cast<u32>(b.color_g()[i]));
        CHECK(std::bit_cast<u32>(a.color_b()[i]) == std::bit_cast<u32>(b.color_b()[i]));
        CHECK(std::bit_cast<u32>(a.emissive()[i]) == std::bit_cast<u32>(b.emissive()[i]));
        CHECK(a.texture_slot()[i] == b.texture_slot()[i]);
    }
}

TEST_CASE("particles: swap-and-pop compaction and capacity clamping") {
    ParticlePool pool;
    pool.reserve(3u);
    CHECK(pool.capacity() == 3u);
    CHECK(pool.live_count() == 0u);

    CHECK(!pool.spawn(Vec3{0.0f}, Vec3{0.0f}, 0.0f, 1.0f, 1.0f, kWhite, 0.0f, 1u));
    CHECK(pool.spawn(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f}, 10.0f, 1.0f, 1.0f, kWhite, 0.0f, 10u));
    CHECK(pool.spawn(Vec3{2.0f, 0.0f, 0.0f}, Vec3{0.0f}, 0.1f, 1.0f, 1.0f, kWhite, 0.0f, 20u));
    CHECK(pool.spawn(Vec3{3.0f, 0.0f, 0.0f}, Vec3{0.0f}, 10.0f, 1.0f, 1.0f, kWhite, 0.0f, 30u));
    CHECK(!pool.spawn(Vec3{4.0f, 0.0f, 0.0f}, Vec3{0.0f}, 10.0f, 1.0f, 1.0f, kWhite, 0.0f, 40u));
    REQUIRE(pool.live_count() == 3u);

    EmitterConfig cfg{};
    cfg.gravity = Vec3{0.0f};
    Xoshiro256PlusPlus rng{42u};
    pool.simulate(0.2f, cfg, rng);

    REQUIRE(pool.live_count() == 2u);
    // Particle at slot 1 expired and must be replaced by former last slot (texture 30).
    CHECK(pool.texture_slot()[0] == 10u);
    CHECK(pool.texture_slot()[1] == 30u);
    CHECK(pool.pos_x()[0] == doctest::Approx(1.0f));
    CHECK(pool.pos_x()[1] == doctest::Approx(3.0f));

    pool.clear();
    CHECK(pool.live_count() == 0u);
    CHECK(pool.capacity() == 3u);
}

TEST_CASE("particles: Oklab vs Linear gradient interpolation over lifetime") {
    EmitterConfig cfg_lin{};
    cfg_lin.gravity = Vec3{0.0f};
    cfg_lin.start_color = LinearColor{1.0f, 0.0f, 0.0f, 1.0f};
    cfg_lin.end_color = LinearColor{0.0f, 1.0f, 1.0f, 1.0f};
    cfg_lin.gradient_space = GradientSpace::Linear;

    EmitterConfig cfg_ok = cfg_lin;
    cfg_ok.gradient_space = GradientSpace::Oklab;

    ParticlePool pool_lin;
    ParticlePool pool_ok;
    pool_lin.reserve(1u);
    pool_ok.reserve(1u);

    REQUIRE(pool_lin.spawn(Vec3{0.0f}, Vec3{0.0f}, 1.0f, 1.0f, 1.0f, cfg_lin.start_color, 0.0f, 0u));
    REQUIRE(pool_ok.spawn(Vec3{0.0f}, Vec3{0.0f}, 1.0f, 1.0f, 1.0f, cfg_ok.start_color, 0.0f, 0u));

    Xoshiro256PlusPlus rng{7u};
    pool_lin.simulate(0.5f, cfg_lin, rng);
    pool_ok.simulate(0.5f, cfg_ok, rng);

    const LinearColor got_lin{pool_lin.color_r()[0], pool_lin.color_g()[0], pool_lin.color_b()[0],
                              pool_lin.color_a()[0]};
    const LinearColor got_ok{pool_ok.color_r()[0], pool_ok.color_g()[0], pool_ok.color_b()[0], pool_ok.color_a()[0]};
    const LinearColor exp_lin = mix_linear(cfg_lin.start_color, cfg_lin.end_color, 0.5f);
    const LinearColor exp_ok = mix_oklab(cfg_ok.start_color, cfg_ok.end_color, 0.5f);

    CHECK(got_lin.r == doctest::Approx(exp_lin.r).epsilon(1e-5f));
    CHECK(got_lin.g == doctest::Approx(exp_lin.g).epsilon(1e-5f));
    CHECK(got_lin.b == doctest::Approx(exp_lin.b).epsilon(1e-5f));

    CHECK(got_ok.r == doctest::Approx(exp_ok.r).epsilon(1e-5f));
    CHECK(got_ok.g == doctest::Approx(exp_ok.g).epsilon(1e-5f));
    CHECK(got_ok.b == doctest::Approx(exp_ok.b).epsilon(1e-5f));

    CHECK(std::fabs(got_ok.r - got_lin.r) + std::fabs(got_ok.g - got_lin.g) + std::fabs(got_ok.b - got_lin.b) > 0.05f);
}

TEST_CASE("particles: billboard emission count and descending camera depth sort") {
    ParticlePool pool;
    pool.reserve(4u);
    REQUIRE(pool.spawn(Vec3{0.0f, 0.0f, 2.0f}, Vec3{0.0f}, 5.0f, 1.0f, 1.0f, kWhite, 0.0f, 1u));
    REQUIRE(pool.spawn(Vec3{0.0f, 0.0f, 10.0f}, Vec3{0.0f}, 5.0f, 2.0f, 2.0f, kWhite, 0.0f, 2u));
    REQUIRE(pool.spawn(Vec3{3.0f, 4.0f, 0.0f}, Vec3{0.0f}, 5.0f, 0.5f, 0.5f, kWhite, 0.0f, 3u));

    std::vector<SpriteInstance> sprites;
    sprites.reserve(4u);
    pool.emit_billboards(Vec3{0.0f, 0.0f, 0.0f}, sprites);

    REQUIRE(sprites.size() == 3u);
    CHECK(sprites[0].bindless_texture == 2u);
    CHECK(sprites[0].camera_depth == doctest::Approx(10.0f));
    CHECK(sprites[0].size == Vec2{2.0f, 2.0f});

    CHECK(sprites[1].bindless_texture == 3u);
    CHECK(sprites[1].camera_depth == doctest::Approx(5.0f));
    CHECK(sprites[1].size == Vec2{0.5f, 0.5f});

    CHECK(sprites[2].bindless_texture == 1u);
    CHECK(sprites[2].camera_depth == doctest::Approx(2.0f));
    CHECK(sprites[2].size == Vec2{1.0f, 1.0f});
}

TEST_CASE("particles: zero heap allocations during 120 steady-state frames") {
    constexpr usize kCap = 512u;
    ParticlePool pool;
    pool.reserve(kCap);

    std::vector<SpriteInstance> billboards;
    billboards.reserve(kCap);

    EmitterConfig cfg{};
    cfg.spawn_rate = 240.0f;
    cfg.life_min = 0.25f;
    cfg.life_max = 0.75f;
    cfg.shape = EmitterShape::Box;
    cfg.shape_extents = Vec3{2.0f, 1.0f, 2.0f};
    cfg.gradient_space = GradientSpace::Oklab;

    Xoshiro256PlusPlus rng{999u};
    const Vec3 camera{0.0f, 5.0f, 12.0f};

    // Warmup
    for (int w = 0; w < 10; ++w) {
        pool.simulate(1.0f / 60.0f, cfg, rng);
        pool.emit_billboards(camera, billboards);
    }

    fixtures::AllocationCounter counter;
    usize emitted_total = 0u;
    for (int frame = 0; frame < 120; ++frame) {
        pool.simulate(1.0f / 60.0f, cfg, rng);
        pool.emit_billboards(camera, billboards);
        emitted_total += billboards.size();
    }
    const u64 allocs = counter.finish();

    CHECK(emitted_total > 0u);
    REQUIRE_MESSAGE(allocs == 0u, "steady-state particle simulation/emission performed heap allocations!");
}

} // namespace
