#include <engine/sim/runtime.hpp>

namespace sim {

void SimRuntime::BeginFrame(f64 dt, bool decommit_excess) {
    m_memory.BeginFrame(decommit_excess);
    m_event_bus.Trigger<FrameBeginEvent>(FrameBeginEvent{m_memory.FrameBuffers().FrameIndex(), dt});
}

void SimRuntime::EndFrame() {
    const usize used = m_memory.FrameBuffers().Current().Used();
    m_event_bus.Trigger<FrameEndEvent>(FrameEndEvent{m_memory.FrameBuffers().FrameIndex(), used});
}

void SimRuntime::ResetScene(StrView scene_name, bool decommit_excess) {
    m_memory.ResetScene(decommit_excess);
    m_event_bus.Trigger<SceneResetEvent>(SceneResetEvent{Str{scene_name}, m_memory.SceneGeneration(), decommit_excess});
}

PhysicsWorld& SimRuntime::EnablePhysics() {
    if (!m_physics) {
        m_physics.emplace();
    }
    return *m_physics;
}

void SimRuntime::Tick(f64 dt) {
    m_scheduler.Tick(dt, &m_event_bus.Queue());
    m_event_bus.Flush();
}

} // namespace sim
