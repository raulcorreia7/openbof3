#pragma once

/* OpenBOF3 public pure-C Game-Module ABI for dynamic and static modules.
 *
 * GameHost auto-negotiates entry symbols in this order:
 *   1. engine_game_module_get_api (ENGINE_GAME_MODULE_SYMBOL): flat versioned
 *      contract (GameModuleApi <-> EngineServices) across the module boundary.
 *   2. engine_game_get_api: legacy shared-registry contract (GameApi <->
 *      EngineApi), which requires compatible C++/EnTT layouts on both sides.
 */

#include <engine/sim/game_api_abi.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OPENBOF3_GAME_API_VERSION ENGINE_GAME_API_VERSION
#define OPENBOF3_GAME_API_SYMBOL "openbof3_game_get_api"
#define OPENBOF3_GAME_MODULE_SYMBOL ENGINE_GAME_MODULE_SYMBOL

/* Flat versioned pure-C ABI entry point loaded first by GameHost. */
const GameModuleApi* engine_game_module_get_api(void);

/* Legacy shared-registry contract: host and module share the host-owned
 * SimWorld registry and must use compatible C++/EnTT builds. GameHost falls
 * back to engine_game_get_api when no flat module entry point is exported. */
const GameApi* engine_game_get_api(void);

/* Legacy shared-registry alias retained for existing modules. */
const GameApi* openbof3_game_get_api(void);

#ifdef __cplusplus
}
#endif
