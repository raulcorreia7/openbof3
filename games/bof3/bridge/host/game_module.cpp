#define ENGINE_IMPLEMENT_GAME_MODULE
#include "games/bof3/bridge/host/decomp_module_host.hpp"

#include <sdk/contract.hpp>
#include <sdk/game_api.h>

extern "C" ENGINE_GAME_MODULE_EXPORT const sdk::GameModuleContract* engine_game_module_get_api(void) {
    return bof3::bridge::DecompGameHost::GetModuleApi();
}
