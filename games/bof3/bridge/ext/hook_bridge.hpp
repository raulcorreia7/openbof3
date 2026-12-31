#pragma once

// Unified hook registry and Port_* extern "C" bridge for bof3-decomp.
// Dispatches value/event/func/toggle/table/cap/overlay/opcode hooks to ModHookBridge
// (OpenBOF3 LuauHost + RulePipelines), TextI18nBridge (core::i18n::LocalizationCatalog),
// and UI suppression (HOOK_UI_SUPPRESS -> EngineUI::get_replaced_ui_screens_mask).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/host/port.h"

#include <cstdarg>
#include <functional>
#include <span>

namespace bof3::bridge {

using ::core::i32;
using ::core::i64;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr i32 kMaxHookFixId = 64;
inline constexpr i32 kMaxHookFeatureId = 64;
inline constexpr i32 kMaxHookFuncId = 64;
inline constexpr i32 kMaxScriptOpcode = 256;
inline constexpr i32 kHookFixItemRollback = 0;

// Matches client::UiScreenBit bits 0..11 across engine/client/ui/overlay_host.hpp.
enum class UiScreenId : u32 {
    FieldHud = 0u,
    BattleHud = 1u,
    CampMenu = 2u,
    Dialogue = 3u,
    Shop = 4u,
    Title = 5u,
    Settings = 6u,
    WorldMap = 7u,
    Fishing = 8u,
    FairyVillage = 9u,
    SaveBrowser = 10u,
    ModWidgets = 11u,
};

enum class HookToggleDomain : u8 {
    Fix = 0,
    Feature = 1,
};

enum class HookToggleLayer : u8 {
    User = 0,
    Mod = 1,
};

enum class HookSlot : u8 {
    Gameplay = 0,
    Observer = 1,
    Mod = 2,
    Count = 3,
};

using HookValueFn = i64 (*)(i32 id, i64 value, std::va_list context);
using HookEventFn = i32 (*)(i32 id, std::va_list context);
using HookFuncFn = i32 (*)(i32 id, i32* out_ret, std::va_list args);
using HookTableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using HookCapFn = i64 (*)(const char* name, i64 default_val);
using HookOverlayFn = PortOverlayFn;
using HookOverlayDispatchFn = HookOverlayFn (*)(i32 overlay_id, HookOverlayFn fn);
using HookScriptOpcodeFn = i32 (*)(void* ctx, i32 op);
using HookEmiLoadEntryFn = i32 (*)(u32 load_arg, u32 first_word, u32 bytes_left);

struct HookLifecycleCallbacks {
    bool (*play_logo_movie)() = nullptr;
    void (*on_frame_boundary)() = nullptr;
    void (*set_resume_site)(u8 site) = nullptr;
    void (*on_field_camera)(const Bof3FieldCamera& pose) = nullptr;
    void (*reset_field_camera)() = nullptr;
    void (*on_panorama)() = nullptr;
    i32 (*viewport_left)() = nullptr;
    i32 (*viewport_right)() = nullptr;
    i32 (*ring_inset)(i32 inset) = nullptr;
    i32 (*world_map_cloud_depth)(i32 otz, i32 cue) = nullptr;
    void (*begin_field_decal)(const void* cell, u32 scroll, u32 drift) = nullptr;
    void (*begin_field_model)(const void* owner) = nullptr;
    void (*begin_field_sprite)(const void* actor) = nullptr;
    void (*end_field_draw)() = nullptr;
    void (*ui_panel_begin)() = nullptr;
    void (*ui_panel_end)() = nullptr;
    void (*fixed_enemy_card)(i32* x, i32* y) = nullptr;
    i32 (*wrap_party_panel)(::core::i16* x, ::core::i16* y, ::core::i16* last_x, ::core::i16* last_y) = nullptr;
};

struct HookSystem {
    static void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept;
    [[nodiscard]] static const EnhancementPolicy& Policy() noexcept;
    static void SetVanillaMode(bool vanilla) noexcept;
    [[nodiscard]] static bool IsVanillaMode() noexcept;
    static void ResetAll() noexcept;

    // UI single-authority suppression synced from EngineUI::get_replaced_ui_screens_mask.
    static void SetReplacedUiScreensMask(u32 mask) noexcept;
    [[nodiscard]] static u32 ReplacedUiScreensMask() noexcept;
    static void SetScreenReplacementReady(UiScreenId screen, bool ready) noexcept;
    [[nodiscard]] static u32 ReadyReplacementScreensMask() noexcept;
    [[nodiscard]] static bool ShouldSuppressUiScreen(i32 screen_id) noexcept;
    [[nodiscard]] static bool ShouldSuppressUiScreen(UiScreenId screen) noexcept;
    // True when a visible replaced document UI screen with complete live bindings owns native PS1 GFX_LAYER_UI.
    [[nodiscard]] static bool ShouldSuppressNativeUiLayer(u32 mask) noexcept;

    static void SetToggle(HookToggleDomain domain, HookToggleLayer layer, i32 id, bool enabled) noexcept;
    [[nodiscard]] static bool IsToggleEnabled(HookToggleDomain domain, i32 id) noexcept;
    static void ClearToggles(HookToggleDomain domain) noexcept;
    static void ClearModToggles() noexcept;

    static void BindSlot(HookSlot slot, HookValueFn value, HookEventFn event) noexcept;
    static void UnbindSlot(HookSlot slot) noexcept;
    static void BindFunc(i32 func_id, HookFuncFn fn) noexcept;
    static void ClearFuncs() noexcept;

    struct TableBases {
        static void Set(StrView name, void* base) noexcept;
        static void Clear(StrView name) noexcept;
        static void ClearAll() noexcept;
        static void BindResolver(HookTableBaseFn fn) noexcept;
        [[nodiscard]] static void* Find(StrView name) noexcept;
        [[nodiscard]] static bool HasAny() noexcept;
    };

    struct TableCounts {
        static void Set(StrView name, u32 count) noexcept;
        static void Clear(StrView name) noexcept;
        static void ClearAll() noexcept;
        [[nodiscard]] static u32 Get(StrView name, u32 default_count) noexcept;
        [[nodiscard]] static bool Has(StrView name) noexcept;
    };

    struct Caps {
        static void Set(StrView name, i64 value) noexcept;
        static void Clear(StrView name) noexcept;
        static void ClearAll() noexcept;
        static void BindResolver(HookCapFn fn) noexcept;
        [[nodiscard]] static i64 Get(StrView name, i64 default_val) noexcept;
        [[nodiscard]] static bool HasAny() noexcept;
    };

    static void BindOverlayDispatch(HookOverlayDispatchFn fn) noexcept;
    static void ClearOverlays() noexcept;
    static void BindScriptOpcode(i32 op, HookScriptOpcodeFn fn) noexcept;
    static void BindScriptOpcodeFallback(HookScriptOpcodeFn fn) noexcept;
    static void ClearScriptOpcodes() noexcept;
    static void BindEmiLoadEntry(HookEmiLoadEntryFn fn) noexcept;
    [[nodiscard]] static HookEmiLoadEntryFn EmiLoadEntryHook() noexcept;
    static void ClearEmiLoadEntry() noexcept;
    static void ClearBattleSpawn() noexcept;

    static void SetLifecycleCallbacks(const HookLifecycleCallbacks& callbacks) noexcept;
    [[nodiscard]] static const HookLifecycleCallbacks& LifecycleCallbacks() noexcept;
};

} // namespace bof3::bridge
