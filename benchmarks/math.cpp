#include <engine/base/math.hpp>

#include <nanobench.h>

void bench_math() {
    ankerl::nanobench::Bench bench;
    bench.title("engine::math").relative(false);

    const Vec3 pos{3.0f, -2.0f, 5.0f};
    const Quat rot_a = math::quat_from_axis_angle(Vec3{0.0f, 1.0f, 0.0f}, math::deg_to_rad(35.0f));
    const Quat rot_b = math::quat_from_axis_angle(Vec3{1.0f, 0.5f, 0.25f}, math::deg_to_rad(120.0f));
    const Vec3 scl{1.5f, 2.0f, 0.75f};
    const Mat4 rigid = math::compose_trs(pos, rot_a, Vec3{1.0f});
    const Vec3 v{1.2f, -3.4f, 5.6f};
    const Ray ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    const Triangle3D tri{Vec3{-2.0f, -2.0f, 0.0f}, Vec3{2.0f, -2.0f, 0.0f}, Vec3{0.0f, 2.0f, 0.0f}};

    bench.run("compose_trs (0-matmul)", [&] {
        const Mat4 m = math::compose_trs(pos, rot_a, scl);
        ankerl::nanobench::doNotOptimizeAway(m);
    });

    bench.run("inverse_rigid", [&] {
        const Mat4 inv = math::inverse_rigid(rigid);
        ankerl::nanobench::doNotOptimizeAway(inv);
    });

    bench.run("quat rotate (15-mul Rodrigues)", [&] {
        const Vec3 out = math::rotate(rot_a, v);
        ankerl::nanobench::doNotOptimizeAway(out);
    });

    bench.run("quat nlerp", [&] {
        const Quat out = math::nlerp(rot_a, rot_b, 0.37f);
        ankerl::nanobench::doNotOptimizeAway(out);
    });

    bench.run("quat slerp", [&] {
        const Quat out = math::slerp(rot_a, rot_b, 0.37f);
        ankerl::nanobench::doNotOptimizeAway(out);
    });

    bench.run("intersect_ray_triangle", [&] {
        const auto hit = intersect_ray_triangle(ray, tri);
        ankerl::nanobench::doNotOptimizeAway(hit);
    });
}
