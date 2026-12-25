#include <engine/client/skeletal_rig.hpp>
#include <engine/core/json/json.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

namespace {

constexpr usize kVec3Floats = 3u;
constexpr usize kQuatFloats = 4u;
constexpr f32 kMinBoneLen = 1e-5f;
constexpr f32 kMinEps = 1e-6f;
constexpr usize kX = 0u;
constexpr usize kY = 1u;
constexpr usize kZ = 2u;
constexpr usize kW = 3u;
constexpr usize kColT = 3u;

[[nodiscard]] Vec3 ParseVec3(const core::json::Value* val, const Vec3& fb) noexcept {
    const auto* arr = val ? val->AsArray() : nullptr;
    if (!arr || arr->size() < kVec3Floats) return fb;
    return Vec3{static_cast<f32>((*arr)[kX].AsF64().value_or(fb.x)),
                static_cast<f32>((*arr)[kY].AsF64().value_or(fb.y)),
                static_cast<f32>((*arr)[kZ].AsF64().value_or(fb.z))};
}

[[nodiscard]] Quat ParseQuat(const core::json::Value* rot_val, const core::json::Value* deg_val) noexcept {
    if (const auto* arr = rot_val ? rot_val->AsArray() : nullptr; arr && arr->size() >= kQuatFloats) {
        return math::Normalize(Quat{
            static_cast<f32>((*arr)[kW].AsF64().value_or(1.0)), static_cast<f32>((*arr)[kX].AsF64().value_or(0.0)),
            static_cast<f32>((*arr)[kY].AsF64().value_or(0.0)), static_cast<f32>((*arr)[kZ].AsF64().value_or(0.0))});
    }
    if (deg_val)
        return math::QuatFromAxisAngle(Vec3{0.0f, 0.0f, 1.0f},
                                       math::DegToRad(static_cast<f32>(deg_val->AsF64().value_or(0.0))));
    return Quat{1.0f, 0.0f, 0.0f, 0.0f};
}

void FinalizeRestAndSockets(SkeletalAsset& asset) {
    std::vector<Mat4> rest_model;
    anim::PoseBuffer pose{asset.skeleton.rest_pose};
    anim::ComputeModelMatrices(asset.skeleton, pose, rest_model);
    asset.inverse_bind_matrices.resize(rest_model.size(), Mat4{1.0f});
    for (usize i = 0u; i < rest_model.size(); ++i) {
        asset.inverse_bind_matrices[i] = math::Inverse(rest_model[i]);
        asset.sockets.push_back(
            SocketDef{asset.skeleton.joint_names[i], StrID{asset.skeleton.joint_names[i]}, static_cast<u32>(i), {}});
    }
}

void ParseRig2DTrack(const core::json::Value& tv, SkeletalAsset& asset, anim::AnimClip& clip) {
    const auto* bname = tv.find("bone");
    const auto* tval = tv.find("times") ? tv.find("times")->AsArray() : nullptr;
    const auto jidx = (bname && bname->AsString()) ? asset.FindJoint(*bname->AsString()) : Opt<u32>{};
    if (!jidx || !tval || tval->empty()) return;
    anim::KeyframeTrack tr{*jidx, {}, {}};
    const auto* degs = tv.find("rot_deg") ? tv.find("rot_deg")->AsArray() : nullptr;
    const auto* poss = tv.find("pos") ? tv.find("pos")->AsArray() : nullptr;
    const anim::JointTransform& rest = asset.skeleton.rest_pose[*jidx];
    for (usize i = 0u; i < tval->size(); ++i) {
        const auto kt = static_cast<f32>((*tval)[i].AsF64().value_or(0.0));
        tr.times.push_back(kt);
        clip.duration = std::max(clip.duration, kt);
        anim::JointTransform jt = rest;
        if (degs && i < degs->size()) jt.rotation = ParseQuat(nullptr, &(*degs)[i]);
        if (poss && i < poss->size()) jt.translation = ParseVec3(&(*poss)[i], rest.translation);
        tr.values.push_back(jt);
    }
    clip.tracks.push_back(std::move(tr));
}

void LoadRig2DClips(const core::json::Value& root, SkeletalAsset& asset) {
    const auto* cval_arr = root.find("clips") ? root.find("clips")->AsArray() : nullptr;
    if (!cval_arr) return;
    for (const auto& cval : *cval_arr) {
        anim::AnimClip clip{};
        if (const auto* n = cval.find("name"); n && n->AsString()) clip.name = Str{*n->AsString()};
        if (const auto* d = cval.find("duration"); d && d->AsF64()) clip.duration = static_cast<f32>(*d->AsF64());
        if (const auto* tracks = cval.find("tracks") ? cval.find("tracks")->AsArray() : nullptr) {
            for (const auto& tv : *tracks) ParseRig2DTrack(tv, asset, clip);
        }
        asset.clips.push_back(std::move(clip));
    }
}

[[nodiscard]] Str ReadStringOr(const core::json::Value& obj, StrView key, StrView fallback) {
    const auto* val = obj.find(key);
    return (val && val->AsString()) ? Str{*val->AsString()} : Str{fallback};
}

[[nodiscard]] const core::json::Value::Array* FindArray(const core::json::Value& obj, StrView key) noexcept {
    const auto* val = obj.find(key);
    return val ? val->AsArray() : nullptr;
}

void ParseRig2DSockets(const core::json::Value& root, SkeletalAsset& asset) {
    const auto* socks = FindArray(root, "sockets");
    if (!socks) return;
    for (const auto& sv : *socks) {
        const auto sname = ReadStringOr(sv, "name", "");
        const auto bname = ReadStringOr(sv, "bone", "");
        if (sname.empty() || bname.empty()) continue;
        if (const auto jidx = asset.FindJoint(bname)) {
            SocketDef def{sname, StrID{sname}, *jidx, {}};
            def.local_offset.translation = ParseVec3(sv.find("offset"), Vec3{0.0f});
            asset.sockets.push_back(std::move(def));
        }
    }
}

[[nodiscard]] Quat WorldToLocalDelta(const anim::SkeletonDesc& skel, const std::vector<Mat4>& model, u32 joint,
                                     const Quat& world_delta) noexcept {
    const i32 parent = skel.parent_indices[joint];
    if (parent < 0) return math::Normalize(world_delta);
    const Quat pq = math::Normalize(glm::quat_cast(math::ToMat3(math::Inverse(model[static_cast<usize>(parent)]))));
    return math::Normalize(pq * world_delta * math::Conjugate(pq));
}

} // namespace

Opt<u32> SkeletalAsset::FindJoint(StrView joint_name) const noexcept {
    for (usize i = 0u; i < skeleton.joint_names.size(); ++i)
        if (skeleton.joint_names[i] == joint_name) return static_cast<u32>(i);
    return std::nullopt;
}

const anim::AnimClip* SkeletalAsset::FindClip(StrView clip_name) const noexcept {
    for (const auto& c : clips)
        if (c.name == clip_name) return &c;
    return nullptr;
}

const SocketDef* SkeletalAsset::FindSocket(StrView socket_name) const noexcept {
    for (const auto& s : sockets)
        if (s.name == socket_name) return &s;
    return nullptr;
}

const SocketDef* SkeletalAsset::FindSocket(StrID socket_id) const noexcept {
    for (const auto& s : sockets)
        if (s.id == socket_id) return &s;
    return nullptr;
}

Expected<SkeletalAsset, Str> LoadRig2DFromJson(StrView json_text) {
    const auto parsed = core::json::ParseText(json_text);
    if (!parsed) return std::unexpected(parsed.error());
    const auto* bones = FindArray(*parsed, "bones");
    if (!parsed->IsObject() || !bones || bones->empty())
        return std::unexpected(Str{"Rig2D JSON missing non-empty bones array"});
    SkeletalAsset asset{};
    asset.is_rig_2d = true;
    asset.name = ReadStringOr(*parsed, "name", "");
    for (const auto& bv : *bones) {
        asset.skeleton.joint_names.push_back(ReadStringOr(bv, "name", "bone"));
        const auto* pval = bv.find("parent");
        asset.skeleton.parent_indices.push_back(static_cast<i32>(pval ? pval->AsI64().value_or(-1) : -1));
        asset.skeleton.rest_pose.push_back(anim::JointTransform{ParseVec3(bv.find("pos"), Vec3{0.0f}),
                                                                ParseQuat(bv.find("rot"), bv.find("rot_deg")),
                                                                ParseVec3(bv.find("scale"), Vec3{1.0f})});
    }
    FinalizeRestAndSockets(asset);
    ParseRig2DSockets(*parsed, asset);
    LoadRig2DClips(*parsed, asset);
    return asset;
}

void ComputeSkinningPalette(const SkeletalAsset& asset, std::span<const Mat4> model_matrices,
                            std::vector<Mat4>& out_palette) {
    const usize n = std::min(model_matrices.size(), asset.inverse_bind_matrices.size());
    out_palette.resize(n);
    for (usize i = 0u; i < n; ++i) out_palette[i] = model_matrices[i] * asset.inverse_bind_matrices[i];
}

Opt<SocketTransform> ComputeSocketTransform(const SkeletalAsset& asset, std::span<const Mat4> model_matrices,
                                            StrID socket_id) noexcept {
    const SocketDef* sock = asset.FindSocket(socket_id);
    if (!sock || sock->joint_index >= model_matrices.size()) return std::nullopt;
    const Mat4 m =
        model_matrices[sock->joint_index] *
        math::ComposeTrs(sock->local_offset.translation, sock->local_offset.rotation, sock->local_offset.scale);
    return SocketTransform{
        Vec3{m[kColT]}, {}, Vec3{math::Length(Vec3{m[kX]}), math::Length(Vec3{m[kY]}), math::Length(Vec3{m[kZ]})}, m};
}

Opt<SocketTransform> ComputeSocketTransform(const SkeletalAsset& asset, std::span<const Mat4> model_matrices,
                                            StrView socket_name) noexcept {
    return ComputeSocketTransform(asset, model_matrices, StrID{socket_name});
}

bool SolveTwoBoneIk(const anim::SkeletonDesc& skeleton, const TwoBoneIkRequest& request, anim::PoseBuffer& io_pose,
                    std::vector<Mat4>& scratch_model) {
    const usize count = skeleton.parent_indices.size();
    const f32 w = std::clamp(request.weight, 0.0f, 1.0f);
    if (request.root_joint >= count || request.mid_joint >= count || request.end_joint >= count ||
        io_pose.local_transforms.size() < count || w <= kMinEps)
        return false;
    anim::ComputeModelMatrices(skeleton, io_pose, scratch_model);
    const Vec3 a{scratch_model[request.root_joint][kColT]};
    const Vec3 b{scratch_model[request.mid_joint][kColT]};
    const Vec3 c{scratch_model[request.end_joint][kColT]};
    const f32 l1 = math::Length(b - a);
    const f32 l2 = math::Length(c - b);
    if (l1 <= kMinBoneLen || l2 <= kMinBoneLen) return false;
    const Vec3 at = request.target_model - a;
    const f32 dist = std::clamp(math::Length(at), std::fabs(l1 - l2) + kMinBoneLen, (l1 + l2) - kMinBoneLen);
    const Vec3 dir = math::SafeNormalize(at, Vec3{0.0f, -1.0f, 0.0f});
    const Vec3 axis = math::SafeNormalize(math::Cross(dir, request.pole_model - a),
                                          math::SafeNormalize(math::Cross(b - a, c - b), Vec3{0.0f, 0.0f, 1.0f}));
    const f32 cos_a = std::clamp((l1 * l1 + dist * dist - l2 * l2) / (2.0f * l1 * dist), -1.0f, 1.0f);
    const Vec3 desired_b = a + dir * (cos_a * l1) +
                           math::SafeNormalize(math::Cross(axis, dir), Vec3{1.0f, 0.0f, 0.0f}) *
                               (std::sqrt(std::max(0.0f, 1.0f - cos_a * cos_a)) * l1);
    const Quat r_loc =
        WorldToLocalDelta(skeleton, scratch_model, request.root_joint, math::ShortestArc(b - a, desired_b - a));
    io_pose.local_transforms[request.root_joint].rotation =
        math::Slerp(io_pose.local_transforms[request.root_joint].rotation,
                    math::Normalize(r_loc * io_pose.local_transforms[request.root_joint].rotation), w);
    anim::ComputeModelMatrices(skeleton, io_pose, scratch_model);
    const Quat m_loc = WorldToLocalDelta(
        skeleton, scratch_model, request.mid_joint,
        math::ShortestArc(Vec3{scratch_model[request.end_joint][kColT]} - Vec3{scratch_model[request.mid_joint][kColT]},
                          (a + dir * dist) - Vec3{scratch_model[request.mid_joint][kColT]}));
    io_pose.local_transforms[request.mid_joint].rotation =
        math::Slerp(io_pose.local_transforms[request.mid_joint].rotation,
                    math::Normalize(m_loc * io_pose.local_transforms[request.mid_joint].rotation), w);
    anim::ComputeModelMatrices(skeleton, io_pose, scratch_model);
    return true;
}

SkeletalVisualBackend::SkeletalVisualBackend(VisualKind kind, Str backend_id)
    : m_kind(kind), m_backend_id(std::move(backend_id)) {}

bool SkeletalVisualBackend::RegisterAsset(StrID asset_id, SkeletalAsset asset) {
    if (!asset_id) return false;
    for (auto& e : m_assets)
        if (e.id == asset_id) {
            e.asset = std::move(asset);
            return true;
        }
    m_assets.push_back(AssetEntry{asset_id, std::move(asset)});
    return true;
}

const SkeletalAsset* SkeletalVisualBackend::FindAsset(StrID asset_id) const noexcept {
    for (const auto& e : m_assets)
        if (e.id == asset_id) return &e.asset;
    return nullptr;
}

Expected<void, VisualError> SkeletalVisualBackend::LoadAsset(StrID asset_id) {
    return FindAsset(asset_id) ? Expected<void, VisualError>{} : std::unexpected(VisualError::AssetNotFound);
}

Expected<VisualClipSample, VisualError> SkeletalVisualBackend::SampleClip(StrID asset_id, StrID clip_id,
                                                                          f32 normalized_phase) const {
    const SkeletalAsset* asset = FindAsset(asset_id);
    if (!asset) return std::unexpected(VisualError::AssetNotFound);
    VisualClipSample sample{clip_id, NormalizePhase(normalized_phase), 0u, 1u};
    for (const auto& clip : asset->clips) {
        if (StrID{clip.name} == clip_id && !clip.tracks.empty()) {
            sample.frame_count = static_cast<u32>(std::max<usize>(1u, clip.tracks[0].times.size()));
            sample.resolved_frame = SampleFrameIndex(sample.normalized_phase, sample.frame_count);
            break;
        }
    }
    return sample;
}

Expected<SocketTransform, VisualError> SkeletalVisualBackend::SampleSocket(StrID asset_id, StrID socket_id,
                                                                           f32 normalized_phase) const {
    const SkeletalAsset* asset = FindAsset(asset_id);
    if (!asset) return std::unexpected(VisualError::AssetNotFound);
    const f32 phase = NormalizePhase(normalized_phase);
    if (!asset->clips.empty())
        anim::SampleClip(asset->skeleton, asset->clips.front(), phase * asset->clips.front().duration, true,
                         m_scratch_pose);
    else
        m_scratch_pose.local_transforms = asset->skeleton.rest_pose;
    anim::ComputeModelMatrices(asset->skeleton, m_scratch_pose, m_scratch_model);
    if (const auto sock = ComputeSocketTransform(*asset, m_scratch_model, socket_id)) return *sock;
    return std::unexpected(VisualError::SocketNotFound);
}

} // namespace client
