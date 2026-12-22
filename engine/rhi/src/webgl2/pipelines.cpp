#include <engine/base/hash.hpp>

#include "internal.hpp"

namespace rhi {

using detail::fnv_mix_u64;

u64 Device::compute_pso_key(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    u64 h = core::fnv1a64_offset_basis;
    fnv_mix_u64(h, desc.shader_id.hash);
    fnv_mix_u64(h, desc.shader_hash);
    fnv_mix_u64(h, static_cast<u64>(backend_kind));
    return h;
}

PipelineHandle Device::create_pipeline(const PipelineDesc& desc) {
    const u64 key = compute_pso_key(desc, backend());
    std::vector<byte> blob;
    if (const auto it = impl_->pso_cache.find(key); it != impl_->pso_cache.end()) {
        blob = it->second;
    } else {
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * 8)) & 0xFFu);
        }
        impl_->pso_cache.emplace(key, blob);
    }
    const auto raw = impl_->pipelines.create(detail::PipelineRecord{desc, key, std::move(blob), 0});
    return PipelineHandle{raw.index, raw.generation};
}

PipelineHandle Device::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
    const DeviceCapabilities caps = capabilities();
    if (desc.num_fragment_samplers > caps.max_fragment_samplers ||
        desc.num_vertex_uniform_buffers > caps.max_vertex_uniform_slots ||
        desc.num_fragment_uniform_buffers > caps.max_fragment_uniform_slots) {
        return {};
    }
    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = core::fnv1a64(desc.vertex_spirv);
    fnv_mix_u64(pd.shader_hash, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    pd.debug_name = desc.debug_name;
    const PipelineHandle h = create_pipeline(pd);
    if (auto* rec = impl_->pipelines.get(core::PoolArena<detail::PipelineRecord>::HandleType{h.index, h.generation})) {
        rec->vertex_stride = desc.vertex_stride;
    }
    return h;
}

void Device::destroy_pipeline(PipelineHandle h) {
    (void)impl_->pipelines.destroy(core::PoolArena<detail::PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(PipelineHandle h) const noexcept {
    return impl_->pipelines.alive(core::PoolArena<detail::PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::load_pso_cache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0 || entry.blob.empty()) return false;
    impl_->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::export_pso_cache(PipelineHandle pso) const {
    const auto* rec =
        impl_->pipelines.get(core::PoolArena<detail::PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace rhi
