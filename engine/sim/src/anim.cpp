#include <engine/sim/anim.hpp>

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#if defined(ENGINE_HAS_OZZ)
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#endif

namespace engine::anim {

namespace {

[[nodiscard]] JointTransform lerp_transform(const JointTransform& a, const JointTransform& b, f32 t) noexcept {
    JointTransform out{};
    out.translation = glm::mix(a.translation, b.translation, t);
    out.rotation = glm::normalize(glm::slerp(a.rotation, b.rotation, t));
    out.scale = glm::mix(a.scale, b.scale, t);
    return out;
}

[[nodiscard]] Mat4 trs_matrix(const JointTransform& xform) noexcept {
    const Mat4 t = glm::translate(Mat4(1.0f), xform.translation);
    const Mat4 r = glm::mat4_cast(glm::normalize(xform.rotation));
    const Mat4 s = glm::scale(Mat4(1.0f), xform.scale);
    return t * r * s;
}

} // namespace

cstr backend_name() noexcept {
#if defined(ENGINE_HAS_OZZ)
    return "ozz";
#else
    return "builtin";
#endif
}

void sample_clip(const SkeletonDesc& skeleton, const AnimClip& clip, f32 time_sec, bool looping, PoseBuffer& out_pose) {
    out_pose.local_transforms = skeleton.rest_pose;
    const usize joint_count = skeleton.parent_indices.size();
    if (out_pose.local_transforms.size() < joint_count) {
        out_pose.local_transforms.resize(joint_count);
    }
    if (clip.tracks.empty()) return;

    f32 t = time_sec;
    if (clip.duration > 0.0f) {
        if (looping) {
            t = std::fmod(t, clip.duration);
            if (t < 0.0f) t += clip.duration;
        } else {
            t = std::clamp(t, 0.0f, clip.duration);
        }
    }

    for (const KeyframeTrack& track : clip.tracks) {
        if (track.joint_index >= joint_count || track.times.empty() || track.times.size() != track.values.size()) {
            continue;
        }
        if (track.times.size() == 1u || t <= track.times.front()) {
            out_pose.local_transforms[track.joint_index] = track.values.front();
            continue;
        }
        if (t >= track.times.back()) {
            out_pose.local_transforms[track.joint_index] = track.values.back();
            continue;
        }
        auto it = std::upper_bound(track.times.begin(), track.times.end(), t);
        const usize i1 = static_cast<usize>(std::distance(track.times.begin(), it));
        const usize i0 = i1 - 1u;
        const f32 span = track.times[i1] - track.times[i0];
        const f32 alpha = span > 1e-6f ? std::clamp((t - track.times[i0]) / span, 0.0f, 1.0f) : 0.0f;
        out_pose.local_transforms[track.joint_index] = lerp_transform(track.values[i0], track.values[i1], alpha);
    }
}

void blend_poses(const PoseBuffer& a, const PoseBuffer& b, f32 alpha, PoseBuffer& out_pose) {
    const usize n = std::min(a.local_transforms.size(), b.local_transforms.size());
    const f32 w = std::clamp(alpha, 0.0f, 1.0f);
    out_pose.local_transforms.resize(n);
    for (usize i = 0; i < n; ++i) {
        out_pose.local_transforms[i] = lerp_transform(a.local_transforms[i], b.local_transforms[i], w);
    }
}

void compute_model_matrices(const SkeletonDesc& skeleton, const PoseBuffer& local_pose,
                            std::vector<Mat4>& out_model_matrices) {
    const usize n = std::min(skeleton.parent_indices.size(), local_pose.local_transforms.size());
    out_model_matrices.resize(n, Mat4(1.0f));
    for (usize i = 0; i < n; ++i) {
        const Mat4 local = trs_matrix(local_pose.local_transforms[i]);
        const i32 parent = skeleton.parent_indices[i];
        if (parent >= 0 && static_cast<usize>(parent) < i) {
            out_model_matrices[i] = out_model_matrices[static_cast<usize>(parent)] * local;
        } else {
            out_model_matrices[i] = local;
        }
    }
}

} // namespace engine::anim
