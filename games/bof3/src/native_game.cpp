#include <openbof/sdk/game_api.hpp>

#include "runtime.hpp"

#include <entt/entity/registry.hpp>

namespace {

using namespace sim;
using namespace core;

auto& Context(const EngineApi* api) {
    return static_cast<entt::registry*>(api->registry)->ctx();
}

bool OnLoad(const EngineApi* api, bool reload) {
    if (api == nullptr || api->registry == nullptr) return false;
    BindGameMetaContext(api);
    auto& ctx = Context(api);
    auto* bridge = ctx.find<HostBridge>();
    if (!bridge) return false;
    if (bridge->content.data && bridge->content.schema != bof3::GameContent::kSchema) {
        bridge->frame.status_banner = "Incompatible content package";
        return false;
    }
    auto& runtime = ctx.emplace<bof3::Runtime>(*bridge);
    runtime.Start(reload);
    if (auto* world = static_cast<SimWorld*>(api->world)) runtime.BindRender(world->EventsBus());
    return true;
}

void OnUnload(const EngineApi* api, bool reload) {
    if (api == nullptr || api->registry == nullptr) return;
    auto& ctx = Context(api);
    if (auto* runtime = ctx.find<bof3::Runtime>()) {
        if (reload) runtime->Suspend();
        ctx.erase<bof3::Runtime>();
    }
}

void OnTick(const EngineApi* api, f64 dt) {
    if (api == nullptr || api->registry == nullptr) return;
    if (auto* runtime = Context(api).find<bof3::Runtime>()) {
        runtime->Tick(dt);
    }
}

const GameApi kBof3Api{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "bof3.base", &OnLoad, &OnUnload, &OnTick,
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
