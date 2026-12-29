#include <engine/core/asset_store.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/vfs/mount.hpp>

#include "asset_store_internal.hpp"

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

[[nodiscard]] SemanticError ExtractPrimitive(const cgltf_primitive& prim, StaticMeshAsset& out) {
    if (prim.type != cgltf_primitive_type_triangles) return SemanticError::ValidationFailed;
    const cgltf_accessor* pos_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_position);
    if (pos_acc == nullptr || pos_acc->count == 0u || pos_acc->type != cgltf_type_vec3) {
        return SemanticError::ValidationFailed;
    }
    const cgltf_accessor* uv_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_texcoord);
    const cgltf_accessor* col_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_color);
    const cgltf_accessor* nrm_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_normal);

    const auto next_verts = CheckedAdd(out.vertices.size(), pos_acc->count);
    if (!next_verts || *next_verts > StaticMeshAsset::kMaxVertices) return SemanticError::BudgetExceeded;

    const usize index_count = prim.indices != nullptr ? prim.indices->count : pos_acc->count;
    if (index_count == 0u || (index_count % kTriangleVertices) != 0u) return SemanticError::ValidationFailed;
    const auto next_indices = CheckedAdd(out.indices.size(), index_count);
    if (!next_indices || *next_indices > StaticMeshAsset::kMaxIndices) return SemanticError::BudgetExceeded;

    const auto base_vertex = static_cast<u32>(out.vertices.size());
    out.vertices.reserve(*next_verts);
    for (usize i = 0u; i < pos_acc->count; ++i) {
        StaticMeshVertex v{};
        if (!ReadVertexAttributes(pos_acc, uv_acc, col_acc, nrm_acc, i, v)) {
            return SemanticError::ValidationFailed;
        }
        out.vertices.push_back(v);
    }

    out.indices.reserve(*next_indices);
    for (usize i = 0u; i < index_count; ++i) {
        const usize raw_idx = prim.indices != nullptr ? cgltf_accessor_read_index(prim.indices, i) : i;
        if (raw_idx >= pos_acc->count) return SemanticError::ValidationFailed;
        out.indices.push_back(base_vertex + static_cast<u32>(raw_idx));
    }
    return SemanticError::None;
}

[[nodiscard]] Expected<StaticMeshAsset, SemanticError> ParseCgltfModel(ByteSpan raw, const SemanticVfs* vfs,
                                                                       const SemanticResolution* parent_res) {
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

    for (usize m = 0u; m < data->meshes_count; ++m) {
        const cgltf_mesh& mesh = data->meshes[m];
        for (usize p = 0u; p < mesh.primitives_count; ++p) {
            const SemanticError prim_err = ExtractPrimitive(mesh.primitives[p], out);
            if (prim_err != SemanticError::None) return std::unexpected(prim_err);
        }
    }
    if (out.vertices.empty() || out.indices.empty()) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    return out;
}

} // namespace

Expected<StaticMeshAsset, SemanticError> ParseStaticGlb(ByteSpan glb_bytes) {
    return ParseCgltfModel(glb_bytes, nullptr, nullptr);
}

Expected<StaticMeshAsset, SemanticError> LoadSemanticModel(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Models, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    return ParseCgltfModel(ByteSpan{*bytes}, &vfs, &*res);
}

} // namespace core
