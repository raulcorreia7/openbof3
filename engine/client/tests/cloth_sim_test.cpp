#include <engine/client/cloth_sim.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>

namespace {

using namespace client;
using namespace core;

TEST_CASE("cloth_sim: pinned socket stability and chain rest length preservation") {
    ClothSolver solver;
    ClothConfig cfg{};
    cfg.stretch_compliance = 0.0f;
    cfg.substeps = 4u;
    cfg.solver_iterations = 4u;
    solver.SetConfig(cfg);
    solver.InitChain(5u, Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -0.5f, 0.0f}, 1.0f);
    const StrID socket_id{"cape_pin"};
    solver.AddPin(0u, socket_id, Vec3{0.0f, 0.0f, 0.0f});

    SocketTransform sock{};
    sock.matrix = math::Translate(Vec3{2.0f, 5.0f, 1.0f});
    solver.SetSocketTransform(socket_id, sock);
    for (int i = 0; i < 60; ++i) solver.Step(1.0f / 60.0f);

    const auto pos = solver.Positions();
    REQUIRE(pos.size() == 5u);
    CHECK(math::Distance(pos[0], Vec3{2.0f, 5.0f, 1.0f}) < 1e-4f);
    for (usize i = 0u; i + 1u < pos.size(); ++i) {
        CHECK(math::Distance(pos[i], pos[i + 1u]) == doctest::Approx(0.5f).epsilon(0.05f));
    }
}

TEST_CASE("cloth_sim: capsule collider pushout prevents penetration") {
    ClothSolver solver;
    solver.InitChain(4u, Vec3{0.0f, 2.0f, 0.0f}, Vec3{0.0f, -0.4f, 0.0f}, 1.0f);
    solver.AddPin(0u);
    const ClothCapsule cap{Vec3{-1.0f, 1.2f, 0.0f}, Vec3{1.0f, 1.2f, 0.0f}, 0.5f};
    solver.AddCapsuleCollider(cap);

    for (int i = 0; i < 45; ++i) solver.Step(1.0f / 60.0f);
    for (usize i = 1u; i < solver.ParticleCount(); ++i) {
        const Vec3 p = solver.Positions()[i];
        const Vec3 ab = cap.b - cap.a;
        const f32 t = std::clamp(math::Dot(p - cap.a, ab) / math::LengthSq(ab), 0.0f, 1.0f);
        const Vec3 closest = cap.a + ab * t;
        CHECK(math::Distance(p, closest) >= cap.radius - 0.01f);
    }
}

TEST_CASE("cloth_sim: wind and owner velocity drag deflect cloth") {
    ClothSolver calm;
    ClothSolver windy;
    calm.InitChain(4u, Vec3{0.0f, 3.0f, 0.0f}, Vec3{0.0f, -0.5f, 0.0f});
    windy.InitChain(4u, Vec3{0.0f, 3.0f, 0.0f}, Vec3{0.0f, -0.5f, 0.0f});
    calm.AddPin(0u);
    windy.AddPin(0u);

    for (int i = 0; i < 60; ++i) {
        calm.Step(1.0f / 60.0f, Vec3{0.0f}, Vec3{0.0f});
        windy.Step(1.0f / 60.0f, Vec3{12.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 4.0f});
    }
    CHECK(windy.Positions().back().x > calm.Positions().back().x + 0.5f);
    CHECK(windy.Positions().back().z < calm.Positions().back().z - 0.05f);
}

TEST_CASE("cloth_sim: zero heap allocations during 120 steady-state frames") {
    ClothSolver solver;
    solver.InitGrid(4u, 4u, Vec3{0.0f, 3.0f, 0.0f}, Vec3{0.25f, 0.0f, 0.0f}, Vec3{0.0f, -0.25f, 0.0f});
    solver.ReserveColliders(4u);
    const StrID pin_sock{"shoulder"};
    solver.AddPin(0u, pin_sock, Vec3{0.0f});
    solver.AddPin(3u, pin_sock, Vec3{0.75f, 0.0f, 0.0f});
    solver.AddCapsuleCollider(ClothCapsule{Vec3{0.35f, 2.0f, 0.0f}, Vec3{0.35f, 1.0f, 0.0f}, 0.25f});

    SocketTransform sock{};
    for (int w = 0; w < 10; ++w) {
        sock.matrix = math::Translate(Vec3{static_cast<f32>(w) * 0.01f, 3.0f, 0.0f});
        solver.SetSocketTransform(pin_sock, sock);
        solver.Step(1.0f / 60.0f, Vec3{2.0f, 0.0f, 0.5f}, Vec3{0.5f, 0.0f, 0.0f});
    }

    fixtures::AllocationCounter counter;
    for (int frame = 0; frame < 120; ++frame) {
        sock.matrix = math::Translate(Vec3{static_cast<f32>(frame) * 0.005f, 3.0f, 0.0f});
        solver.SetSocketTransform(pin_sock, sock);
        solver.Step(1.0f / 60.0f, Vec3{2.0f, 0.0f, 0.5f}, Vec3{0.5f, 0.0f, 0.0f});
    }
    const u64 allocs = counter.Finish();
    REQUIRE_MESSAGE(allocs == 0u, "steady-state cloth simulation performed heap allocations!");
}

} // namespace
