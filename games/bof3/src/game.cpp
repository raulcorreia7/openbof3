#include <openbof3/sdk/game_api.hpp>

#include "runtime.hpp"

#include <entt/entity/registry.hpp>

namespace {

using namespace engine::sim;
using namespace engine::types;

auto& context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

bool on_load(const EngineApi* api, bool reload) {
    if (api == nullptr || api->registry == nullptr) return false;
    bind_game_meta_context(api);
    auto& ctx = context(api);
    auto* bridge = ctx.find<HostBridge>();
    if (!bridge) return false;
    if (bridge->content.data && bridge->content.schema != bof3::GameContent::schema) {
        bridge->frame.status_banner = "Incompatible content package";
        return false;
    }
    auto& runtime = ctx.emplace<bof3::Runtime>(*bridge);
    runtime.start(reload);
    if (auto* world = static_cast<SimWorld*>(api->world)) {
        auto conn = world->event_bus().connect<RenderExtractEvent, &bof3::Runtime::on_render_extract>(runtime);
        track_game_connection(api, entt::scoped_connection{conn});
    }
    return true;
}

void on_unload(const EngineApi* api, bool reload) {
    if (api == nullptr || api->registry == nullptr) return;
    auto& ctx = context(api);
    if (auto* runtime = ctx.find<bof3::Runtime>()) {
        if (auto* world = static_cast<SimWorld*>(api->world)) {
            world->event_bus().disconnect<RenderExtractEvent, &bof3::Runtime::on_render_extract>(*runtime);
        }
        if (reload) runtime->suspend();
        ctx.erase<bof3::Runtime>();
    }
}

void on_tick(const EngineApi* api, f64 dt) {
    if (api == nullptr || api->registry == nullptr) return;
    if (auto* runtime = context(api).find<bof3::Runtime>()) {
        runtime->tick(dt);
    }
}

const GameApi kBof3Api{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "bof3.base", &on_load, &on_unload, &on_tick,
};

} // namespace

extern "C" {

const GameApi* engine_game_get_api(void) {
    return &kBof3Api;
}

const GameApi* openbof3_game_get_api(void) {
    return &kBof3Api;
}

} // extern "C"
