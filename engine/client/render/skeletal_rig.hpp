#pragma once

// Skeletal animation assets (glTF 2.0 via cgltf and 2D Rig2D JSON via core::json),
// skinning palette computation, analytic two-bone IK, and VisualRegistry socket dispatch.

#include <engine/client/visual_registry.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/anim.hpp>

#include <memory>
#include <span>
#include <vector>

namespace client {

using core::ByteSpan;
using core::Expected;
using core::f32;
using core::i32;
using core::Mat4;
using core::Opt;
using core::Quat;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::usize;
using core::Vec3;

struct SocketDef {
    Str name;
    StrID id{};
    u32 joint_index = 0u;
    anim::JointTransform local_offset{};
};

struct SkeletalAsset {
    Str name;
    anim::SkeletonDesc skeleton;
    std::vector<Mat4> inverse_bind_matrices;
    std::vector<anim::AnimClip> clips;
    std::vector<SocketDef> sockets;
    std::vector<Str> morph_target_names;
    bool is_rig_2d = false;

    [[nodiscard]] Opt<u32> FindJoint(StrView joint_name) const noexcept;
    [[nodiscard]] const anim::AnimClip* FindClip(StrView clip_name) const noexcept;
    [[nodiscard]] const SocketDef* FindSocket(StrView socket_name) const noexcept;
    [[nodiscard]] const SocketDef* FindSocket(StrID socket_id) const noexcept;
};

struct TwoBoneIkRequest {
    u32 root_joint = 0u;
    u32 mid_joint = 0u;
    u32 end_joint = 0u;
    Vec3 target_model{0.0f, 0.0f, 0.0f};
    Vec3 pole_model{0.0f, 0.0f, 1.0f};
    f32 weight = 1.0f;
};

// Loads a glTF 2.0 (.glb or embedded .gltf) skeleton, inverse bind matrices, clips,
// morph target names, and joint sockets from memory without touching the filesystem.
[[nodiscard]] Expected<SkeletalAsset, Str> LoadSkeletalGltfFromMemory(ByteSpan bytes,
                                                                      StrView debug_name = "memory.glb");

// Loads a 2D skeletal rig description from JSON text via core::json.
[[nodiscard]] Expected<SkeletalAsset, Str> LoadRig2DFromJson(StrView json_text);

// Computes skinning matrices: out_palette[i] = model_matrices[i] * inverse_bind_matrices[i].
void ComputeSkinningPalette(const SkeletalAsset& asset, std::span<const Mat4> model_matrices,
                            std::vector<Mat4>& out_palette);

// Evaluates a named or hashed socket transform from hierarchical model-space matrices.
[[nodiscard]] Opt<SocketTransform>
ComputeSocketTransform(const SkeletalAsset& asset, std::span<const Mat4> model_matrices, StrID socket_id) noexcept;
[[nodiscard]] Opt<SocketTransform>
ComputeSocketTransform(const SkeletalAsset& asset, std::span<const Mat4> model_matrices, StrView socket_name) noexcept;

// Analytic law-of-cosines two-bone IK solver for foot planting or limb aiming.
// Updates io_pose local rotations blended by request.weight and refreshes scratch_model.
bool SolveTwoBoneIk(const anim::SkeletonDesc& skeleton, const TwoBoneIkRequest& request, anim::PoseBuffer& io_pose,
                    std::vector<Mat4>& scratch_model);

// IVisualBackend implementation backed by loaded SkeletalAsset instances.
class SkeletalVisualBackend final : public IVisualBackend {
public:
    explicit SkeletalVisualBackend(VisualKind kind = VisualKind::Mesh3D, Str backend_id = "skeletal");

    bool RegisterAsset(StrID asset_id, SkeletalAsset asset);
    [[nodiscard]] const SkeletalAsset* FindAsset(StrID asset_id) const noexcept;

    [[nodiscard]] VisualKind Kind() const noexcept override { return m_kind; }
    [[nodiscard]] StrView BackendId() const noexcept override { return m_backend_id; }
    [[nodiscard]] Expected<void, VisualError> LoadAsset(StrID asset_id) override;
    [[nodiscard]] Expected<VisualClipSample, VisualError> SampleClip(StrID asset_id, StrID clip_id,
                                                                     f32 normalized_phase) const override;
    [[nodiscard]] Expected<SocketTransform, VisualError> SampleSocket(StrID asset_id, StrID socket_id,
                                                                      f32 normalized_phase) const override;

private:
    struct AssetEntry {
        StrID id{};
        SkeletalAsset asset;
    };

    VisualKind m_kind = VisualKind::Mesh3D;
    Str m_backend_id;
    std::vector<AssetEntry> m_assets;
    mutable anim::PoseBuffer m_scratch_pose;
    mutable std::vector<Mat4> m_scratch_model;
};

} // namespace client
