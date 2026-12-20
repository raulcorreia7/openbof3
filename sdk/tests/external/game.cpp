#include <openbof3/sdk/game_api.h>

#include <cstdint>
#include <cstdio>

namespace {

bool load_game(const EngineServices* services, bool is_reload) {
    return engine_validate_services_abi(services) && !is_reload && services->frame_index != nullptr;
}

void tick_game(const EngineServices* services, double dt) {
    if (dt > 0.0 && services->frame_index(services->host) == 1) {
        std::puts("external cpp game tick");
    }
}

constexpr GameModuleApi kGame{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<std::uint32_t>(sizeof(GameModuleApi)),
    0u,
    0u,
    "external.cpp.tc",
    "1.0.0",
    &load_game,
    nullptr,
    nullptr,
    &tick_game,
    nullptr,
    nullptr,
    nullptr,
};

} // namespace

extern "C" {
#ifdef _WIN32
__declspec(dllexport)
#endif
const GameModuleApi*
engine_game_module_get_api(void) {
    return &kGame;
}
}
