#pragma once

// Descriptor types for the generated mod hook table (games/bof3/mod_hook_table.h)
// plus live dispatch bridge connecting bof3-decomp hooks to OpenBOF3's sim::LuauHost
// and bof3::core::RulePipelines (zero-LSB bypass under --vanilla).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"

#include <cstdarg>
#include <span>

#define MOD_HOOK_MAX_ARGS 8
#define MOD_HOOK_NO_ARG 0xFFu

#define MOD_HOOK_VALUE 0u
#define MOD_HOOK_EVENT 1u
#define MOD_HOOK_FIX 2u
#define MOD_HOOK_FEATURE 3u
#define MOD_HOOK_FUNC 4u

#define MOD_TIER_STABLE 0u
#define MOD_TIER_EXPERIMENTAL 1u
#define MOD_TIER_INTERNAL 2u

#define MOD_APPLY_BOOT 0u
#define MOD_APPLY_AREA_LOAD 1u

#define MOD_ARG_INT 0u
#define MOD_ARG_BOOL 1u
#define MOD_ARG_SOURCE 2u
#define MOD_ARG_STAT 3u
#define MOD_ARG_BATTLER 4u
#define MOD_ARG_CHARACTER 5u
#define MOD_ARG_CATEGORY 6u
#define MOD_ARG_ITEM 7u
#define MOD_ARG_ABILITY 8u
#define MOD_ARG_ELEMENT 9u
#define MOD_ARG_ENEMY_TYPE 10u
#define MOD_ARG_MASTER 11u
#define MOD_ARG_AREA 12u
#define MOD_ARG_FLAG 13u
#define MOD_ARG_FLAGS 14u
#define MOD_ARG_OPCODE 15u
#define MOD_ARG_TRACK 16u

extern "C" {

typedef struct ModHook {
    const char* api;
    const char* args[MOD_HOOK_MAX_ARGS];
    i64 range_min;
    i64 range_max;
    u16 id;
    u16 since;
    u8 kind;
    u8 tier;
    u8 cancel;
    u8 has_range;
    u8 argc;
    u8 range_max_arg;
    u8 arg_types[MOD_HOOK_MAX_ARGS];
} ModHook;

typedef struct ModTable {
    const char* api;
    const char* symbol;
    u16 id;
    u8 apply;
} ModTable;

typedef struct ModCap {
    const char* key;
    i64 default_value;
} ModCap;

typedef void (*ModOverlayFn)(void);

} // extern "C"

namespace core::memory {
class Arena;
} // namespace core::memory

namespace sim {
class LuauHost;
class RulePipelineRegistry;
} // namespace sim

namespace bof3::bridge {

using ::core::i32;
using ::core::i64;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

struct ModHookRange {
    i64 low = 0;
    i64 high = 0;
};

struct ModHostBinding {
    sim::LuauHost* luau = nullptr;
    sim::RulePipelineRegistry* rules = nullptr;
    ::core::memory::Arena* frame_arena = nullptr;
    bool vanilla = false;
    EnhancementPolicy policy = kEnhancedPolicy;
};

[[nodiscard]] const ModHook* FindModHook(i32 id) noexcept;
[[nodiscard]] const ModHook* FindModFunc(i32 id) noexcept;
[[nodiscard]] const ModHook* FindModFix(i32 id) noexcept;
[[nodiscard]] const ModHook* FindModFeature(i32 id) noexcept;
[[nodiscard]] ModHookRange ResolveModHookRange(const ModHook& hook, std::span<const i64> args) noexcept;
[[nodiscard]] bool UnpackModHookArgs(const ModHook& hook, std::va_list args, std::span<i64> out,
                                     u8* out_count = nullptr) noexcept;

// Connects OpenBOF3's live LuauHost + RulePipelineRegistry to decomp hook dispatch.
void BindModHost(const ModHostBinding& binding) noexcept;
void ClearModHost() noexcept;
[[nodiscard]] ModHostBinding ActiveModHost() noexcept;

// Registers bof3_game.* live modding API helpers onto the active LuauHost.
void RegisterBof3GameLuauApi(sim::LuauHost& luau);

// Applies generated toggle defaults and evaluates RulePipelines / Luau hooks.
void ApplyModToggles() noexcept;
[[nodiscard]] i64 DispatchModValue(i32 id, i64 value, std::va_list context) noexcept;
[[nodiscard]] i32 DispatchModEvent(i32 id, std::va_list context) noexcept;
[[nodiscard]] i64 DispatchModCap(StrView key, i64 default_value) noexcept;

// Translates decomp hook API strings (e.g. "battle.crit_chance") to RulePipeline IDs.
[[nodiscard]] StrView RulePipelineForHookApi(StrView api) noexcept;

} // namespace bof3::bridge
