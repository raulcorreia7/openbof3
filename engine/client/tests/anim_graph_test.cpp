#include <engine/client/anim_graph.hpp>

#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;
using namespace core;

anim::SkeletonDesc MakeSingleJointSkeleton() {
    anim::SkeletonDesc skel{};
    skel.joint_names = {"root"};
    skel.parent_indices = {-1};
    skel.rest_pose = {anim::JointTransform{}};
    return skel;
}

anim::AnimClip MakeConstantClip(Str name, f32 duration, f32 x_pos) {
    anim::AnimClip clip{};
    clip.name = std::move(name);
    clip.duration = duration;
    anim::KeyframeTrack tr{};
    tr.joint_index = 0u;
    tr.times = {0.0f, duration};
    tr.values = {
        anim::JointTransform{Vec3{x_pos, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
        anim::JointTransform{Vec3{x_pos, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
    };
    clip.tracks.push_back(std::move(tr));
    return clip;
}

TEST_CASE("anim_graph: cross-fade blending and normalized-phase notifies") {
    const auto skel = MakeSingleJointSkeleton();
    const auto idle_clip = MakeConstantClip("idle", 1.0f, 0.0f);
    const auto run_clip = MakeConstantClip("run", 1.0f, 10.0f);

    AnimGraph graph;
    AnimState idle{};
    idle.id = StrID{"idle"};
    idle.clip = &idle_clip;
    idle.notifies = {{StrID{"step"}, 0.5f}};
    graph.AddState(idle);

    AnimState run{};
    run.id = StrID{"run"};
    run.clip = &run_clip;
    run.notifies = {{StrID{"footfall"}, 0.9f}};
    graph.AddState(run);

    graph.AddTransition({StrID{"idle"}, StrID{"run"}, 0.4f, StrID{"sprint"}, 0.0f});
    REQUIRE(graph.SetInitialState(StrID{"idle"}));
    graph.Prepare(skel);

    anim::PoseBuffer pose;
    std::vector<AnimNotifyEvent> notifies;

    graph.Update(skel, 0.4f, pose, notifies);
    CHECK(notifies.empty());
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(0.0f));

    graph.Update(skel, 0.2f, pose, notifies);
    REQUIRE(notifies.size() == 1u);
    CHECK(notifies[0].notify_id == StrID{"step"});

    graph.SetParam(StrID{"sprint"}, 1.0f);
    graph.Update(skel, 0.2f, pose, notifies);
    CHECK(graph.CurrentState() == StrID{"run"});
    CHECK(graph.IsTransitioning());
    CHECK(graph.BlendAlpha() == doctest::Approx(0.5f));
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(5.0f));

    graph.Update(skel, 0.25f, pose, notifies);
    CHECK(!graph.IsTransitioning());
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(10.0f));

    // Loop wrap notify test: advancing from 0.45 -> 0.15 wraps past 0.9.
    graph.Update(skel, 0.7f, pose, notifies);
    REQUIRE(notifies.size() == 1u);
    CHECK(notifies[0].notify_id == StrID{"footfall"});
}

TEST_CASE("anim_graph: 1D blend space interpolates between bracketing clips") {
    const auto skel = MakeSingleJointSkeleton();
    const auto c_idle = MakeConstantClip("idle", 1.0f, 0.0f);
    const auto c_walk = MakeConstantClip("walk", 1.0f, 4.0f);
    const auto c_run = MakeConstantClip("run", 1.0f, 12.0f);

    AnimGraph graph;
    AnimState loco{};
    loco.id = StrID{"locomotion"};
    loco.kind = AnimNodeKind::BlendSpace1D;
    loco.param_x = StrID{"speed"};
    loco.samples_1d = {{0.0f, &c_idle}, {1.0f, &c_walk}, {2.0f, &c_run}};
    graph.AddState(loco);
    REQUIRE(graph.SetInitialState(StrID{"locomotion"}));
    graph.Prepare(skel);

    anim::PoseBuffer pose;
    std::vector<AnimNotifyEvent> notifies;

    graph.SetParam(StrID{"speed"}, 0.5f);
    graph.Update(skel, 0.1f, pose, notifies);
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(2.0f));

    graph.SetParam(StrID{"speed"}, 1.5f);
    graph.Update(skel, 0.1f, pose, notifies);
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(8.0f));
}

TEST_CASE("anim_graph: 2D blend space computes smooth IDW pose") {
    const auto skel = MakeSingleJointSkeleton();
    const auto c_n = MakeConstantClip("n", 1.0f, 1.0f);
    const auto c_s = MakeConstantClip("s", 1.0f, -1.0f);
    const auto c_e = MakeConstantClip("e", 1.0f, 10.0f);
    const auto c_w = MakeConstantClip("w", 1.0f, -10.0f);

    AnimGraph graph;
    AnimState bs{};
    bs.id = StrID{"move2d"};
    bs.kind = AnimNodeKind::BlendSpace2D;
    bs.param_x = StrID{"mx"};
    bs.param_y = StrID{"my"};
    bs.samples_2d = {
        {Vec2{0.0f, 1.0f}, &c_n},
        {Vec2{0.0f, -1.0f}, &c_s},
        {Vec2{1.0f, 0.0f}, &c_e},
        {Vec2{-1.0f, 0.0f}, &c_w},
    };
    graph.AddState(bs);
    REQUIRE(graph.SetInitialState(StrID{"move2d"}));
    graph.Prepare(skel);

    anim::PoseBuffer pose;
    std::vector<AnimNotifyEvent> notifies;

    // Exact sample match.
    graph.SetParam(StrID{"mx"}, 1.0f);
    graph.SetParam(StrID{"my"}, 0.0f);
    graph.Update(skel, 0.1f, pose, notifies);
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(10.0f));

    // Symmetric center blends to 0.
    graph.SetParam(StrID{"mx"}, 0.0f);
    graph.SetParam(StrID{"my"}, 0.0f);
    graph.Update(skel, 0.1f, pose, notifies);
    CHECK(pose.local_transforms[0].translation.x == doctest::Approx(0.0f).epsilon(1e-4f));
}

} // namespace
