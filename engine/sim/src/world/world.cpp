#include <engine/core/profile.hpp>
#include <engine/sim/world.hpp>

namespace engine::sim {

SimWorld::SimWorld() : reflection_(meta_ctx_) {
    // Ensure core engine POD component pools are instantiated in libengine_sim.
    (void)registry_.storage<Transform>();
    (void)registry_.storage<PrevTransform>();
    (void)registry_.storage<WorldTransform>();
    (void)registry_.storage<Teleported>();
    (void)registry_.storage<Name>();
    (void)registry_.storage<Parent>();
    (void)registry_.storage<Children>();
    (void)registry_.storage<PrefabRef>();

    internal_connections_.add(registry_.on_destroy<entt::entity>().connect<&SimWorld::on_entity_destroyed>(*this));
}

SimWorld::~SimWorld() {
    internal_connections_.disconnect_all();
}

void SimWorld::tick(f64 dt) {
    ENGINE_PROFILE_ZONE_NAMED("sim_world_tick");
    scheduler_.tick(registry_, dt, &events());
}

void SimWorld::begin_frame(f64 dt, bool decommit_excess) {
    memory_.begin_frame(decommit_excess);
    event_bus_.trigger<FrameBeginEvent>(FrameBeginEvent{memory_.frame_arena().frame_index(), dt});
}

void SimWorld::end_frame() {
    event_bus_.trigger<FrameEndEvent>(
        FrameEndEvent{memory_.frame_arena().frame_index(), memory_.frame_arena().current().used()});
}

void SimWorld::reset_scene(StrView scene_name, bool decommit_excess) {
    memory_.reset_scene(decommit_excess);
    event_bus_.trigger<SceneResetEvent>(SceneResetEvent{Str(scene_name), memory_.scene_generation(), decommit_excess});
}

void SimWorld::on_entity_destroyed(entt::registry&, entt::entity entity) {
    relations_.on_entity_destroyed(entity);
    dynamic_storage_.on_entity_destroyed(entity);
}

} // namespace engine::sim
