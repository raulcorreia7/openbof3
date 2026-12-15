#pragma once

/* Public pure-C engine <-> game contract header (sdk/core). */

#include <engine/sim/game_api_abi.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OPENBOF3_CONTRACT_ABI_VERSION ENGINE_CONTRACT_ABI_VERSION
#define OPENBOF3_GAME_MODULE_SYMBOL "openbof3_game_module_get_api"

#ifdef __cplusplus
}
#endif
