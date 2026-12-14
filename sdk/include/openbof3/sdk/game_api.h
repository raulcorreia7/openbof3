#pragma once

/* OpenBOF3 public pure-C Game-Module ABI (shared identically by games and community modules). */

#include <engine/sim/game_api_abi.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OPENBOF3_GAME_API_VERSION ENGINE_GAME_API_VERSION
#define OPENBOF3_GAME_API_SYMBOL "openbof3_game_get_api"

/* Exported entry point implemented by every dynamic or static OpenBOF3 game module. */
const GameApiV1* openbof3_game_get_api(void);

#ifdef __cplusplus
}
#endif
