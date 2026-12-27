#include <engine/core/math.hpp>
#include <engine/core/math/batch_simd.hpp>

#include <nanobench.h>
#include <vector>

void BenchMath() {
    ankerl::nanobench::Bench bench;
    bench.title("engine::math").relative(false);

    const Vec3 pos{3.0f, -2.0f, 5.0f};
    const Quat rot_a = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(35.0f));
    const Quat rot_b = math::QuatFromAxisAngle(Vec3{1.0f, 0.5f, 0.25f}, math::DegToRad(120.0f));
    const Vec3 scl{1.5f, 2.0f, 0.75f};
    const Mat4 rigid = math::ComposeTrs(pos, rot_a, Vec3{1.0f});
    const Vec3 v{1.2f, -3.4f, 5.6f};
    const Ray ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    const Triangle3D tri{Vec3{-2.0f, -2.0f, 0.0f}, Vec3{2.0f, -2.0f, 0.0f}, Vec3{0.0f, 2.0f, 0.0f}};

    bench.run("compose_trs (0-matmul)", [&] {
        const Mat4 m = math::ComposeTrs(pos, rot_a, scl);
        ankerl::nanobench::doNotOptimizeAway(m);
    });

    bench.run("inverse_rigid", [&] {
        const Mat4 inv = math::InverseRigid(rigid);
        ankerl::nanobench::doNotOptimizeAway(inv);
    });

    bench.run("quat rotate (15-mul Rodrigues)", [&] {
        const Vec3 out = math::Rotate(rot_a, v);
        ankerl::nanobench::doNotOptimizeAway(out);
    });

    bench.run("quat nlerp", [&] {
        const Quat out = math::Nlerp(rot_a, rot_b, 0.37f);
        ankerl::nanobench::doNotOptimizeAway(out);
    });

    bench.run("quat slerp", [&] {
        const Quat out = math::Slerp(rot_a, rot_b, 0.37f);
        ankerl::nanobench::doNotOptimizeAway(out);
    });

    bench.run("intersect_ray_triangle", [&] {
        const auto hit = IntersectRayTriangle(ray, tri);
        ankerl::nanobench::doNotOptimizeAway(hit);
    });

    constexpr usize kBatch = 4096u;
    std::vector<Vec3> pts_in(kBatch);
    std::vector<Vec3> pts_out(kBatch);
    std::vector<f32> cx(kBatch);
    std::vector<f32> cy(kBatch);
    std::vector<f32> cz(kBatch);
    std::vector<f32> rad(kBatch, 1.5f);
    std::vector<u8> vis(kBatch, 0u);
    for (usize i = 0; i < kBatch; ++i) {
        const f32 fi = static_cast<f32>(i) * 0.01f;
        pts_in[i] = Vec3{fi, -fi * 0.5f, 2.0f + fi * 0.25f};
        cx[i] = fi - 20.0f;
        cy[i] = (i % 7u) ? 0.5f : 50.0f;
        cz[i] = -5.0f - static_cast<f32>(i % 20u);
    }
    const Frustum frustum{{
        Plane{Vec3{1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{-1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, -1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 0.0f, -1.0f}, -0.1f},
        Plane{Vec3{0.0f, 0.0f, 1.0f}, 100.0f},
    }};

    bench.run("TransformPointsMat4Batch (4k Vec3)", [&] {
        core::math::TransformPointsMat4Batch(rigid, pts_in.data(), pts_out.data(), kBatch);
        ankerl::nanobench::doNotOptimizeAway(pts_out.data());
    });

    bench.run("CullSpheresFrustumBatch (4k spheres)", [&] {
        core::math::CullSpheresFrustumBatch(frustum, cx.data(), cy.data(), cz.data(), rad.data(), vis.data(), kBatch);
        ankerl::nanobench::doNotOptimizeAway(vis.data());
    });
}
