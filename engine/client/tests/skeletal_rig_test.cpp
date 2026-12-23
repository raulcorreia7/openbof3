#include <engine/client/skeletal_rig.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;
using namespace core;

void AppendU32(std::vector<byte>& dst, u32 v) {
    const auto* p = reinterpret_cast<const byte*>(&v);
    dst.insert(dst.end(), p, p + sizeof(v));
}

void AppendFloats(std::vector<byte>& dst, std::span<const f32> vals) {
    const auto* p = reinterpret_cast<const byte*>(vals.data());
    dst.insert(dst.end(), p, p + vals.size_bytes());
}

std::vector<byte> BuildMinimalGlb() {
    // Binary payload:
    //   [0..127]   2x Mat4 inverse bind matrices (128 bytes)
    //   [128..135] 2x keyframe times [0.0f, 1.0f] (8 bytes)
    //   [136..159] 2x Vec3 translations [(0,1,0), (2,1,0)] (24 bytes)
    std::vector<byte> bin;
    const Mat4 ibm0 = Mat4{1.0f};
    const Mat4 ibm1 = math::Translate(Vec3{0.0f, -1.0f, 0.0f});
    std::array<f32, 32> ibm_raw{};
    std::memcpy(ibm_raw.data(), &ibm0[0][0], sizeof(Mat4));
    std::memcpy(ibm_raw.data() + 16u, &ibm1[0][0], sizeof(Mat4));
    AppendFloats(bin, ibm_raw);
    const std::array<f32, 2> times{0.0f, 1.0f};
    AppendFloats(bin, times);
    const std::array<f32, 6> trans{0.0f, 1.0f, 0.0f, 2.0f, 1.0f, 0.0f};
    AppendFloats(bin, trans);
    while (bin.size() % 4u != 0u) bin.push_back(byte{0});

    const Str json =
        R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":160}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":128},)"
        R"({"buffer":0,"byteOffset":128,"byteLength":8},)"
        R"({"buffer":0,"byteOffset":136,"byteLength":24}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":2,"type":"MAT4"},)"
        R"({"bufferView":1,"componentType":5126,"count":2,"type":"SCALAR"},)"
        R"({"bufferView":2,"componentType":5126,"count":2,"type":"VEC3"}],)"
        R"("nodes":[{"name":"root","children":[1]},{"name":"hand","translation":[0,1,0]}],)"
        R"("skins":[{"name":"rig","joints":[0,1],"inverseBindMatrices":0}],)"
        R"("meshes":[{"name":"face","primitives":[],"extras":{"targetNames":["eyeBlinkLeft","jawOpen"]}}],)"
        R"("animations":[{"name":"wave","samplers":[{"input":1,"output":2,"interpolation":"LINEAR"}],)"
        R"("channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}]})";

    Str padded_json = json;
    while (padded_json.size() % 4u != 0u) padded_json.push_back(' ');

    std::vector<byte> glb;
    const u32 total_len = static_cast<u32>(12u + 8u + padded_json.size() + 8u + bin.size());
    AppendU32(glb, 0x46546C67u); // "glTF"
    AppendU32(glb, 2u);
    AppendU32(glb, total_len);
    AppendU32(glb, static_cast<u32>(padded_json.size()));
    AppendU32(glb, 0x4E4F534Au); // "JSON"
    const auto* jp = reinterpret_cast<const byte*>(padded_json.data());
    glb.insert(glb.end(), jp, jp + padded_json.size());
    AppendU32(glb, static_cast<u32>(bin.size()));
    AppendU32(glb, 0x004E4942u); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

TEST_CASE("skeletal_rig: glTF GLB loads skeleton, IBM, morph names, clip, and skinning palette") {
    const auto glb = BuildMinimalGlb();
    const auto loaded = LoadSkeletalGltfFromMemory(glb, "test.glb");
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? Str{} : loaded.error()));
    const SkeletalAsset& asset = *loaded;

    CHECK(asset.skeleton.joint_names.size() == 2u);
    CHECK(asset.skeleton.parent_indices[0] == -1);
    CHECK(asset.skeleton.parent_indices[1] == 0);
    CHECK(asset.inverse_bind_matrices.size() == 2u);
    REQUIRE(asset.morph_target_names.size() == 2u);
    CHECK(asset.morph_target_names[0] == "eyeBlinkLeft");
    CHECK(asset.morph_target_names[1] == "jawOpen");

    const auto* wave = asset.FindClip("wave");
    REQUIRE(wave != nullptr);
    CHECK(wave->duration == doctest::Approx(1.0f));

    anim::PoseBuffer pose;
    std::vector<Mat4> model;
    std::vector<Mat4> palette;

    anim::SampleClip(asset.skeleton, *wave, 0.0f, true, pose);
    anim::ComputeModelMatrices(asset.skeleton, pose, model);
    ComputeSkinningPalette(asset, model, palette);
    REQUIRE(palette.size() == 2u);
    // At t=0 hand is at (0,1,0) and IBM translates by (0,-1,0) => identity skin matrix.
    CHECK(palette[1][3][0] == doctest::Approx(0.0f));
    CHECK(palette[1][3][1] == doctest::Approx(0.0f));

    anim::SampleClip(asset.skeleton, *wave, 0.5f, true, pose);
    anim::ComputeModelMatrices(asset.skeleton, pose, model);
    ComputeSkinningPalette(asset, model, palette);
    CHECK(palette[1][3][0] == doctest::Approx(1.0f));
}

TEST_CASE("skeletal_rig: memory glTF loader rejects external buffer URIs") {
    const Str ext_gltf = R"({"asset":{"version":"2.0"},"buffers":[{"uri":"external.bin","byteLength":4}]})";
    const ByteSpan span{reinterpret_cast<const byte*>(ext_gltf.data()), ext_gltf.size()};
    const auto res = LoadSkeletalGltfFromMemory(span, "ext.gltf");
    CHECK(!res.has_value());
}

TEST_CASE("skeletal_rig: Rig2D JSON loader and VisualRegistry socket integration") {
    const Str json = R"({
        "name": "hero_2d",
        "bones": [
            { "name": "root", "parent": -1, "pos": [0, 0, 0] },
            { "name": "arm", "parent": 0, "pos": [1, 0, 0], "rot_deg": 0 }
        ],
        "sockets": [
            { "name": "weapon", "bone": "arm", "offset": [2, 0, 0] }
        ],
        "clips": [
            {
                "name": "swing",
                "duration": 1.0,
                "tracks": [{ "bone": "arm", "times": [0.0, 1.0], "rot_deg": [0, 90] }]
            }
        ]
    })";
    const auto loaded = LoadRig2DFromJson(json);
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? Str{} : loaded.error()));
    CHECK(loaded->is_rig_2d);
    CHECK(loaded->FindSocket("weapon") != nullptr);

    auto backend = std::make_shared<SkeletalVisualBackend>(VisualKind::Rig2D, "rig2d_test");
    const StrID asset_id{"hero"};
    REQUIRE(backend->RegisterAsset(asset_id, *loaded));

    VisualRegistry registry;
    REQUIRE(registry.RegisterBackend(backend, 10));
    REQUIRE(registry.ResolveAsset(asset_id).has_value());

    const auto s0 = registry.SampleSocket(asset_id, StrID{"weapon"}, 0.0f);
    REQUIRE(s0.has_value());
    CHECK(s0->position.x == doctest::Approx(3.0f));
    CHECK(s0->position.y == doctest::Approx(0.0f));

    const auto s1 = registry.SampleSocket(asset_id, StrID{"weapon"}, 0.999f);
    REQUIRE(s1.has_value());
    CHECK(s1->position.x == doctest::Approx(1.0f).epsilon(0.05f));
    CHECK(s1->position.y == doctest::Approx(2.0f).epsilon(0.05f));
}

TEST_CASE("skeletal_rig: analytic two-bone IK reaches target and preserves bone lengths") {
    anim::SkeletonDesc skel{};
    skel.joint_names = {"shoulder", "elbow", "hand"};
    skel.parent_indices = {-1, 0, 1};
    skel.rest_pose = {
        anim::JointTransform{Vec3{0.0f, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
        anim::JointTransform{Vec3{2.0f, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
        anim::JointTransform{Vec3{2.0f, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}},
    };

    anim::PoseBuffer pose{skel.rest_pose};
    std::vector<Mat4> model;
    TwoBoneIkRequest req{};
    req.root_joint = 0u;
    req.mid_joint = 1u;
    req.end_joint = 2u;
    req.target_model = Vec3{2.0f, 2.0f, 0.0f};
    req.pole_model = Vec3{0.0f, 0.0f, 1.0f};
    req.weight = 1.0f;

    REQUIRE(SolveTwoBoneIk(skel, req, pose, model));
    const Vec3 p0{model[0][3]};
    const Vec3 p1{model[1][3]};
    const Vec3 p2{model[2][3]};
    CHECK(math::Length(p1 - p0) == doctest::Approx(2.0f).epsilon(1e-3f));
    CHECK(math::Length(p2 - p1) == doctest::Approx(2.0f).epsilon(1e-3f));
    CHECK(math::Distance(p2, req.target_model) < 0.05f);
}

} // namespace
