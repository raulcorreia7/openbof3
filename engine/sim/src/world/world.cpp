#include <engine/base/profile.hpp>
#include <engine/sim/world.hpp>

namespace sim {

SimWorld::SimWorld() {
    // Ensure engine POD component pools are instantiated in libengine_sim.
    (void)m_ecs.registry.storage<Transform>();
    (void)m_ecs.registry.storage<PrevTransform>();
    (void)m_ecs.registry.storage<WorldTransform>();
    (void)m_ecs.registry.storage<Teleported>();
    (void)m_ecs.registry.storage<Name>();
    (void)m_ecs.registry.storage<Parent>();
    (void)m_ecs.registry.storage<Children>();
    (void)m_ecs.registry.storage<PrefabRef>();

    EnableHierarchySignalTracking(m_ecs.registry);
    m_internal_connections.Add(m_ecs.registry.on_construct<Parent>().connect<&MarkHierarchyDirty>());
    m_internal_connections.Add(m_ecs.registry.on_update<Parent>().connect<&MarkHierarchyDirty>());
    m_internal_connections.Add(m_ecs.registry.on_destroy<Parent>().connect<&MarkHierarchyDirty>());
    m_internal_connections.Add(m_ecs.registry.on_destroy<Children>().connect<&UnlinkHierarchyChild>());
    m_internal_connections.Add(m_ecs.registry.on_destroy<entt::entity>().connect<&SimWorld::OnEntityDestroyed>(*this));
}

SimWorld::~SimWorld() {
    m_internal_connections.DisconnectAll();
}

void SimWorld::Tick(f64 dt) {
    ENGINE_PROFILE_ZONE_NAMED("sim_world_tick");
    m_execution.scheduler.Tick(m_ecs.registry, dt, &Events());
}

void SimWorld::BeginFrame(f64 dt, bool decommit_excess) {
    m_services.memory.BeginFrame(decommit_excess);
    m_services.event_bus.Trigger<FrameBeginEvent>(FrameBeginEvent{m_services.memory.FrameBuffers().FrameIndex(), dt});
}

void SimWorld::EndFrame() {
    m_services.event_bus.Trigger<FrameEndEvent>(FrameEndEvent{m_services.memory.FrameBuffers().FrameIndex(),
                                                              m_services.memory.FrameBuffers().Current().Used()});
}

void SimWorld::ResetScene(StrView scene_name, bool decommit_excess) {
    m_services.memory.ResetScene(decommit_excess);
    m_services.event_bus.Trigger<SceneResetEvent>(
        SceneResetEvent{Str(scene_name), m_services.memory.SceneGeneration(), decommit_excess});
}

void SimWorld::OnEntityDestroyed(entt::registry&, entt::entity entity) {
    m_ecs.relations.OnEntityDestroyed(entity);
    m_ecs.dynamic_storage.OnEntityDestroyed(entity);
}

} // namespace sim
