#pragma once

/* Engine public pure-C Game-Module ABI for dynamic and static modules.
 *
 * GameHost resolves engine_game_module_get_api (ENGINE_GAME_MODULE_SYMBOL),
 * the flat versioned contract (GameModuleApi <-> EngineServices) across the
 * module boundary.
 */

#include <engine/sim/game_api_abi.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Annotate the single entry point a module implements; on Windows this emits
 * the one dllexport, while other entry declarations stay unexported. */
#if defined(_WIN32) || defined(__CYGWIN__)
  #define ENGINE_GAME_MODULE_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
  #define ENGINE_GAME_MODULE_EXPORT __attribute__((visibility("default")))
#else
  #define ENGINE_GAME_MODULE_EXPORT
#endif

/* Entry declarations stay visible when modules build with hidden visibility. */
#if defined(__GNUC__) || defined(__clang__)
  #define ENGINE_GAME_MODULE_VISIBLE __attribute__((visibility("default")))
#else
  #define ENGINE_GAME_MODULE_VISIBLE
#endif

/* Define ENGINE_IMPLEMENT_GAME_MODULE before including this header in the
 * implementation unit. Windows requires the first declaration to carry
 * dllexport. Other users only declare the entry for lookup. */
#if defined(ENGINE_IMPLEMENT_GAME_MODULE)
ENGINE_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void);
#else
ENGINE_GAME_MODULE_VISIBLE const GameModuleApi* engine_game_module_get_api(void);
#endif

#ifdef __cplusplus
}
#endif
