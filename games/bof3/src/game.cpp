#include <openbof3/sdk/game_api.hpp>

#include "adventure.hpp"

namespace {
using namespace engine::sim;
using namespace engine::types;

auto& context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

bool on_load(const EngineApi* api, bool reload) {
    bind_game_meta_context(api);
    auto& ctx = context(api);
    auto* bridge = ctx.find<HostBridge>();
    if (!bridge) return false;
    if (bridge->content.data && bridge->content.schema != bof3::GameContent::schema) {
        bridge->frame.status_banner = "Incompatible content package";
        return false;
    }
    auto& adv = ctx.emplace<bof3::Adventure>(*bridge);
    if (!adv.start(reload)) {
        ctx.erase<bof3::Adventure>();
        return false;
    }
    if (auto* world = static_cast<SimWorld*>(api->world)) {
        auto conn = world->event_bus().connect<RenderExtractEvent, &bof3::Adventure::on_render_extract>(adv);
        track_game_connection(api, entt::scoped_connection{conn});
    }
    return true;
}

void on_unload(const EngineApi* api, bool reload) {
    auto& ctx = context(api);
    if (auto* game = ctx.find<bof3::Adventure>()) {
        if (auto* world = static_cast<SimWorld*>(api->world)) {
            world->event_bus().disconnect<RenderExtractEvent, &bof3::Adventure::on_render_extract>(*game);
        }
        if (reload) game->suspend();
        ctx.erase<bof3::Adventure>();
    }
}

void on_tick(const EngineApi* api, f64 dt) {
    if (auto* game = context(api).find<bof3::Adventure>()) game->tick(static_cast<f32>(dt));
}

const GameApi game_api{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "bof3.base", &on_load, &on_unload, &on_tick};
} // namespace

extern "C" const GameApi* engine_game_get_api() {
    return &game_api;
}
extern "C" const GameApi* openbof3_game_get_api() {
    return &game_api;
}
