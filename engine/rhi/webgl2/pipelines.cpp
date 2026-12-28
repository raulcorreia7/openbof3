#include "../common/software_state.hpp"
#include "internal.hpp"

namespace rhi {

u64 Device::ComputePsoKey(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    return internal::SoftwareComputePsoKey(desc, backend_kind);
}

PipelineHandle Device::CreatePipeline(const PipelineDesc& desc) {
    return internal::SoftwareCreatePipeline<internal::PipelineRecord>(*m_impl, desc, Backend());
}

PipelineHandle Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    return internal::SoftwareCreateGraphicsPipeline<internal::PipelineRecord>(*m_impl, desc, Backend());
}

PipelineHandle Device::CreateComputePipeline(const ComputePipelineDesc& desc) {
    return internal::SoftwareCreateComputePipeline<internal::PipelineRecord>(*m_impl, desc, Backend());
}

void Device::DestroyPipeline(PipelineHandle h) {
    internal::SoftwareDestroyHandle(m_impl->pipelines, h);
}

bool Device::Valid(PipelineHandle h) const noexcept {
    return m_impl->pipelines.Alive(internal::ResourcePool<internal::PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::LoadPsoCache(const PsoCacheEntry& entry) {
    return internal::SoftwareLoadPsoCache(*m_impl, entry);
}

Opt<PsoCacheEntry> Device::ExportPsoCache(PipelineHandle pso) const {
    return internal::SoftwareExportPsoCache<internal::PipelineRecord>(*m_impl, pso);
}

} // namespace rhi
