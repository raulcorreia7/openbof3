#include <bof3/abi/mesh.h>
#include <engine/core/raii/scope_exit.hpp>

#include "codecs_internal.hpp"

#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cmath>
#include <cstring>
#include <limits>
#include <string_view>

namespace {

constexpr core::u32 kGlbMagic = 0x46546C67u;
constexpr core::usize kGlbHeaderBytes = 12u;
constexpr core::usize kVec2 = 2u;
constexpr core::usize kVec3 = 3u;
constexpr core::usize kVec4 = 4u;
constexpr core::usize kJointComps = 4u;
constexpr core::usize kShift1 = 8u;
constexpr core::usize kShift2 = 16u;
constexpr core::usize kShift3 = 24u;
constexpr core::usize kByteIndex3 = 3u;
constexpr core::f32 kMaxFloat = std::numeric_limits<core::f32>::max();

[[nodiscard]] core::u32 ReadU32(const core::u8* p) noexcept {
    return static_cast<core::u32>(p[0]) | (static_cast<core::u32>(p[1]) << kShift1) |
           (static_cast<core::u32>(p[2]) << kShift2) | (static_cast<core::u32>(p[kByteIndex3]) << kShift3);
}

[[nodiscard]] const cgltf_accessor* FindAttr(const cgltf_primitive& prim, cgltf_attribute_type type,
                                             core::StrView custom_name = {}) noexcept {
    for (core::usize i = 0u; i < prim.attributes_count; ++i) {
        const cgltf_attribute& attr = prim.attributes[i];
        if (type == cgltf_attribute_type_custom) {
            if (attr.type == type && attr.name != nullptr && core::StrView{attr.name} == custom_name) return attr.data;
        } else if (attr.type == type && attr.index == 0) {
            return attr.data;
        }
    }
    return nullptr;
}

[[nodiscard]] bool BindGlbBuffers(cgltf_data& data) noexcept {
    for (core::usize i = 0u; i < data.buffers_count; ++i) {
        cgltf_buffer& buf = data.buffers[i];
        if (buf.uri != nullptr) return false;
        if (data.bin == nullptr || buf.size > data.bin_size) return false;
        buf.data = const_cast<void*>(data.bin);
    }
    return true;
}

struct MeshMetrics {
    core::u32 node_count = 0u;
    core::u32 primitive_count = 0u;
    core::u32 animation_count = 0u;
    core::u32 vertex_count = 0u;
    core::u32 index_count = 0u;
    bof3_mesh_vertex_flags_t vertex_flags = BOF3_MESH_VERTEX_NONE;
    std::array<core::f32, kVec3> bounds_min{kMaxFloat, kMaxFloat, kMaxFloat};
    std::array<core::f32, kVec3> bounds_max{-kMaxFloat, -kMaxFloat, -kMaxFloat};
    core::usize string_bytes = 0u;
};

[[nodiscard]] bof3_mesh_vertex_flags_t PrimitiveFlags(const cgltf_primitive& prim) noexcept {
    bof3_mesh_vertex_flags_t flags = BOF3_MESH_VERTEX_NONE;
    if (FindAttr(prim, cgltf_attribute_type_normal) != nullptr) flags |= BOF3_MESH_VERTEX_HAS_NORMAL;
    if (FindAttr(prim, cgltf_attribute_type_tangent) != nullptr) flags |= BOF3_MESH_VERTEX_HAS_TANGENT;
    if (FindAttr(prim, cgltf_attribute_type_texcoord) != nullptr) flags |= BOF3_MESH_VERTEX_HAS_UV0;
    if (FindAttr(prim, cgltf_attribute_type_color) != nullptr) flags |= BOF3_MESH_VERTEX_HAS_COLOR0;
    if (FindAttr(prim, cgltf_attribute_type_custom, "_SHADE") != nullptr) flags |= BOF3_MESH_VERTEX_HAS_SHADE;
    if (FindAttr(prim, cgltf_attribute_type_joints) != nullptr &&
        FindAttr(prim, cgltf_attribute_type_weights) != nullptr) {
        flags |= BOF3_MESH_VERTEX_HAS_SKINNING;
    }
    return flags;
}

[[nodiscard]] bool CollectMetrics(const cgltf_data& data, MeshMetrics& m) noexcept {
    m.node_count = static_cast<core::u32>(data.nodes_count);
    m.animation_count = static_cast<core::u32>(data.animations_count);
    bool has_vertex = false;

    for (core::usize mi = 0u; mi < data.meshes_count; ++mi) {
        const cgltf_mesh& mesh = data.meshes[mi];
        for (core::usize pi = 0u; pi < mesh.primitives_count; ++pi) {
            const cgltf_primitive& prim = mesh.primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) return false;
            const cgltf_accessor* pos = FindAttr(prim, cgltf_attribute_type_position);
            if (pos == nullptr || pos->count == 0u || pos->type != cgltf_type_vec3) return false;
            const core::usize idx_count = prim.indices != nullptr ? prim.indices->count : pos->count;
            if (idx_count == 0u) return false;
            m.primitive_count += 1u;
            m.vertex_count += static_cast<core::u32>(pos->count);
            m.index_count += static_cast<core::u32>(idx_count);
            m.vertex_flags |= PrimitiveFlags(prim);
            if (prim.material != nullptr && prim.material->name != nullptr) {
                m.string_bytes += std::strlen(prim.material->name);
            }
            std::array<core::f32, kVec3> p{};
            for (core::usize vi = 0u; vi < pos->count; ++vi) {
                if (cgltf_accessor_read_float(pos, vi, p.data(), kVec3) == 0 || !std::isfinite(p[0]) ||
                    !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                    return false;
                }
                for (core::usize c = 0u; c < kVec3; ++c) {
                    m.bounds_min[c] = std::min(m.bounds_min[c], p[c]);
                    m.bounds_max[c] = std::max(m.bounds_max[c], p[c]);
                }
                has_vertex = true;
            }
        }
    }
    for (core::usize ai = 0u; ai < data.animations_count; ++ai) {
        if (data.animations[ai].name != nullptr) m.string_bytes += std::strlen(data.animations[ai].name);
    }
    if (!has_vertex) {
        m.bounds_min = {0.0f, 0.0f, 0.0f};
        m.bounds_max = {0.0f, 0.0f, 0.0f};
    }
    return m.primitive_count > 0u;
}

[[nodiscard]] core::u64 ComputeDecodeBytes(const MeshMetrics& m) noexcept {
    core::u64 bytes = 0u;
    auto add = [&](core::usize count, core::usize elem, core::usize align) {
        if (count == 0u) return;
        const core::u64 rem = bytes % align;
        if (rem != 0u) bytes += (align - rem);
        bytes += static_cast<core::u64>(count) * static_cast<core::u64>(elem);
    };
    add(m.primitive_count, sizeof(bof3_mesh_primitive_t), alignof(bof3_mesh_primitive_t));
    add(m.animation_count, sizeof(bof3_mesh_animation_t), alignof(bof3_mesh_animation_t));
    add(static_cast<core::usize>(m.vertex_count) * kVec3, sizeof(core::f32), alignof(core::f32));
    if (m.vertex_flags & BOF3_MESH_VERTEX_HAS_NORMAL) {
        add(static_cast<core::usize>(m.vertex_count) * kVec3, sizeof(core::f32), alignof(core::f32));
    }
    if (m.vertex_flags & BOF3_MESH_VERTEX_HAS_TANGENT) {
        add(static_cast<core::usize>(m.vertex_count) * kVec4, sizeof(core::f32), alignof(core::f32));
    }
    if (m.vertex_flags & BOF3_MESH_VERTEX_HAS_UV0) {
        add(static_cast<core::usize>(m.vertex_count) * kVec2, sizeof(core::f32), alignof(core::f32));
    }
    if (m.vertex_flags & BOF3_MESH_VERTEX_HAS_COLOR0) {
        add(static_cast<core::usize>(m.vertex_count) * kVec4, sizeof(core::f32), alignof(core::f32));
    }
    if (m.vertex_flags & BOF3_MESH_VERTEX_HAS_SHADE) {
        add(m.vertex_count, sizeof(core::f32), alignof(core::f32));
    }
    if (m.vertex_flags & BOF3_MESH_VERTEX_HAS_SKINNING) {
        add(static_cast<core::usize>(m.vertex_count) * kJointComps, sizeof(core::u16), alignof(core::u16));
        add(static_cast<core::usize>(m.vertex_count) * kJointComps, sizeof(core::f32), alignof(core::f32));
    }
    add(m.index_count, sizeof(core::u32), alignof(core::u32));
    bytes += m.string_bytes;
    return bytes;
}

[[nodiscard]] bool ParseGlb(bof3_bytes_view_t glb_bytes, cgltf_data*& out_data, bof3_diagnostic_t* out_diag) noexcept {
    if (glb_bytes.size < kGlbHeaderBytes || ReadU32(glb_bytes.data) != kGlbMagic) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA, "invalid GLB header");
        return false;
    }
    cgltf_options opts{};
    if (cgltf_parse(&opts, glb_bytes.data, glb_bytes.size, &out_data) != cgltf_result_success || out_data == nullptr) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA, "cgltf_parse failed");
        return false;
    }
    if (!BindGlbBuffers(*out_data)) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_UNSUPPORTED,
                                  "external GLB buffer URIs are not allowed");
        return false;
    }
    if (cgltf_validate(out_data) != cgltf_result_success) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA, "cgltf_validate failed");
        return false;
    }
    return true;
}

void ReadOptionalAttrs(const cgltf_primitive& prim, core::usize vi, core::usize out_v, bof3_mesh_doc_t& doc,
                       core::f32* normals, core::f32* tangents, core::f32* uvs, core::f32* colors, core::f32* shade,
                       core::u16* joints, core::f32* weights) noexcept {
    if (normals != nullptr) {
        if (const auto* acc = FindAttr(prim, cgltf_attribute_type_normal)) {
            cgltf_accessor_read_float(acc, vi, normals + out_v * kVec3, kVec3);
        }
    }
    if (tangents != nullptr) {
        if (const auto* acc = FindAttr(prim, cgltf_attribute_type_tangent)) {
            cgltf_accessor_read_float(acc, vi, tangents + out_v * kVec4, kVec4);
        }
    }
    if (uvs != nullptr) {
        if (const auto* acc = FindAttr(prim, cgltf_attribute_type_texcoord)) {
            cgltf_accessor_read_float(acc, vi, uvs + out_v * kVec2, kVec2);
        }
    }
    if (colors != nullptr) {
        if (const auto* acc = FindAttr(prim, cgltf_attribute_type_color)) {
            std::array<core::f32, kVec4> rgba{1.0f, 1.0f, 1.0f, 1.0f};
            const core::usize comps = acc->type == cgltf_type_vec3 ? kVec3 : kVec4;
            cgltf_accessor_read_float(acc, vi, rgba.data(), comps);
            std::memcpy(colors + out_v * kVec4, rgba.data(), sizeof(rgba));
        }
    }
    // Preserve unclamped scalar shade channel without clamping to [0, 1].
    if (shade != nullptr) {
        if (const auto* acc = FindAttr(prim, cgltf_attribute_type_custom, "_SHADE")) {
            cgltf_accessor_read_float(acc, vi, shade + out_v, 1u);
        }
    }
    if (joints != nullptr && weights != nullptr && (doc.vertex_flags & BOF3_MESH_VERTEX_HAS_SKINNING) != 0u) {
        if (const auto* j_acc = FindAttr(prim, cgltf_attribute_type_joints)) {
            std::array<cgltf_uint, kJointComps> j{};
            cgltf_accessor_read_uint(j_acc, vi, j.data(), kJointComps);
            for (core::usize k = 0u; k < kJointComps; ++k)
                joints[out_v * kJointComps + k] = static_cast<core::u16>(j[k]);
        }
        if (const auto* w_acc = FindAttr(prim, cgltf_attribute_type_weights)) {
            cgltf_accessor_read_float(w_acc, vi, weights + out_v * kJointComps, kJointComps);
        }
    }
}

void PopulateAnimations(const cgltf_data& data, bof3_mesh_animation_t* anims,
                        codecs_abi::ScratchWriter& writer) noexcept {
    for (core::usize ai = 0u; ai < data.animations_count; ++ai) {
        const cgltf_animation& src = data.animations[ai];
        core::f32 duration = 0.0f;
        for (core::usize si = 0u; si < src.samplers_count; ++si) {
            const cgltf_accessor* in = src.samplers[si].input;
            if (in != nullptr && in->has_max != 0) duration = std::max(duration, in->max[0]);
        }
        anims[ai].name = src.name != nullptr ? writer.CopyStr(src.name) : bof3_str_view_t{nullptr, 0u};
        anims[ai].duration_sec = duration;
        anims[ai].channel_count = static_cast<core::u32>(src.channels_count);
    }
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_mesh_inspect_glb(bof3_bytes_view_t glb_bytes, bof3_mesh_info_t* out_info,
                                                  bof3_diagnostic_t* out_diag) {
    codecs_abi::ClearDiagnostic(out_diag);
    if (out_info == nullptr || !codecs_abi::ValidView(glb_bytes) ||
        !codecs_abi::HeaderOk(&out_info->header, sizeof(*out_info))) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid mesh inspect argument");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        cgltf_data* data = nullptr;
        auto guard = core::raii::MakeScopeExit([&data] noexcept {
            if (data != nullptr) cgltf_free(data);
        });
        if (!ParseGlb(glb_bytes, data, out_diag))
            return out_diag != nullptr ? out_diag->status : BOF3_STATUS_CORRUPT_DATA;

        MeshMetrics m{};
        if (!CollectMetrics(*data, m)) {
            codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                      "invalid GLB geometry or bounds");
            return BOF3_STATUS_CORRUPT_DATA;
        }
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = codecs_abi::MakeHeader(sizeof(*out_info));
        out_info->node_count = m.node_count;
        out_info->primitive_count = m.primitive_count;
        out_info->animation_count = m.animation_count;
        out_info->vertex_count = m.vertex_count;
        out_info->index_count = m.index_count;
        out_info->vertex_flags = m.vertex_flags;
        std::memcpy(out_info->bounds_min, m.bounds_min.data(), sizeof(out_info->bounds_min));
        std::memcpy(out_info->bounds_max, m.bounds_max.data(), sizeof(out_info->bounds_max));
        out_info->required_decode_bytes = ComputeDecodeBytes(m);
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_mesh_decode_glb(bof3_bytes_view_t glb_bytes, bof3_mut_bytes_view_t scratch,
                                                 bof3_mut_bytes_view_t out_buffer, core::usize* out_required,
                                                 bof3_mesh_doc_t* out_doc, bof3_diagnostic_t* out_diag) {
    (void)scratch;
    codecs_abi::ClearDiagnostic(out_diag);
    if (out_doc == nullptr || out_required == nullptr || !codecs_abi::ValidView(glb_bytes) ||
        !codecs_abi::ValidMutView(scratch) || !codecs_abi::ValidMutView(out_buffer) ||
        !codecs_abi::HeaderOk(&out_doc->header, sizeof(*out_doc))) {
        codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_INVALID_ARGUMENT,
                                  "invalid mesh decode argument");
        return BOF3_STATUS_INVALID_ARGUMENT;
    }

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        cgltf_data* data = nullptr;
        auto guard = core::raii::MakeScopeExit([&data] noexcept {
            if (data != nullptr) cgltf_free(data);
        });
        if (!ParseGlb(glb_bytes, data, out_diag))
            return out_diag != nullptr ? out_diag->status : BOF3_STATUS_CORRUPT_DATA;

        MeshMetrics m{};
        if (!CollectMetrics(*data, m)) {
            codecs_abi::SetDiagnostic(out_diag, BOF3_SEVERITY_ERROR, BOF3_STATUS_CORRUPT_DATA,
                                      "invalid GLB geometry or bounds");
            return BOF3_STATUS_CORRUPT_DATA;
        }
        const core::u64 needed = ComputeDecodeBytes(m);
        if (needed > std::numeric_limits<core::usize>::max()) return BOF3_STATUS_UNSUPPORTED;
        *out_required = static_cast<core::usize>(needed);
        if (out_buffer.data == nullptr || out_buffer.size < static_cast<core::usize>(needed)) {
            return BOF3_STATUS_BUFFER_TOO_SMALL;
        }

        codecs_abi::ScratchWriter writer{out_buffer};
        std::memset(out_doc, 0, sizeof(*out_doc));
        out_doc->header = codecs_abi::MakeHeader(sizeof(*out_doc));
        out_doc->node_count = m.node_count;
        out_doc->primitive_count = m.primitive_count;
        out_doc->animation_count = m.animation_count;
        out_doc->vertex_count = m.vertex_count;
        out_doc->index_count = m.index_count;
        out_doc->vertex_flags = m.vertex_flags;
        std::memcpy(out_doc->bounds_min, m.bounds_min.data(), sizeof(out_doc->bounds_min));
        std::memcpy(out_doc->bounds_max, m.bounds_max.data(), sizeof(out_doc->bounds_max));

        auto* prims = writer.AllocArray<bof3_mesh_primitive_t>(m.primitive_count);
        auto* anims = writer.AllocArray<bof3_mesh_animation_t>(m.animation_count);
        auto* positions = writer.AllocArray<core::f32>(static_cast<core::usize>(m.vertex_count) * kVec3);
        auto* normals = (m.vertex_flags & BOF3_MESH_VERTEX_HAS_NORMAL)
                            ? writer.AllocArray<core::f32>(static_cast<core::usize>(m.vertex_count) * kVec3)
                            : nullptr;
        auto* tangents = (m.vertex_flags & BOF3_MESH_VERTEX_HAS_TANGENT)
                             ? writer.AllocArray<core::f32>(static_cast<core::usize>(m.vertex_count) * kVec4)
                             : nullptr;
        auto* uvs = (m.vertex_flags & BOF3_MESH_VERTEX_HAS_UV0)
                        ? writer.AllocArray<core::f32>(static_cast<core::usize>(m.vertex_count) * kVec2)
                        : nullptr;
        auto* colors = (m.vertex_flags & BOF3_MESH_VERTEX_HAS_COLOR0)
                           ? writer.AllocArray<core::f32>(static_cast<core::usize>(m.vertex_count) * kVec4)
                           : nullptr;
        auto* shade =
            (m.vertex_flags & BOF3_MESH_VERTEX_HAS_SHADE) ? writer.AllocArray<core::f32>(m.vertex_count) : nullptr;
        auto* joints = (m.vertex_flags & BOF3_MESH_VERTEX_HAS_SKINNING)
                           ? writer.AllocArray<core::u16>(static_cast<core::usize>(m.vertex_count) * kJointComps)
                           : nullptr;
        auto* weights = (m.vertex_flags & BOF3_MESH_VERTEX_HAS_SKINNING)
                            ? writer.AllocArray<core::f32>(static_cast<core::usize>(m.vertex_count) * kJointComps)
                            : nullptr;
        auto* indices = writer.AllocArray<core::u32>(m.index_count);

        core::usize v_cursor = 0u;
        core::usize i_cursor = 0u;
        core::usize p_cursor = 0u;
        for (core::usize mi = 0u; mi < data->meshes_count; ++mi) {
            const cgltf_mesh& mesh = data->meshes[mi];
            for (core::usize pi = 0u; pi < mesh.primitives_count; ++pi) {
                const cgltf_primitive& prim = mesh.primitives[pi];
                const cgltf_accessor* pos = FindAttr(prim, cgltf_attribute_type_position);
                const core::usize idx_count = prim.indices != nullptr ? prim.indices->count : pos->count;
                prims[p_cursor].material_slot = (prim.material != nullptr && prim.material->name != nullptr)
                                                    ? writer.CopyStr(prim.material->name)
                                                    : bof3_str_view_t{nullptr, 0u};
                prims[p_cursor].vertex_offset = static_cast<core::u32>(v_cursor);
                prims[p_cursor].vertex_count = static_cast<core::u32>(pos->count);
                prims[p_cursor].index_offset = static_cast<core::u32>(i_cursor);
                prims[p_cursor].index_count = static_cast<core::u32>(idx_count);
                prims[p_cursor].vertex_flags = PrimitiveFlags(prim);
                for (core::usize vi = 0u; vi < pos->count; ++vi) {
                    const core::usize out_v = v_cursor + vi;
                    cgltf_accessor_read_float(pos, vi, positions + out_v * kVec3, kVec3);
                    ReadOptionalAttrs(prim, vi, out_v, *out_doc, normals, tangents, uvs, colors, shade, joints,
                                      weights);
                }
                for (core::usize ii = 0u; ii < idx_count; ++ii) {
                    const core::usize raw_idx =
                        prim.indices != nullptr ? cgltf_accessor_read_index(prim.indices, ii) : ii;
                    if (raw_idx >= pos->count) return BOF3_STATUS_CORRUPT_DATA;
                    indices[i_cursor + ii] = static_cast<core::u32>(v_cursor + raw_idx);
                }
                v_cursor += pos->count;
                i_cursor += idx_count;
                ++p_cursor;
            }
        }
        PopulateAnimations(*data, anims, writer);
        if (writer.Overflow()) {
            *out_required = writer.Used();
            return BOF3_STATUS_BUFFER_TOO_SMALL;
        }
        *out_required = writer.Used();
        out_doc->primitives = prims;
        out_doc->animations = anims;
        out_doc->positions = positions;
        out_doc->normals = normals;
        out_doc->tangents = tangents;
        out_doc->uvs = uvs;
        out_doc->vertex_colors = colors;
        out_doc->shade = shade;
        out_doc->joints = joints;
        out_doc->weights = weights;
        out_doc->indices = indices;
        return BOF3_STATUS_OK;
    });
}

} // extern "C"
