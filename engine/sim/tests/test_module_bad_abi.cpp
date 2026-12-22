#include <engine/sim/game_api_abi.h>
#include <foundation/base/scalars.hpp>

namespace {

const GameModuleApi kBadAbiModule{
    ENGINE_CONTRACT_ABI_VERSION + 77u,
    static_cast<foundation::scalars::u32>(sizeof(GameModuleApi)),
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
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameModuleApi* engine_game_module_get_api(void) {
    return &kBadAbiModule;
}
}
