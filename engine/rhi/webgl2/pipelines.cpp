#include <engine/core/hash.hpp>

#include "internal.hpp"

namespace rhi {

using internal::FnvMixU64;

u64 Device::ComputePsoKey(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    FnvMixU64(h, desc.shader_id.hash);
    FnvMixU64(h, desc.shader_hash);
    FnvMixU64(h, static_cast<u64>(backend_kind));
    return h;
}

PipelineHandle Device::CreatePipeline(const PipelineDesc& desc) {
    const u64 key = ComputePsoKey(desc, Backend());
    std::vector<byte> blob;
    if (const auto it = m_impl->pso_cache.find(key); it != m_impl->pso_cache.end()) {
        blob = it->second;
    } else {
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * 8)) & 0xFFu);
        }
        m_impl->pso_cache.emplace(key, blob);
    }
    const auto raw = m_impl->pipelines.Create(
        internal::PipelineRecord{desc, key, std::move(blob), 0u, 0u, false, BlendState::Alpha, {}, false});
    return PipelineHandle{raw.index, raw.generation};
}

PipelineHandle Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    const DeviceCapabilities& caps = m_impl->cached_caps;
    if (desc.num_fragment_samplers > caps.max_fragment_samplers ||
        desc.num_vertex_uniform_buffers > caps.max_vertex_uniform_slots ||
        desc.num_fragment_uniform_buffers > caps.max_fragment_uniform_slots) {
        return {};
    }
    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = core::Fnv1a64(desc.vertex_spirv);
    FnvMixU64(pd.shader_hash, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    FnvMixU64(pd.shader_hash, desc.instance_stride);
    pd.debug_name = desc.debug_name;
    const PipelineHandle h = CreatePipeline(pd);
    if (auto* rec = m_impl->pipelines.get(
            internal::ResourcePool<internal::PipelineRecord>::HandleType{h.index, h.generation})) {
        rec->vertex_stride = desc.vertex_stride;
        rec->instance_stride = desc.instance_stride;
        rec->enable_blend = desc.enable_blend;
        rec->blend_state = desc.blend_state;
        rec->vertex_attributes.assign(desc.vertex_attributes.begin(), desc.vertex_attributes.end());
    }
    return h;
}

PipelineHandle Device::CreateComputePipeline(const ComputePipelineDesc& desc) {
    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "compute" : desc.debug_name};
    pd.shader_hash = internal::ComputePipelineShaderHash(desc);
    pd.debug_name = desc.debug_name;
    const PipelineHandle h = CreatePipeline(pd);
    if (auto* rec = m_impl->pipelines.get(
            internal::ResourcePool<internal::PipelineRecord>::HandleType{h.index, h.generation})) {
        rec->is_compute = true;
    }
    return h;
}

void Device::DestroyPipeline(PipelineHandle h) {
    (void)m_impl->pipelines.destroy(
        internal::ResourcePool<internal::PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(PipelineHandle h) const noexcept {
    return m_impl->pipelines.Alive(internal::ResourcePool<internal::PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::LoadPsoCache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0 || entry.blob.empty()) return false;
    m_impl->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::ExportPsoCache(PipelineHandle pso) const {
    const auto* rec =
        m_impl->pipelines.get(internal::ResourcePool<internal::PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace rhi
