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

/* Annotate the single entry point a module implements; on Windows this emits
 * the one dllexport, while other entry declarations stay unexported. */
#if defined(_WIN32) || defined(__CYGWIN__)
  #define OPENBOF3_GAME_MODULE_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
  #define OPENBOF3_GAME_MODULE_EXPORT __attribute__((visibility("default")))
#else
  #define OPENBOF3_GAME_MODULE_EXPORT
#endif

/* Entry declarations stay visible when modules build with hidden visibility. */
#if defined(__GNUC__) || defined(__clang__)
  #define OPENBOF3_GAME_MODULE_VISIBLE __attribute__((visibility("default")))
#else
  #define OPENBOF3_GAME_MODULE_VISIBLE
#endif

/* Define OPENBOF3_IMPLEMENT_GAME_MODULE before including this header in the
 * implementation unit. Windows requires the first declaration to carry
 * dllexport. Other users only declare the entry for lookup. */
#if defined(OPENBOF3_IMPLEMENT_GAME_MODULE)
OPENBOF3_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void);
#else
OPENBOF3_GAME_MODULE_VISIBLE const GameModuleApi* engine_game_module_get_api(void);
#endif

/* Legacy shared-registry contract: host and module share the host-owned
 * SimWorld registry and must use compatible C++/EnTT builds. GameHost falls
 * back to engine_game_get_api when no flat module entry point is exported. */
OPENBOF3_GAME_MODULE_VISIBLE const GameApi* engine_game_get_api(void);

/* Legacy shared-registry alias retained for existing modules. */
OPENBOF3_GAME_MODULE_VISIBLE const GameApi* openbof3_game_get_api(void);

#ifdef __cplusplus
}
#endif
