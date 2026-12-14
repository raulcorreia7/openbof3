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
    scheduler_.tick(registry_, dt, &events_);
}

void SimWorld::on_entity_destroyed(entt::registry&, entt::entity entity) {
    relations_.on_entity_destroyed(entity);
    dynamic_storage_.on_entity_destroyed(entity);
}

} // namespace engine::sim
