#include <engine/base/strings.hpp>
#include <engine/sim/anim.hpp>
#include <engine/sim/nav.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace core;

TEST_CASE("nav_anim_test: configured navigation backend builds a mesh and finds a path") {
    nav::NavMesh nav;
#ifdef ENGINE_HAS_RECAST
    CHECK(core::StrView(nav::NavMesh::backend_name()) == "recast+detour");
#else
    CHECK(core::StrView(nav::NavMesh::backend_name()) == "fallback");
#endif
    CHECK_FALSE(nav.valid());
    CHECK_FALSE(nav.find_path({}, {}).found);

    // 20m x 20m flat walkable floor quad (CCW upward facing normal +Y)
    const std::array<Vec3, 4> verts = {{
        {-10.0f, 0.0f, -10.0f},
        {-10.0f, 0.0f, 10.0f},
        {10.0f, 0.0f, 10.0f},
        {10.0f, 0.0f, -10.0f},
    }};
    const std::array<u32, 6> indices = {0, 1, 2, 0, 2, 3};

    REQUIRE(nav.build_from_triangles(verts, indices));
    REQUIRE(nav.valid());

    const auto nearest = nav.find_nearest_point({0.0f, 1.0f, 0.0f});
    REQUIRE(nearest.has_value());
    CHECK(std::abs(nearest->y) < 0.5f);

    const auto path = nav.find_path({-6.0f, 0.0f, -6.0f}, {6.0f, 0.0f, 6.0f});
    REQUIRE(path.found);
    REQUIRE(path.waypoints.size() >= 2u);
    CHECK(path.waypoints.front().x < -5.0f);
    CHECK(path.waypoints.back().x > 5.0f);
}

TEST_CASE("nav_anim_test: skeletal_animation_sample_blend_and_hierarchy") {
    anim::SkeletonDesc skel;
    skel.joint_names = {"root", "child"};
    skel.parent_indices = {-1, 0};
    skel.rest_pose = {
        {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
    };

    anim::AnimClip clip;
    clip.name = "walk";
    clip.duration = 1.0f;
    anim::KeyframeTrack root_track{};
    root_track.joint_index = 0;
    root_track.times = {0.0f, 1.0f};
    root_track.values = {
        {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
        {{4.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
    };
    clip.tracks.push_back(std::move(root_track));

    anim::PoseBuffer pose_mid{};
    anim::sample_clip(skel, clip, 0.5f, true, pose_mid);
    REQUIRE(pose_mid.local_transforms.size() == 2u);
    CHECK(std::abs(pose_mid.local_transforms[0].translation.x - 2.0f) < 1e-4f);

    anim::PoseBuffer pose_end{};
    anim::sample_clip(skel, clip, 1.0f, false, pose_end);
    anim::PoseBuffer blended{};
    anim::blend_poses(pose_mid, pose_end, 0.5f, blended);
    CHECK(std::abs(blended.local_transforms[0].translation.x - 3.0f) < 1e-4f);

    std::vector<Mat4> mats;
    anim::compute_model_matrices(skel, blended, mats);
    REQUIRE(mats.size() == 2u);
    // Child inherits root X=3.0 plus its own Y=1.0
    CHECK(std::abs(mats[1][3][0] - 3.0f) < 1e-4f);
    CHECK(std::abs(mats[1][3][1] - 1.0f) < 1e-4f);
}

#ifdef ENGINE_HAS_RECAST
TEST_CASE("nav_anim_test: find_path grows polygon and waypoint buffers beyond 256") {
    constexpr u32 kRows = 150u;
    constexpr f32 kBarLen = 6.0f;
    constexpr f32 kBarWidth = 2.0f;
    constexpr f32 kGap = 1.5f;
    constexpr f32 kPitch = kBarWidth + kGap;
    constexpr f32 kConnWidth = 2.0f;

    std::vector<Vec3> verts;
    std::vector<u32> indices;
    auto add_quad = [&](f32 x0, f32 x1, f32 z0, f32 z1) {
        const auto base = static_cast<u32>(verts.size());
        verts.emplace_back(x0, 0.0f, z0);
        verts.emplace_back(x0, 0.0f, z1);
        verts.emplace_back(x1, 0.0f, z1);
        verts.emplace_back(x1, 0.0f, z0);
        indices.push_back(base + 0u);
        indices.push_back(base + 1u);
        indices.push_back(base + 2u);
        indices.push_back(base + 0u);
        indices.push_back(base + 2u);
        indices.push_back(base + 3u);
    };

    for (u32 r = 0; r < kRows; ++r) {
        const f32 z0 = static_cast<f32>(r) * kPitch;
        const f32 z1 = z0 + kBarWidth;
        add_quad(0.0f, kBarLen, z0, z1);
        if (r + 1u < kRows) {
            const f32 next_z0 = static_cast<f32>(r + 1u) * kPitch;
            if ((r % 2u) == 0u) {
                add_quad(kBarLen - kConnWidth, kBarLen, z1, next_z0);
            } else {
                add_quad(0.0f, kConnWidth, z1, next_z0);
            }
        }
    }

    nav::NavMeshConfig cfg{};
    cfg.cell_size = 0.35f;
    cfg.cell_height = 0.2f;
    cfg.agent_radius = 0.25f;

    nav::NavMesh nav;
    REQUIRE(nav.build_from_triangles(verts, indices, cfg));
    REQUIRE(nav.valid());

    const Vec3 start{1.0f, 0.0f, 1.0f};
    const Vec3 goal{1.0f, 0.0f, static_cast<f32>(kRows - 1u) * kPitch + 1.0f};
    const auto path = nav.find_path(start, goal, {1.0f, 2.0f, 1.0f});
    REQUIRE(path.found);
    CHECK(path.waypoints.size() > 256u);
    const Vec3& last = path.waypoints.back();
    CHECK(std::abs(last.x - goal.x) < 1.5f);
    CHECK(std::abs(last.z - goal.z) < 1.5f);
}
#endif

} // namespace
