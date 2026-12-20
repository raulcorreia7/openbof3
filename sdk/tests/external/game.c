#include <openbof3/sdk/game_api.h>

#include <stdio.h>

static bool load_game(const EngineServices* services, bool is_reload) {
    return engine_validate_services_abi(services) && !is_reload && services->frame_index != NULL;
}

static void tick_game(const EngineServices* services, double dt) {
    if (dt > 0 && services->frame_index(services->host) == 1) {
        puts("external game tick");
    }
}

#ifdef _WIN32
__declspec(dllexport)
#endif
const GameModuleApi*
engine_game_module_get_api(void) {
    static const GameModuleApi game = {
        .abi_version = ENGINE_CONTRACT_ABI_VERSION,
        .struct_size = sizeof(GameModuleApi),
        .game_id = "external.tc",
        .game_version = "1.0.0",
        .on_load = load_game,
        .on_tick = tick_game,
    };
    return &game;
}
