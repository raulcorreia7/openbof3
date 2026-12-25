#include "nextgen_pipeline_internal.hpp"

namespace client {

FGCompileResult NextGenPipeline::RebuildFrameGraph() {
    m_impl->frame_graph.Reset();
    m_impl->compile_result = m_impl->frame_graph.Compile();
    m_impl->report.graph_stats = m_impl->compile_result;
    return m_impl->compile_result;
}

FGCompileResult NextGenPipeline::CompileFrameGraph() {
    m_impl->compile_result = m_impl->frame_graph.Compile();
    m_impl->report.graph_stats = m_impl->compile_result;
    return m_impl->compile_result;
}

rhi::FrameStats NextGenPipeline::ExecuteFrameGraph(rhi::Device& device) {
    if (m_impl->compile_result.alive_passes == 0u) return {};
    return m_impl->frame_graph.Execute(device);
}

} // namespace client
