#include <engine/core/log.hpp>
#include <engine/core/memory_context.hpp>

namespace engine::core {

MemoryContext::MemoryContext(MemoryContextConfig config) noexcept
    : frame_arena_(config.frame_reserve_bytes, config.commit_granularity),
      scene_arena_(VirtualArenaConfig{config.scene_reserve_bytes, config.commit_granularity, "scene", MemTag::Area}),
      tlsf_pool_(config.tlsf_capacity_bytes, TlsfPool::Deferred{}) {}

void MemoryContext::begin_frame(bool decommit_excess) noexcept {
    frame_arena_.swap(decommit_excess);
}

void MemoryContext::reset_scene(bool decommit_excess) noexcept {
    scene_arena_.reset(decommit_excess);
    ++scene_generation_;
    ENGINE_LOG_CH_DEBUG(LogChannel::Engine, "scene arena reset");
}

MemoryTelemetry MemoryContext::telemetry() const noexcept {
    return MemoryTelemetry{
        frame_arena_.frame_index(),
        frame_arena_.current().used(),
        frame_arena_.current().committed(),
        frame_arena_.current().high_water(),
        frame_arena_.previous().used(),
        scene_generation_,
        scene_arena_.used(),
        scene_arena_.committed(),
        scene_arena_.arena().high_water(),
        tlsf_pool_.used_bytes(),
        tlsf_pool_.capacity_bytes(),
        tlsf_pool_.live_blocks(),
    };
}

} // namespace engine::core
