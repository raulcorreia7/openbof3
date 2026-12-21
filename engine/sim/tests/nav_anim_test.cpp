#include <engine/core/strings.hpp>
#include <engine/sim/anim.hpp>
#include <engine/sim/nav.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace engine::types;

TEST_CASE("nav_anim_test: configured navigation backend builds a mesh and finds a path") {
    engine::nav::NavMesh nav;
#ifdef ENGINE_HAS_RECAST
    CHECK(engine::core::StrView(engine::nav::NavMesh::backend_name()) == "recast+detour");
#else
    CHECK(engine::core::StrView(engine::nav::NavMesh::backend_name()) == "fallback");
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
    engine::anim::SkeletonDesc skel;
    skel.joint_names = {"root", "child"};
    skel.parent_indices = {-1, 0};
    skel.rest_pose = {
        {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
    };

    engine::anim::AnimClip clip;
    clip.name = "walk";
    clip.duration = 1.0f;
    engine::anim::KeyframeTrack root_track{};
    root_track.joint_index = 0;
    root_track.times = {0.0f, 1.0f};
    root_track.values = {
        {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
        {{4.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}},
    };
    clip.tracks.push_back(std::move(root_track));

    engine::anim::PoseBuffer pose_mid{};
    engine::anim::sample_clip(skel, clip, 0.5f, true, pose_mid);
    REQUIRE(pose_mid.local_transforms.size() == 2u);
    CHECK(std::abs(pose_mid.local_transforms[0].translation.x - 2.0f) < 1e-4f);

    engine::anim::PoseBuffer pose_end{};
    engine::anim::sample_clip(skel, clip, 1.0f, false, pose_end);
    engine::anim::PoseBuffer blended{};
    engine::anim::blend_poses(pose_mid, pose_end, 0.5f, blended);
    CHECK(std::abs(blended.local_transforms[0].translation.x - 3.0f) < 1e-4f);

    std::vector<Mat4> mats;
    engine::anim::compute_model_matrices(skel, blended, mats);
    REQUIRE(mats.size() == 2u);
    // Child inherits root X=3.0 plus its own Y=1.0
    CHECK(std::abs(mats[1][3][0] - 3.0f) < 1e-4f);
    CHECK(std::abs(mats[1][3][1] - 1.0f) < 1e-4f);
}

} // namespace
