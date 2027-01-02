#include <engine/core/asset_store.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/vfs/mount.hpp>

#include "asset_store_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

// NOLINTBEGIN
#ifndef __clang_analyzer__
  #define CGLTF_IMPLEMENTATION
#endif
#include <cgltf.h>
// NOLINTEND

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace core {

namespace {

constexpr usize kTriangleVertices = 3u;
constexpr usize kVec2Components = 2u;
constexpr usize kVec3Components = 3u;
constexpr usize kVec4Components = 4u;
constexpr usize kAlphaComponentIndex = 3u;
constexpr usize kMaxGlbFileBytes = detail::kMaxModelAssetBytes;

[[nodiscard]] bool ValidateCgltfModelBuffers(cgltf_data& data, const SemanticVfs* vfs,
                                             const SemanticResolution* parent_res,
                                             std::vector<std::vector<byte>>& owned_buffers, SemanticError& err_out) {
    if (data.buffers_count > StaticMeshAsset::kMaxBuffers) {
        err_out = SemanticError::BudgetExceeded;
        return false;
    }
    usize total_bytes = 0u;
    owned_buffers.reserve(data.buffers_count);
    for (usize i = 0u; i < data.buffers_count; ++i) {
        cgltf_buffer& buf = data.buffers[i];
        if (buf.uri == nullptr) {
            if (data.bin == nullptr || buf.size > data.bin_size) {
                err_out = SemanticError::ValidationFailed;
                return false;
            }
            buf.data = const_cast<void*>(data.bin);
            continue;
        }
        const StrView uri{buf.uri};
        if (!IsSafeConfinedRelativeRef(uri) || vfs == nullptr || parent_res == nullptr) {
            err_out = SemanticError::CrossMountEscape;
            return false;
        }
        const usize remaining =
            detail::kMaxModelAssetBytes > total_bytes ? (detail::kMaxModelAssetBytes - total_bytes) : 0u;
        auto bytes = vfs->ReadConfinedSibling(*parent_res, uri, remaining);
        if (!bytes) {
            err_out = bytes.error() == SemanticError::NotFound ? SemanticError::CrossMountEscape : bytes.error();
            return false;
        }
        if (bytes->size() < buf.size) {
            err_out = SemanticError::ValidationFailed;
            return false;
        }
        total_bytes += bytes->size();
        owned_buffers.push_back(std::move(*bytes));
        buf.data = owned_buffers.back().data();
    }
    return true;
}

[[nodiscard]] bool ValidateCgltfModelImages(const cgltf_data& data, const SemanticVfs* vfs,
                                            const SemanticResolution* parent_res, std::vector<Str>& image_paths,
                                            SemanticError& err_out) {
    if (data.images_count > StaticMeshAsset::kMaxImages) {
        err_out = SemanticError::BudgetExceeded;
        return false;
    }
    for (usize i = 0u; i < data.images_count; ++i) {
        const cgltf_image& img = data.images[i];
        if (img.uri == nullptr) continue;
        const StrView uri{img.uri};
        if (!IsSafeConfinedRelativeRef(uri)) {
            err_out = SemanticError::CrossMountEscape;
            return false;
        }
        if (vfs != nullptr && parent_res != nullptr) {
            auto resolved = ResolveConfinedSiblingPath(parent_res->path, uri);
            if (!resolved || parent_res->owner == nullptr ||
                vfs->Generation(parent_res->mount_id) != parent_res->generation) {
                err_out = SemanticError::CrossMountEscape;
                return false;
            }
            const auto st = parent_res->owner->Stat(*resolved);
            if (!st || st->directory) {
                err_out = SemanticError::CrossMountEscape;
                return false;
            }
            image_paths.push_back(std::move(*resolved));
        } else {
            image_paths.emplace_back(uri);
        }
    }
    return true;
}

[[nodiscard]] const cgltf_accessor* FindPrimitiveAttribute(const cgltf_primitive& prim, cgltf_attribute_type type,
                                                           cgltf_int index = 0) noexcept {
    for (usize i = 0u; i < prim.attributes_count; ++i) {
        const cgltf_attribute& attr = prim.attributes[i];
        if (attr.type == type && attr.index == index) return attr.data;
    }
    return nullptr;
}

[[nodiscard]] bool ReadVertexAttributes(const cgltf_accessor* pos_acc, const cgltf_accessor* uv_acc,
                                        const cgltf_accessor* col_acc, const cgltf_accessor* nrm_acc, usize v_idx,
                                        StaticMeshVertex& out_v) noexcept {
    std::array<f32, kVec3Components> p{0.0f, 0.0f, 0.0f};
    if (cgltf_accessor_read_float(pos_acc, v_idx, p.data(), kVec3Components) == 0 || !std::isfinite(p[0]) ||
        !std::isfinite(p[1]) || !std::isfinite(p[2])) {
        return false;
    }
    out_v.position = Vec3{p[0], p[1], p[2]};

    if (uv_acc != nullptr) {
        std::array<f32, kVec2Components> uv{0.0f, 0.0f};
        if (cgltf_accessor_read_float(uv_acc, v_idx, uv.data(), kVec2Components) == 0 || !std::isfinite(uv[0]) ||
            !std::isfinite(uv[1])) {
            return false;
        }
        out_v.uv = Vec2{uv[0], uv[1]};
    }
    if (col_acc != nullptr) {
        std::array<f32, kVec4Components> c{1.0f, 1.0f, 1.0f, 1.0f};
        const usize comps = col_acc->type == cgltf_type_vec3 ? kVec3Components : kVec4Components;
        if (cgltf_accessor_read_float(col_acc, v_idx, c.data(), comps) == 0 || !std::isfinite(c[0]) ||
            !std::isfinite(c[1]) || !std::isfinite(c[2]) || !std::isfinite(c[kAlphaComponentIndex])) {
            return false;
        }
        out_v.color = Vec4{c[0], c[1], c[2], c[kAlphaComponentIndex]};
    }
    if (nrm_acc != nullptr) {
        std::array<f32, kVec3Components> n{0.0f, 1.0f, 0.0f};
        if (cgltf_accessor_read_float(nrm_acc, v_idx, n.data(), kVec3Components) == 0 || !std::isfinite(n[0]) ||
            !std::isfinite(n[1]) || !std::isfinite(n[2])) {
            return false;
        }
        out_v.normal = Vec3{n[0], n[1], n[2]};
    }
    return true;
}

[[nodiscard]] bool ReadSurfaceFrame(const cgltf_accessor* tangent, const cgltf_accessor* shade, usize index,
                                    StaticMeshVertex& vertex) {
    if (shade && (shade->type != cgltf_type_scalar || !cgltf_accessor_read_float(shade, index, &vertex.shade, 1) ||
                  !std::isfinite(vertex.shade) || vertex.shade < 0))
        return false;
    if (!tangent) return true;
    std::array<f32, kVec4Components> t{};
    if (tangent->type != cgltf_type_vec4 || !cgltf_accessor_read_float(tangent, index, t.data(), t.size()) ||
        !std::ranges::all_of(t, [](f32 v) { return std::isfinite(v); }) || std::abs(t.back()) != 1.0f)
        return false;
    vertex.tangent = {t[0], t[1], t[2], t[kAlphaComponentIndex]};
    return true;
}

[[nodiscard]] bool UnpackFinite(const cgltf_accessor& src, std::vector<f32>& dst, usize& remaining) {
    const auto count = CheckedMul(src.count, cgltf_num_components(src.type));
    if (!count || !*count || *count > remaining) return false;
    remaining -= *count;
    dst.resize(*count);
    return cgltf_accessor_unpack_floats(&src, dst.data(), dst.size()) == dst.size() &&
           std::ranges::all_of(dst, [](f32 v) { return std::isfinite(v); });
}

[[nodiscard]] bool ReadAnimationTrack(const cgltf_data& data, const cgltf_animation_channel& channel,
                                      AnimationTrack& track, usize& remaining) {
    if (!channel.target_node || !channel.sampler) return false;
    track.node = cgltf_node_index(&data, channel.target_node);
    const auto& sampler = *channel.sampler;
    switch (channel.target_path) {
    case cgltf_animation_path_type_translation:
        track.path = AnimationTrack::Path::Translation;
        break;
    case cgltf_animation_path_type_rotation:
        track.path = AnimationTrack::Path::Rotation;
        break;
    case cgltf_animation_path_type_scale:
        track.path = AnimationTrack::Path::Scale;
        break;
    case cgltf_animation_path_type_weights:
        track.path = AnimationTrack::Path::Weights;
        break;
    default:
        return false;
    }
    switch (sampler.interpolation) {
    case cgltf_interpolation_type_linear:
        track.interpolation = AnimationTrack::Interpolation::Linear;
        break;
    case cgltf_interpolation_type_step:
        track.interpolation = AnimationTrack::Interpolation::Step;
        break;
    case cgltf_interpolation_type_cubic_spline:
        track.interpolation = AnimationTrack::Interpolation::CubicSpline;
        break;
    default:
        return false;
    }
    return sampler.input && sampler.output && sampler.input->type == cgltf_type_scalar &&
           UnpackFinite(*sampler.input, track.times, remaining) &&
           UnpackFinite(*sampler.output, track.values, remaining) && track.times.front() >= 0 &&
           std::ranges::adjacent_find(track.times, std::greater_equal{}) == track.times.end();
}

[[nodiscard]] bool ReadScene(const cgltf_data& data, StaticMeshAsset& out) {
    for (usize i = 0; i < data.nodes_count; ++i) {
        const auto& src = data.nodes[i];
        auto& node = out.nodes.emplace_back();
        if (src.name) node.name = src.name;
        if (src.parent) node.parent = cgltf_node_index(&data, src.parent);
        if (src.mesh) node.mesh = cgltf_mesh_index(&data, src.mesh);
        cgltf_node_transform_local(&src, &node.local[0][0]);
        cgltf_node_transform_world(&src, &node.world[0][0]);
        if (!std::isfinite(math::Det(node.world))) return false;
    }
    return true;
}

[[nodiscard]] bool ReadClips(const cgltf_data& data, StaticMeshAsset& out) {
    constexpr usize kClipBytes = 64u * kBytesPerMiB;
    usize remaining = kClipBytes / sizeof(f32);
    for (usize i = 0; i < data.animations_count; ++i) {
        const auto& src = data.animations[i];
        auto& clip = out.clips.emplace_back();
        if (src.name) clip.name = src.name;
        for (usize j = 0; j < src.channels_count; ++j) {
            if (!ReadAnimationTrack(data, src.channels[j], clip.tracks.emplace_back(), remaining)) return false;
        }
    }
    return true;
}

[[nodiscard]] bool AppendVertices(const cgltf_primitive& prim, const cgltf_accessor* pos_acc, StrView shade_attribute,
                                  StaticMeshAsset& out) {
    const cgltf_accessor* uv_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_texcoord);
    const cgltf_accessor* col_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_color);
    const cgltf_accessor* nrm_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_normal);

    const auto* tangent = FindPrimitiveAttribute(prim, cgltf_attribute_type_tangent);
    const cgltf_accessor* shade = nullptr;
    for (usize i = 0; i < prim.attributes_count; ++i) {
        const auto& attr = prim.attributes[i];
        if (attr.name && shade_attribute == attr.name) shade = attr.data;
    }
    for (usize i = 0u; i < pos_acc->count; ++i) {
        StaticMeshVertex v{};
        if (!ReadVertexAttributes(pos_acc, uv_acc, col_acc, nrm_acc, i, v) || !ReadSurfaceFrame(tangent, shade, i, v)) {
            return false;
        }
        out.vertices.push_back(v);
    }

    return true;
}

[[nodiscard]] SemanticError ExtractPrimitive(const cgltf_primitive& prim, StaticMeshAsset& out,
                                             StrView shade_attribute) {
    if (prim.type != cgltf_primitive_type_triangles) return SemanticError::ValidationFailed;
    const cgltf_accessor* pos_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_position);
    if (pos_acc == nullptr || pos_acc->count == 0u || pos_acc->type != cgltf_type_vec3) {
        return SemanticError::ValidationFailed;
    }
    const auto next_verts = CheckedAdd(out.vertices.size(), pos_acc->count);
    if (!next_verts || *next_verts > StaticMeshAsset::kMaxVertices) return SemanticError::BudgetExceeded;

    const usize index_count = prim.indices != nullptr ? prim.indices->count : pos_acc->count;
    if (index_count == 0u || (index_count % kTriangleVertices) != 0u) return SemanticError::ValidationFailed;
    const auto next_indices = CheckedAdd(out.indices.size(), index_count);
    if (!next_indices || *next_indices > StaticMeshAsset::kMaxIndices) return SemanticError::BudgetExceeded;

    const auto base_vertex = static_cast<u32>(out.vertices.size());
    if (!AppendVertices(prim, pos_acc, shade_attribute, out)) return SemanticError::ValidationFailed;
    out.indices.reserve(*next_indices);
    for (usize i = 0u; i < index_count; ++i) {
        const usize raw_idx = prim.indices != nullptr ? cgltf_accessor_read_index(prim.indices, i) : i;
        if (raw_idx >= pos_acc->count) return SemanticError::ValidationFailed;
        out.indices.push_back(base_vertex + static_cast<u32>(raw_idx));
    }
    return SemanticError::None;
}

[[nodiscard]] Expected<void, SemanticError> ReadMeshes(const cgltf_data& data, StaticMeshAsset& out,
                                                       StrView shade_attribute) {
    for (usize m = 0u; m < data.meshes_count; ++m) {
        const cgltf_mesh& mesh = data.meshes[m];
        for (usize p = 0u; p < mesh.primitives_count; ++p) {
            const auto& src = mesh.primitives[p];
            MeshPrimitive part{.mesh = m, .first_index = out.indices.size(), .material = {}};
            if (src.material) part.material = cgltf_material_index(&data, src.material);
            const SemanticError prim_err = ExtractPrimitive(src, out, shade_attribute);
            part.index_count = out.indices.size() - part.first_index;
            out.primitives.push_back(part);
            if (prim_err != SemanticError::None) return std::unexpected(prim_err);
        }
    }
    if (out.vertices.empty() || out.indices.empty()) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    return {};
}

[[nodiscard]] Expected<StaticMeshAsset, SemanticError>
ParseCgltfModel(ByteSpan raw, const SemanticVfs* vfs, const SemanticResolution* parent_res, StrView shade_attribute) {
    if (raw.empty() || raw.size() > kMaxGlbFileBytes) return std::unexpected(SemanticError::BudgetExceeded);

    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, raw.data(), raw.size(), &data) != cgltf_result_success || data == nullptr) {
        return std::unexpected(SemanticError::ParseFailed);
    }
    auto free_guard = raii::MakeScopeExit([&data]() noexcept {
        if (data != nullptr) cgltf_free(data);
    });

    StaticMeshAsset out{};
    if (parent_res != nullptr) {
        out.path = parent_res->path;
        out.pack_id = parent_res->pack_id;
    }

    std::vector<std::vector<byte>> owned_buffers;
    SemanticError err = SemanticError::None;
    if (!ValidateCgltfModelBuffers(*data, vfs, parent_res, owned_buffers, err) ||
        !ValidateCgltfModelImages(*data, vfs, parent_res, out.image_paths, err)) {
        return std::unexpected(err);
    }
    if (cgltf_validate(data) != cgltf_result_success) {
        return std::unexpected(SemanticError::ValidationFailed);
    }

    if (!ReadScene(*data, out) || !ReadClips(*data, out)) return std::unexpected(SemanticError::ValidationFailed);
    if (auto meshes = ReadMeshes(*data, out, shade_attribute); !meshes) return std::unexpected(meshes.error());
    return out;
}

} // namespace

Expected<StaticMeshAsset, SemanticError> ParseStaticGlb(ByteSpan glb_bytes, StrView shade_attribute) {
    return ParseCgltfModel(glb_bytes, nullptr, nullptr, shade_attribute);
}

Expected<StaticMeshAsset, SemanticError> LoadSemanticModel(const SemanticVfs& vfs, StrView logical_id,
                                                           StrView shade_attribute) {
    auto res = vfs.Resolve(SemanticNamespace::Models, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    return ParseCgltfModel(ByteSpan{*bytes}, &vfs, &*res, shade_attribute);
}

} // namespace core
