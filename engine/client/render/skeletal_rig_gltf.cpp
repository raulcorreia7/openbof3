#include <engine/client/skeletal_rig.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cstring>
#include <utility>
#include <vector>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

namespace client {

namespace {

constexpr usize kMat4Floats = 16u;
constexpr usize kVec3Floats = 3u;
constexpr usize kQuatFloats = 4u;
constexpr f32 kMinBoneLen = 1e-5f;
constexpr usize kDataUriLen = 5u;
constexpr usize kX = 0u;
constexpr usize kY = 1u;
constexpr usize kZ = 2u;
constexpr usize kW = 3u;
constexpr usize kColT = 3u;

struct CgltfArena {
    ankerl::unordered_dense::map<void*, std::unique_ptr<byte[]>> blocks;

    static void* Alloc(void* user, cgltf_size size) {
        auto* self = static_cast<CgltfArena*>(user);
        auto block = std::make_unique<byte[]>(size == 0u ? 1u : size);
        void* raw = block.get();
        self->blocks.emplace(raw, std::move(block));
        return raw;
    }

    static void Free(void* user, void* ptr) {
        if (!ptr) return;
        static_cast<CgltfArena*>(user)->blocks.erase(ptr);
    }
};

struct CgltfDeleter {
    void operator()(cgltf_data* ptr) const noexcept {
        if (ptr) cgltf_free(ptr);
    }
};
using CgltfPtr = std::unique_ptr<cgltf_data, CgltfDeleter>;

struct KeyBracket {
    usize i0 = 0u;
    usize i1 = 0u;
    f32 alpha = 0.0f;
};

[[nodiscard]] bool IsEmbeddedUri(cstr uri) noexcept {
    return !uri || std::strncmp(uri, "data:", kDataUriLen) == 0;
}

[[nodiscard]] Mat4 ReadMat4(const std::array<cgltf_float, kMat4Floats>& raw) noexcept {
    Mat4 m{1.0f};
    std::memcpy(&m[0][0], raw.data(), sizeof(Mat4));
    return m;
}

[[nodiscard]] KeyBracket FindKeyBracket(const cgltf_accessor& in, f32 time) noexcept {
    if (in.count <= 1u) return {};
    cgltf_float t0 = 0.0f;
    cgltf_float t1 = 0.0f;
    for (usize i = 0u; i + 1u < in.count; ++i) {
        cgltf_accessor_read_float(&in, i, &t0, 1u);
        cgltf_accessor_read_float(&in, i + 1u, &t1, 1u);
        if (time <= t0) return {i, i, 0.0f};
        if (time <= t1) {
            const f32 span = t1 - t0;
            return {i, i + 1u, span > kMinBoneLen ? std::clamp((time - t0) / span, 0.0f, 1.0f) : 0.0f};
        }
    }
    return {in.count - 1u, in.count - 1u, 0.0f};
}

[[nodiscard]] anim::JointTransform ExtractNodeTransform(const cgltf_node& node) noexcept {
    anim::JointTransform t{};
    if (node.has_matrix) {
        std::array<cgltf_float, kMat4Floats> mat{};
        std::memcpy(mat.data(), node.matrix, sizeof(mat));
        const Mat4 m = ReadMat4(mat);
        t.translation = Vec3{m[kColT]};
        t.scale = Vec3{math::Length(Vec3{m[kX]}), math::Length(Vec3{m[kY]}), math::Length(Vec3{m[kZ]})};
        return t;
    }
    if (node.has_translation) t.translation = Vec3{node.translation[kX], node.translation[kY], node.translation[kZ]};
    if (node.has_rotation)
        t.rotation = math::Normalize(Quat{node.rotation[kW], node.rotation[kX], node.rotation[kY], node.rotation[kZ]});
    if (node.has_scale) t.scale = Vec3{node.scale[kX], node.scale[kY], node.scale[kZ]};
    return t;
}

[[nodiscard]] Vec3 SampleVec3(const cgltf_animation_sampler& s, f32 time, const Vec3& fb) noexcept {
    if (!s.input || !s.output || s.input->count == 0u || s.output->count != s.input->count) return fb;
    const auto br = FindKeyBracket(*s.input, time);
    std::array<cgltf_float, kVec3Floats> a{};
    std::array<cgltf_float, kVec3Floats> b{};
    cgltf_accessor_read_float(s.output, br.i0, a.data(), kVec3Floats);
    cgltf_accessor_read_float(s.output, br.i1, b.data(), kVec3Floats);
    return math::Lerp(Vec3{a[kX], a[kY], a[kZ]}, Vec3{b[kX], b[kY], b[kZ]}, br.alpha);
}

[[nodiscard]] Quat SampleQuat(const cgltf_animation_sampler& s, f32 time, const Quat& fb) noexcept {
    if (!s.input || !s.output || s.input->count == 0u || s.output->count != s.input->count) return fb;
    const auto br = FindKeyBracket(*s.input, time);
    std::array<cgltf_float, kQuatFloats> a{};
    std::array<cgltf_float, kQuatFloats> b{};
    cgltf_accessor_read_float(s.output, br.i0, a.data(), kQuatFloats);
    cgltf_accessor_read_float(s.output, br.i1, b.data(), kQuatFloats);
    return math::Slerp(Quat{a[kW], a[kX], a[kY], a[kZ]}, Quat{b[kW], b[kX], b[kY], b[kZ]}, br.alpha);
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

void LoadGltfJointTrack(const cgltf_animation& src, const cgltf_node* joint, u32 ji, const anim::JointTransform& rest,
                        anim::AnimClip& clip) {
    std::vector<f32> times;
    const cgltf_animation_sampler* ts = nullptr;
    const cgltf_animation_sampler* rs = nullptr;
    const cgltf_animation_sampler* ss = nullptr;
    for (usize ci = 0u; ci < src.channels_count; ++ci) {
        const auto& ch = src.channels[ci];
        if (ch.target_node != joint || !ch.sampler || !ch.sampler->input || !ch.sampler->output) continue;
        if (ch.target_path == cgltf_animation_path_type_translation)
            ts = ch.sampler;
        else if (ch.target_path == cgltf_animation_path_type_rotation)
            rs = ch.sampler;
        else if (ch.target_path == cgltf_animation_path_type_scale)
            ss = ch.sampler;
        for (usize ki = 0u; ki < ch.sampler->input->count; ++ki) {
            cgltf_float kt = 0.0f;
            cgltf_accessor_read_float(ch.sampler->input, ki, &kt, 1u);
            times.push_back(kt);
            clip.duration = std::max(clip.duration, kt);
        }
    }
    if (times.empty()) return;
    std::ranges::sort(times);
    times.erase(std::ranges::unique(times).begin(), times.end());
    anim::KeyframeTrack track{ji, {}, {}};
    track.values.reserve(times.size());
    for (const f32 kt : times) {
        anim::JointTransform jt = rest;
        if (ts) jt.translation = SampleVec3(*ts, kt, rest.translation);
        if (rs) jt.rotation = SampleQuat(*rs, kt, rest.rotation);
        if (ss) jt.scale = SampleVec3(*ss, kt, rest.scale);
        track.values.push_back(jt);
    }
    track.times = std::move(times);
    clip.tracks.push_back(std::move(track));
}

void PopulateGltfJoints(const cgltf_data& raw, std::vector<const cgltf_node*>& joints, SkeletalAsset& asset) {
    if (raw.skins_count > 0u)
        joints.assign(raw.skins[0].joints, raw.skins[0].joints + raw.skins[0].joints_count);
    else
        for (usize ni = 0u; ni < raw.nodes_count; ++ni) joints.push_back(&raw.nodes[ni]);
    const auto find_node = [&](const cgltf_node* target) -> i32 {
        for (usize i = 0u; i < joints.size(); ++i)
            if (joints[i] == target) return static_cast<i32>(i);
        return -1;
    };
    for (const cgltf_node* node : joints) {
        asset.skeleton.joint_names.emplace_back(node->name ? node->name : "joint");
        asset.skeleton.parent_indices.push_back(node->parent ? find_node(node->parent) : -1);
        asset.skeleton.rest_pose.push_back(ExtractNodeTransform(*node));
    }
    FinalizeRestAndSockets(asset);
    if (raw.skins_count > 0u && raw.skins[0].inverse_bind_matrices) {
        const auto* ibm = raw.skins[0].inverse_bind_matrices;
        for (usize i = 0u; i < std::min(ibm->count, joints.size()); ++i) {
            std::array<cgltf_float, kMat4Floats> mat{};
            if (cgltf_accessor_read_float(ibm, i, mat.data(), kMat4Floats))
                asset.inverse_bind_matrices[i] = ReadMat4(mat);
        }
    }
}

void PopulateGltfMorphsAndClips(const cgltf_data& raw, const std::vector<const cgltf_node*>& joints,
                                SkeletalAsset& asset) {
    for (usize mi = 0u; mi < raw.meshes_count; ++mi)
        for (usize ti = 0u; ti < raw.meshes[mi].target_names_count; ++ti)
            if (raw.meshes[mi].target_names[ti]) asset.morph_target_names.emplace_back(raw.meshes[mi].target_names[ti]);
    for (usize ai = 0u; ai < raw.animations_count; ++ai) {
        const auto& src = raw.animations[ai];
        anim::AnimClip clip{src.name ? Str{src.name} : Str{"clip"}, 0.0f, {}};
        for (usize ji = 0u; ji < joints.size(); ++ji)
            LoadGltfJointTrack(src, joints[ji], static_cast<u32>(ji), asset.skeleton.rest_pose[ji], clip);
        asset.clips.push_back(std::move(clip));
    }
}

} // namespace

Expected<SkeletalAsset, Str> LoadSkeletalGltfFromMemory(ByteSpan bytes, StrView debug_name) {
    if (bytes.empty()) return std::unexpected(Str{"empty glTF buffer"});
    CgltfArena arena{};
    cgltf_options opts{};
    opts.memory.alloc_func = &CgltfArena::Alloc;
    opts.memory.free_func = &CgltfArena::Free;
    opts.memory.user_data = &arena;
    cgltf_data* raw_ptr = nullptr;
    if (cgltf_parse(&opts, bytes.data(), bytes.size(), &raw_ptr) != cgltf_result_success || !raw_ptr)
        return std::unexpected(Str{"failed to parse glTF: "} + Str{debug_name});
    CgltfPtr raw{raw_ptr};
    for (usize bi = 0u; bi < raw->buffers_count; ++bi) {
        if (!IsEmbeddedUri(raw->buffers[bi].uri))
            return std::unexpected(Str{"external glTF buffer URI not permitted in memory loader"});
    }
    if (cgltf_load_buffers(&opts, raw.get(), nullptr) != cgltf_result_success)
        return std::unexpected(Str{"failed to decode embedded glTF buffers"});
    SkeletalAsset asset{};
    asset.name = Str{debug_name};
    std::vector<const cgltf_node*> joints;
    PopulateGltfJoints(*raw, joints, asset);
    PopulateGltfMorphsAndClips(*raw, joints, asset);
    return asset;
}

} // namespace client
