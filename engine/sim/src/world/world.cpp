#include <engine/base/profile.hpp>
#include <engine/sim/world.hpp>

namespace sim {

SimWorld::SimWorld() {
    // Ensure engine POD component pools are instantiated in libengine_sim.
    (void)ecs_.registry.storage<Transform>();
    (void)ecs_.registry.storage<PrevTransform>();
    (void)ecs_.registry.storage<WorldTransform>();
    (void)ecs_.registry.storage<Teleported>();
    (void)ecs_.registry.storage<Name>();
    (void)ecs_.registry.storage<Parent>();
    (void)ecs_.registry.storage<Children>();
    (void)ecs_.registry.storage<PrefabRef>();

    enable_hierarchy_signal_tracking(ecs_.registry);
    internal_connections_.add(ecs_.registry.on_construct<Parent>().connect<&mark_hierarchy_dirty>());
    internal_connections_.add(ecs_.registry.on_update<Parent>().connect<&mark_hierarchy_dirty>());
    internal_connections_.add(ecs_.registry.on_destroy<Parent>().connect<&mark_hierarchy_dirty>());
    internal_connections_.add(ecs_.registry.on_destroy<Children>().connect<&unlink_hierarchy_child>());
    internal_connections_.add(ecs_.registry.on_destroy<entt::entity>().connect<&SimWorld::on_entity_destroyed>(*this));
}

SimWorld::~SimWorld() {
    internal_connections_.disconnect_all();
}

void SimWorld::tick(f64 dt) {
    ENGINE_PROFILE_ZONE_NAMED("sim_world_tick");
    execution_.scheduler.tick(ecs_.registry, dt, &events());
}

void SimWorld::begin_frame(f64 dt, bool decommit_excess) {
    services_.memory.begin_frame(decommit_excess);
    services_.event_bus.trigger<FrameBeginEvent>(FrameBeginEvent{services_.memory.frame_arena().frame_index(), dt});
}

void SimWorld::end_frame() {
    services_.event_bus.trigger<FrameEndEvent>(
        FrameEndEvent{services_.memory.frame_arena().frame_index(), services_.memory.frame_arena().current().used()});
}

void SimWorld::reset_scene(StrView scene_name, bool decommit_excess) {
    services_.memory.reset_scene(decommit_excess);
    services_.event_bus.trigger<SceneResetEvent>(
        SceneResetEvent{Str(scene_name), services_.memory.scene_generation(), decommit_excess});
}

void SimWorld::on_entity_destroyed(entt::registry&, entt::entity entity) {
    ecs_.relations.on_entity_destroyed(entity);
    ecs_.dynamic_storage.on_entity_destroyed(entity);
}

} // namespace sim
