#include <engine/client/facial_anim.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;
using namespace core;

TEST_CASE("facial_anim: deterministic procedural blink and trigger peak") {
    FacialConfig cfg{};
    cfg.blink_duration = 0.2f;
    cfg.rng_seed = 42u;
    FacialRig rig_a{cfg};
    FacialRig rig_b{cfg};

    for (int i = 0; i < 300; ++i) {
        rig_a.Update(1.0f / 60.0f);
        rig_b.Update(1.0f / 60.0f);
        CHECK(rig_a.State().blink_weight == doctest::Approx(rig_b.State().blink_weight));
    }

    rig_a.TriggerBlink();
    rig_a.Update(0.1f);
    CHECK(rig_a.State().blink_weight == doctest::Approx(1.0f).epsilon(0.05f));
    rig_a.Update(0.15f);
    CHECK(rig_a.State().blink_weight == doctest::Approx(0.0f));
}

TEST_CASE("facial_anim: syllable classification and RMS lip-sync envelope") {
    CHECK(FacialRig::ClassifySyllable(U'a') == Viseme::AA);
    CHECK(FacialRig::ClassifySyllable(U'E') == Viseme::EE);
    CHECK(FacialRig::ClassifySyllable(U'i') == Viseme::II);
    CHECK(FacialRig::ClassifySyllable(U'o') == Viseme::OO);
    CHECK(FacialRig::ClassifySyllable(U'u') == Viseme::UU);
    CHECK(FacialRig::ClassifySyllable(U'f') == Viseme::FV);
    CHECK(FacialRig::ClassifySyllable(U'm') == Viseme::MBP);

    FacialRig rig;
    rig.FeedDialogueSyllable(U'o', 0.2f);
    for (int i = 0; i < 10; ++i) rig.Update(0.016f);
    CHECK(rig.State().mouth_open > 0.5f);
    CHECK(rig.State().viseme == Viseme::OO);

    for (int i = 0; i < 60; ++i) rig.Update(0.016f);
    CHECK(rig.State().mouth_open < 0.05f);

    rig.FeedDialogueRms(0.9f, Viseme::AA);
    for (int i = 0; i < 15; ++i) rig.Update(0.016f);
    CHECK(rig.State().mouth_open > 0.7f);
    CHECK(rig.State().viseme == Viseme::AA);
}

TEST_CASE("facial_anim: gaze saccades stay bounded within [-1, 1]") {
    FacialRig rig;
    rig.SetLookTarget(Vec2{0.95f, -0.95f});
    for (int i = 0; i < 180; ++i) {
        rig.Update(1.0f / 60.0f);
        CHECK(rig.State().gaze_uv.x >= -1.0f);
        CHECK(rig.State().gaze_uv.x <= 1.0f);
        CHECK(rig.State().gaze_uv.y >= -1.0f);
        CHECK(rig.State().gaze_uv.y <= 1.0f);
    }
}

TEST_CASE("facial_anim: 2D portrait UV swap and 3D ARKit/VRM morph target solver") {
    PortraitUvMapping map{};
    FacialExpressionState state{};
    state.mood = FacialMood::Happy;
    state.blink_weight = 0.9f;
    state.mouth_open = 0.8f;
    state.viseme = Viseme::OO;
    state.gaze_uv = Vec2{-0.6f, 0.4f};

    const PortraitUvRect eye_closed = map.ResolveEyeUv(state);
    const PortraitUvRect mouth_oo = map.ResolveMouthUv(state);
    state.blink_weight = 0.0f;
    state.viseme = Viseme::Silence;
    state.mouth_open = 0.0f;
    const PortraitUvRect eye_open = map.ResolveEyeUv(state);
    CHECK(eye_closed.uv_min.x != doctest::Approx(eye_open.uv_min.x));
    CHECK(mouth_oo.uv_min.x >= 0.0f);
    CHECK(mouth_oo.uv_max.x <= 1.0f);

    state.blink_weight = 0.75f;
    state.mouth_open = 0.65f;
    state.viseme = Viseme::AA;
    const std::vector<Str> names{
        "eyeBlinkLeft", "blink", "jawOpen", "aa", "oh", "mouthSmileLeft", "happy", "lookLeft", "lookUp",
    };
    std::array<f32, 9> weights{};
    SolveMorphTargetWeights(state, names, weights);
    CHECK(weights[0] == doctest::Approx(0.75f));
    CHECK(weights[1] == doctest::Approx(0.75f));
    CHECK(weights[2] == doctest::Approx(0.65f));
    CHECK(weights[3] == doctest::Approx(0.65f));
    CHECK(weights[4] == doctest::Approx(0.0f));
    CHECK(weights[5] == doctest::Approx(1.0f));
    CHECK(weights[6] == doctest::Approx(1.0f));
    CHECK(weights[7] == doctest::Approx(0.6f));
    CHECK(weights[8] == doctest::Approx(0.4f));
}

} // namespace
