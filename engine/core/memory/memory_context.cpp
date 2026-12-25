#include <engine/core/log.hpp>
#include <engine/core/memory/memory_context.hpp>

namespace core {

MemoryContext::MemoryContext(MemoryContextConfig config) noexcept
    : m_frame_arena(config.frame_reserve_bytes, config.commit_granularity),
      m_scene_arena(VirtualArenaConfig{config.scene_reserve_bytes, config.commit_granularity, "scene", MemTag::Area}),
      m_tlsf_pool(config.tlsf_capacity_bytes, TLSFPool::Deferred{}) {}

void MemoryContext::BeginFrame(bool decommit_excess) noexcept {
    m_frame_arena.swap(decommit_excess);
}

void MemoryContext::ResetScene(bool decommit_excess) noexcept {
    m_scene_arena.Reset(decommit_excess);
    ++m_scene_generation;
    ENGINE_LOG_CH_DEBUG(LogChannel::Engine, "scene arena reset");
}

MemoryTelemetry MemoryContext::Telemetry() const noexcept {
    return MemoryTelemetry{
        m_frame_arena.FrameIndex(),
        m_frame_arena.Current().Used(),
        m_frame_arena.Current().Committed(),
        m_frame_arena.Current().HighWater(),
        m_frame_arena.Previous().Used(),
        m_scene_generation,
        m_scene_arena.Used(),
        m_scene_arena.Committed(),
        m_scene_arena.HighWater(),
        m_tlsf_pool.UsedBytes(),
        m_tlsf_pool.CapacityBytes(),
        m_tlsf_pool.LiveBlocks(),
    };
}

} // namespace core
