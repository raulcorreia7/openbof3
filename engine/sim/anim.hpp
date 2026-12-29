#pragma once

// Caller-agnostic skeletal animation seam (anim).
// Backend implementation (ozz-animation when installed, or built-in deterministic TRS/SLERP) is hidden in anim.cpp.

#include <engine/core/math/matrix.hpp>
#include <engine/core/math/quaternion.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace sim::anim {

using core::cstr;
using core::f32;
using core::i32;
using core::Mat4;
using core::Quat;
using core::Str;
using core::u32;
using core::Vec3;

struct JointTransform {
    Vec3 translation{0.0f, 0.0f, 0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

struct SkeletonDesc {
    std::vector<Str> joint_names;
    std::vector<i32> parent_indices; // -1 for root joints
    std::vector<JointTransform> rest_pose;
};

struct KeyframeTrack {
    u32 joint_index = 0;
    std::vector<f32> times;
    std::vector<JointTransform> values;
};

struct AnimClip {
    Str name;
    f32 duration = 0.0f;
    std::vector<KeyframeTrack> tracks;
};

struct PoseBuffer {
    std::vector<JointTransform> local_transforms;
};

[[nodiscard]] cstr BackendName() noexcept;

// Samples an animation clip at normalized or absolute time `time_sec` into `out_pose`.
void SampleClip(const SkeletonDesc& skeleton, const AnimClip& clip, f32 time_sec, bool looping, PoseBuffer& out_pose);

// Blends two local-space poses with weight `alpha` in [0, 1] (SLERP rotations, LERP translation/scale).
void BlendPoses(const PoseBuffer& a, const PoseBuffer& b, f32 alpha, PoseBuffer& out_pose);

// Computes hierarchical model-space 4x4 matrices from local-space joint transforms.
void ComputeModelMatrices(const SkeletonDesc& skeleton, const PoseBuffer& local_pose,
                          std::vector<Mat4>& out_model_matrices);

} // namespace sim::anim

namespace anim = sim::anim;
