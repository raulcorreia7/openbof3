#define ENGINE_IMPLEMENT_GAME_MODULE
#include <engine/core/scalars.hpp>

#include <sdk/game_api.h>

namespace {

const GameModuleApi kBadAbiModule{
    ENGINE_CONTRACT_ABI_VERSION + 77u,
    static_cast<core::u32>(sizeof(GameModuleApi)),
    1u,
    ENGINE_GAME_MODULE_FLAG_NONE,
    "contract.module.bad_abi",
    "99.0.0",
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

} // namespace

extern "C" {
ENGINE_GAME_MODULE_EXPORT
const GameModuleApi* engine_game_module_get_api(void) {
    return &kBadAbiModule;
}
}
