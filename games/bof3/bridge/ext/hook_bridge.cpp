#include "games/bof3/bridge/ext/hook_bridge.hpp"

#include <engine/core/log/log.hpp>
#include <engine/core/memory/string_map.hpp>

#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"
#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "gpu/video.h"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <format>
#include <limits>
#include <utility>

extern "C" {
#include <hooks/mods/ids.h>
}

static_assert(bof3::bridge::kHookFixItemRollback == HOOK_FIX_ITEM_ROLLBACK);

namespace bof3::bridge {
namespace {

constexpr usize kHookSlotCount = static_cast<usize>(HookSlot::Count);
constexpr std::array<usize, kHookSlotCount> kDispatchOrder{{
    static_cast<usize>(HookSlot::Mod),
    static_cast<usize>(HookSlot::Gameplay),
    static_cast<usize>(HookSlot::Observer),
}};

struct ToggleMaskState {
    u64 user_mask = 0u;
    u64 mod_set_mask = 0u;
    u64 mod_val_mask = 0u;

    [[nodiscard]] static constexpr u64 Bit(i32 id, i32 max_id) noexcept {
        return (id >= 0 && id < max_id) ? (u64{1u} << static_cast<u32>(id)) : 0u;
    }

    void Set(HookToggleLayer layer, i32 id, i32 max_id, bool enabled) noexcept {
        const u64 bit = Bit(id, max_id);
        if (bit == 0u) return;
        if (layer == HookToggleLayer::User) {
            user_mask = enabled ? (user_mask | bit) : (user_mask & ~bit);
            return;
        }
        mod_set_mask |= bit;
        mod_val_mask = enabled ? (mod_val_mask | bit) : (mod_val_mask & ~bit);
    }

    void ClearAll() noexcept {
        user_mask = 0u;
        mod_set_mask = 0u;
        mod_val_mask = 0u;
    }

    void ClearMod() noexcept {
        mod_set_mask = 0u;
        mod_val_mask = 0u;
    }

    [[nodiscard]] bool Test(i32 id, i32 max_id) const noexcept {
        const u64 bit = Bit(id, max_id);
        if (bit == 0u) return false;
        const u64 effective = (user_mask & ~mod_set_mask) | (mod_val_mask & mod_set_mask);
        return (effective & bit) != 0u;
    }
};

struct BattleSpawnBinding {
    PortBattleInitEnemyFn spawn_enemy = nullptr;
    u8* enemy_count = nullptr;
    u8* living_count = nullptr;
    u32 max_slots = 0u;
};

struct HookRegistry {
    EnhancementPolicy policy = kEnhancedPolicy;
    u32 replaced_ui_screens_mask = 0u;
    u32 ready_replacement_screens_mask = (u32{1u} << static_cast<u32>(UiScreenId::BattleHud));
    ToggleMaskState fixes{};
    ToggleMaskState features{};
    std::array<HookValueFn, kHookSlotCount> values{};
    std::array<HookEventFn, kHookSlotCount> events{};
    std::array<HookFuncFn, static_cast<usize>(kMaxHookFuncId)> funcs{};
    std::array<bool, static_cast<usize>(kMaxHookFuncId)> in_func{};
    HookTableBaseFn table_base_resolver = nullptr;
    HookCapFn cap_resolver = nullptr;
    HookOverlayDispatchFn overlay_dispatch = nullptr;
    HookScriptOpcodeFn script_opcode_fallback = nullptr;
    std::array<HookScriptOpcodeFn, static_cast<usize>(kMaxScriptOpcode)> script_opcodes{};
    HookEmiLoadEntryFn emi_load_entry = nullptr;
    BattleSpawnBinding battle_spawn{};
    HookLifecycleCallbacks lifecycle{};
    u32 last_camera_frame = 0u;
    bool has_camera_frame = false;

    [[nodiscard]] ToggleMaskState& Toggles(HookToggleDomain domain) noexcept {
        return domain == HookToggleDomain::Fix ? fixes : features;
    }
};

constinit HookRegistry s_registry{};

// Allocate mod tables on first use, after the host has entered runtime initialization.
struct HookTables {
    ::core::StringMap<void*> table_bases{};
    ::core::StringMap<u32> table_counts{};
    ::core::StringMap<i64> caps{};
};

HookTables& ModTables() {
    static HookTables tables;
    return tables;
}

void ClearResolvedTable(auto& entries, auto& resolver) noexcept {
    entries.clear();
    resolver = nullptr;
}

[[nodiscard]] i32 MaxToggleId(HookToggleDomain domain) noexcept {
    return domain == HookToggleDomain::Fix ? kMaxHookFixId : kMaxHookFeatureId;
}

[[nodiscard]] i64 ApplyScaledEnemyStat(i64 value, const EnemyScaleSpec& spec, i32 stat_kind) noexcept {
    switch (stat_kind) {
    case STAT_HP:
        return ApplyStatScale(value, spec.hp);
    case STAT_AP:
        return ApplyStatScale(value, spec.ap);
    case STAT_POWER:
        return ApplyStatScale(value, spec.power);
    case STAT_DEFENSE:
        return ApplyStatScale(value, spec.defense);
    case STAT_AGILITY:
        return ApplyStatScale(value, spec.agility);
    case STAT_INTELLIGENCE:
        return ApplyStatScale(value, spec.intelligence);
    default:
        return value;
    }
}

[[nodiscard]] i64 ApplyExtendedEnemyScale(i32 id, i64 value, std::va_list context) noexcept {
    if (!s_registry.policy.extended_limits ||
        (id != HOOK_ENEMY_LEVEL && id != HOOK_ENEMY_STAT && id != HOOK_ENEMY_EXP)) {
        return value;
    }
    const auto& ext = ActiveExtendedState();
    if (ext.EnemyScales().empty() && ext.GlobalEnemyScale() == nullptr) return value;
    (void)va_arg(context, int); // slot
    const i32 enemy_index = va_arg(context, int);
    if (enemy_index < 0) return value;
    const auto enemy_id = static_cast<u32>(enemy_index);
    const EnemyScaleSpec* spec = ext.FindEnemyScale(enemy_id);
    if (spec == nullptr) return value;
    if (id == HOOK_ENEMY_LEVEL) return ApplyStatScale(value, spec->level);
    if (id == HOOK_ENEMY_EXP) return ext.ScaleEnemyExp(enemy_id, value);
    return ApplyScaledEnemyStat(value, *spec, va_arg(context, int));
}

void PollPendingBattleSpawns() noexcept {
    const auto& sp = s_registry.battle_spawn;
    if (!s_registry.policy.mod_hooks || sp.spawn_enemy == nullptr || sp.enemy_count == nullptr ||
        sp.living_count == nullptr) {
        return;
    }
    auto& ext = ActiveExtendedState();
    EnemySpawnRequest req{};
    while (!ext.PendingSpawns().empty()) {
        const u32 current = *sp.enemy_count;
        if (current >= sp.max_slots || !ext.PopEnemySpawn(req)) break;
        u32 slot = current;
        if (req.slot >= 0 && std::cmp_less(req.slot, sp.max_slots)) slot = static_cast<u32>(req.slot);
        if (slot >= sp.max_slots) continue;
        if (req.has_scale) ext.SetEnemyScale(req.enemy_id, req.scale);
        const u8 prev = *sp.enemy_count;
        sp.spawn_enemy(static_cast<u8>(slot), static_cast<::core::u16>(req.enemy_id), req.x, req.y);
        if (*sp.enemy_count > prev) {
            *sp.living_count = static_cast<u8>(*sp.living_count + (*sp.enemy_count - prev));
        }
    }
}

} // namespace

void HookSystem::SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept {
    s_registry.policy = policy;
    ActiveTextI18nBridge().SetEnhancementPolicy(policy);
}

const EnhancementPolicy& HookSystem::Policy() noexcept {
    return s_registry.policy;
}

void HookSystem::SetVanillaMode(bool vanilla) noexcept {
    SetEnhancementPolicy(EnhancementPolicyForMode(vanilla));
}

bool HookSystem::IsVanillaMode() noexcept {
    return s_registry.policy.IsVanilla();
}

void HookSystem::ResetAll() noexcept {
    TableBases::ClearAll();
    TableCounts::ClearAll();
    Caps::ClearAll();
    ClearOverlays();
    ClearScriptOpcodes();
    ClearEmiLoadEntry();
    ClearBattleSpawn();
    s_registry.has_camera_frame = false;
    s_registry.replaced_ui_screens_mask = 0u;
    s_registry.ready_replacement_screens_mask = (u32{1u} << static_cast<u32>(UiScreenId::BattleHud));
}

void HookSystem::SetReplacedUiScreensMask(u32 mask) noexcept {
    s_registry.replaced_ui_screens_mask = mask;
}

u32 HookSystem::ReplacedUiScreensMask() noexcept {
    return s_registry.replaced_ui_screens_mask;
}

void HookSystem::SetScreenReplacementReady(UiScreenId screen, bool ready) noexcept {
    const u32 bit = u32{1u} << static_cast<u32>(screen);
    if (ready) {
        s_registry.ready_replacement_screens_mask |= bit;
    } else {
        s_registry.ready_replacement_screens_mask &= ~bit;
    }
}

u32 HookSystem::ReadyReplacementScreensMask() noexcept {
    return s_registry.ready_replacement_screens_mask;
}

bool HookSystem::ShouldSuppressUiScreen(i32 screen_id) noexcept {
    if (!s_registry.policy.rmlui_overlay || screen_id < 0 || screen_id >= std::numeric_limits<u32>::digits)
        return false;
    return (s_registry.replaced_ui_screens_mask & (u32{1u} << static_cast<u32>(screen_id))) != 0u;
}

bool HookSystem::ShouldSuppressUiScreen(UiScreenId screen) noexcept {
    return ShouldSuppressUiScreen(static_cast<i32>(screen));
}

bool HookSystem::ShouldSuppressNativeUiLayer(u32 mask) noexcept {
    if (!s_registry.policy.rmlui_overlay || mask == 0u) return false;
    // Gate native PS1 GFX_LAYER_UI suppression strictly to pilot screens with complete live bindings
    // and interactive UiActionRouter handlers. Unported screens (Shop, Fishing, FairyVillage,
    // SaveBrowser, WorldMap) are never blanked.
    constexpr u32 kNativeUiReplacingScreens = (u32{1u} << static_cast<u32>(UiScreenId::BattleHud)) |
                                              (u32{1u} << static_cast<u32>(UiScreenId::CampMenu)) |
                                              (u32{1u} << static_cast<u32>(UiScreenId::Dialogue));
    return (mask & kNativeUiReplacingScreens & s_registry.ready_replacement_screens_mask) != 0u;
}

void HookSystem::SetToggle(HookToggleDomain domain, HookToggleLayer layer, i32 id, bool enabled) noexcept {
    s_registry.Toggles(domain).Set(layer, id, MaxToggleId(domain), enabled);
}

bool HookSystem::IsToggleEnabled(HookToggleDomain domain, i32 id) noexcept {
    return s_registry.Toggles(domain).Test(id, MaxToggleId(domain));
}

void HookSystem::ClearToggles(HookToggleDomain domain) noexcept {
    s_registry.Toggles(domain).ClearAll();
}

void HookSystem::ClearModToggles() noexcept {
    s_registry.fixes.ClearMod();
    s_registry.features.ClearMod();
}

void HookSystem::BindSlot(HookSlot slot, HookValueFn value, HookEventFn event) noexcept {
    const auto idx = static_cast<usize>(slot);
    if (idx >= kHookSlotCount) return;
    s_registry.values[idx] = value;
    s_registry.events[idx] = event;
}

void HookSystem::UnbindSlot(HookSlot slot) noexcept {
    BindSlot(slot, nullptr, nullptr);
}

void HookSystem::BindFunc(i32 func_id, HookFuncFn fn) noexcept {
    if (func_id < 0 || func_id >= kMaxHookFuncId) return;
    s_registry.funcs[static_cast<usize>(func_id)] = fn;
}

void HookSystem::ClearFuncs() noexcept {
    s_registry.funcs.fill(nullptr);
    s_registry.in_func.fill(false);
}

void HookSystem::TableBases::Set(StrView name, void* base) {
    if (name.empty()) return;
    if (base == nullptr) {
        ModTables().table_bases.erase(name);
    } else {
        ModTables().table_bases.insert_or_assign(::core::Str{name}, base);
    }
}

void HookSystem::TableBases::Clear(StrView name) {
    ModTables().table_bases.erase(name);
}

void HookSystem::TableBases::ClearAll() noexcept {
    ClearResolvedTable(ModTables().table_bases, s_registry.table_base_resolver);
}

void HookSystem::TableBases::BindResolver(HookTableBaseFn fn) noexcept {
    s_registry.table_base_resolver = fn;
}

void* HookSystem::TableBases::Find(StrView name) noexcept {
    const auto it = ModTables().table_bases.find(name);
    return it != ModTables().table_bases.end() ? it->second : nullptr;
}

bool HookSystem::TableBases::HasAny() noexcept {
    return !ModTables().table_bases.empty() || s_registry.table_base_resolver != nullptr;
}

void HookSystem::TableCounts::Set(StrView name, u32 count) {
    if (!name.empty()) ModTables().table_counts.insert_or_assign(::core::Str{name}, count);
}

void HookSystem::TableCounts::Clear(StrView name) {
    ModTables().table_counts.erase(name);
}

void HookSystem::TableCounts::ClearAll() noexcept {
    ModTables().table_counts.clear();
}

u32 HookSystem::TableCounts::Get(StrView name, u32 default_count) noexcept {
    if (!s_registry.policy.mod_hooks || name.empty()) return default_count;
    const auto it = ModTables().table_counts.find(name);
    return it != ModTables().table_counts.end() ? it->second : default_count;
}

bool HookSystem::TableCounts::Has(StrView name) noexcept {
    return s_registry.policy.mod_hooks && ModTables().table_counts.contains(name);
}

void HookSystem::Caps::Set(StrView name, i64 value) {
    if (!name.empty()) ModTables().caps.insert_or_assign(::core::Str{name}, value);
}

void HookSystem::Caps::Clear(StrView name) {
    ModTables().caps.erase(name);
}

void HookSystem::Caps::ClearAll() noexcept {
    ClearResolvedTable(ModTables().caps, s_registry.cap_resolver);
}

void HookSystem::Caps::BindResolver(HookCapFn fn) noexcept {
    s_registry.cap_resolver = fn;
}

i64 HookSystem::Caps::Get(StrView name, i64 default_val) noexcept {
    if ((!s_registry.policy.extended_limits && !s_registry.policy.mod_hooks) || name.empty()) return default_val;
    i64 value = default_val;
    if (const auto it = ModTables().caps.find(name); it != ModTables().caps.end()) {
        value = it->second;
    } else if (s_registry.policy.extended_limits) {
        value = ActiveExtendedState().ResolveLimit(name, default_val, false);
    }
    if (s_registry.policy.mod_hooks && s_registry.cap_resolver != nullptr) {
        constexpr usize kMaxName = 128u;
        if (name.size() < kMaxName) {
            std::array<char, kMaxName> buf{};
            std::copy_n(name.data(), name.size(), buf.data());
            value = s_registry.cap_resolver(buf.data(), value);
        } else {
            value = s_registry.cap_resolver(::core::Str{name}.c_str(), value);
        }
    }
    return value;
}

bool HookSystem::Caps::HasAny() noexcept {
    return !ModTables().caps.empty() || s_registry.cap_resolver != nullptr;
}

void HookSystem::BindOverlayDispatch(HookOverlayDispatchFn fn) noexcept {
    s_registry.overlay_dispatch = fn;
}

void HookSystem::ClearOverlays() noexcept {
    s_registry.overlay_dispatch = nullptr;
}

void HookSystem::BindScriptOpcode(i32 op, HookScriptOpcodeFn fn) noexcept {
    if (op >= 0 && op < kMaxScriptOpcode) s_registry.script_opcodes[static_cast<usize>(op)] = fn;
}

void HookSystem::BindScriptOpcodeFallback(HookScriptOpcodeFn fn) noexcept {
    s_registry.script_opcode_fallback = fn;
}

void HookSystem::ClearScriptOpcodes() noexcept {
    s_registry.script_opcodes.fill(nullptr);
    s_registry.script_opcode_fallback = nullptr;
}

void HookSystem::BindEmiLoadEntry(HookEmiLoadEntryFn fn) noexcept {
    s_registry.emi_load_entry = fn;
}

HookEmiLoadEntryFn HookSystem::EmiLoadEntryHook() noexcept {
    return s_registry.emi_load_entry;
}

void HookSystem::ClearEmiLoadEntry() noexcept {
    s_registry.emi_load_entry = nullptr;
}

void HookSystem::ClearBattleSpawn() noexcept {
    s_registry.battle_spawn = {};
}

void HookSystem::SetLifecycleCallbacks(const HookLifecycleCallbacks& callbacks) noexcept {
    s_registry.lifecycle = callbacks;
}

const HookLifecycleCallbacks& HookSystem::LifecycleCallbacks() noexcept {
    return s_registry.lifecycle;
}

} // namespace bof3::bridge

extern "C" {

int Port_HookFix(int id) {
    return bof3::bridge::HookSystem::IsToggleEnabled(bof3::bridge::HookToggleDomain::Fix, id) ? 1 : 0;
}

int Port_HookFeature(int id) {
    return bof3::bridge::HookSystem::IsToggleEnabled(bof3::bridge::HookToggleDomain::Feature, id) ? 1 : 0;
}

void Port_BattlePollSpawn(PortBattleInitEnemyFn spawn_enemy, u8* enemy_count, u8* living_count, u32 max_slots) {
    bof3::bridge::s_registry.battle_spawn = {spawn_enemy, enemy_count, living_count, max_slots};
    bof3::bridge::PollPendingBattleSpawns();
}

i64 Port_HookValue(int id, i64 value, ...) {
    auto& reg = bof3::bridge::s_registry;
    std::va_list context;
    va_start(context, value);

    i64 text_result = value;
    if (bof3::bridge::ActiveTextI18nBridge().TryDispatchValue(id, value, context, text_result)) {
        va_end(context);
        return text_result;
    }

    i64 current = value;
    if (reg.policy.extended_limits) {
        std::va_list scale_copy;
        va_copy(scale_copy, context);
        current = bof3::bridge::ApplyExtendedEnemyScale(id, current, scale_copy);
        va_end(scale_copy);
    }
    if (reg.policy.mod_hooks) {
        for (const auto slot : bof3::bridge::kDispatchOrder) {
            if (auto fn = reg.values[slot]; fn != nullptr) {
                std::va_list copy;
                va_copy(copy, context);
                current = fn(id, current, copy);
                va_end(copy);
            }
        }
        std::va_list mod_copy;
        va_copy(mod_copy, context);
        current = bof3::bridge::DispatchModValue(id, current, mod_copy);
        va_end(mod_copy);
    }

    va_end(context);
    // The queue stores signed HP/AP changes and the Whelp Breath ceiling before applying its range clamp.
    constexpr i64 kMaxChange = std::numeric_limits<::core::i16>::max();
    if (id == HOOK_LIMIT_DAMAGE) return std::clamp<i64>(current, 0, kMaxChange);
    if (id == HOOK_HIT_HP || id == HOOK_HIT_AP) return std::clamp(current, -kMaxChange, kMaxChange);
    return current;
}

int Port_HookEvent(int id, ...) {
    auto& reg = bof3::bridge::s_registry;
    if (id == HOOK_ROUND_START) {
        bof3::bridge::PollPendingBattleSpawns();
    } else if (id == HOOK_BATTLE_END) {
        bof3::bridge::HookSystem::ClearBattleSpawn();
        bof3::bridge::ActiveExtendedState().ClearPendingSpawns();
    }

    std::va_list context;
    va_start(context, id);
    int text_result = 0;
    if (bof3::bridge::ActiveTextI18nBridge().TryDispatchEvent(id, context, text_result)) {
        va_end(context);
        return text_result;
    }

    int combined = 0;
    if (reg.policy.mod_hooks) {
        for (const auto slot : bof3::bridge::kDispatchOrder) {
            if (auto fn = reg.events[slot]; fn != nullptr) {
                std::va_list copy;
                va_copy(copy, context);
                combined |= fn(id, copy);
                va_end(copy);
            }
        }
        std::va_list mod_copy;
        va_copy(mod_copy, context);
        combined |= bof3::bridge::DispatchModEvent(id, mod_copy);
        va_end(mod_copy);
    }

    va_end(context);
    return combined;
}

int Port_HookFuncCall(int id, i32* out_ret, ...) {
    auto& reg = bof3::bridge::s_registry;
    if (!reg.policy.mod_hooks || id < 0 || id >= bof3::bridge::kMaxHookFuncId) return 0;
    const auto idx = static_cast<usize>(id);
    if (reg.funcs[idx] == nullptr || reg.in_func[idx]) return 0;
    reg.in_func[idx] = true;
    std::va_list args;
    va_start(args, out_ret);
    const int handled = reg.funcs[idx](id, out_ret, args);
    va_end(args);
    reg.in_func[idx] = false;
    return handled;
}

void* Port_HookTableBase(const char* name, const volatile void* default_base) {
    void* fallback = const_cast<void*>(default_base);
    auto& reg = bof3::bridge::s_registry;
    if (!reg.policy.mod_hooks || name == nullptr) return fallback;
    if (void* hit = bof3::bridge::HookSystem::TableBases::Find(name); hit != nullptr) return hit;
    if (reg.table_base_resolver != nullptr) {
        if (void* redirected = reg.table_base_resolver(name, default_base); redirected != nullptr) return redirected;
    }
    return fallback;
}

u32 Port_HookTableCount(const char* name, u32 default_count) {
    return name != nullptr ? bof3::bridge::HookSystem::TableCounts::Get(name, default_count) : default_count;
}

i64 Port_HookCap(const char* name, i64 default_val) {
    return name != nullptr ? bof3::bridge::DispatchModCap(name, default_val) : default_val;
}

PortOverlayFn Port_HookOverlayDispatch(int overlay_id, PortOverlayFn fn) {
    auto& reg = bof3::bridge::s_registry;
    if (!reg.policy.mod_hooks || reg.overlay_dispatch == nullptr) return fn;
    PortOverlayFn next = reg.overlay_dispatch(overlay_id, fn);
    return next != nullptr ? next : fn;
}

int Port_HookScriptOpcode(void* ctx, int op) {
    auto& reg = bof3::bridge::s_registry;
    if (!reg.policy.mod_hooks) return 0;
    if (op >= 0 && op < bof3::bridge::kMaxScriptOpcode) {
        if (auto fn = reg.script_opcodes[static_cast<usize>(op)]; fn != nullptr) {
            if (const int handled = fn(ctx, op); handled != 0) return handled;
        }
    }
    return reg.script_opcode_fallback != nullptr ? reg.script_opcode_fallback(ctx, op) : 0;
}

int Port_PlayLogoMovie(void) {
    const auto fn = bof3::bridge::s_registry.lifecycle.play_logo_movie;
    return fn != nullptr && fn() ? 1 : 0;
}

void Port_OnFrameBoundary(void) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.on_frame_boundary; fn != nullptr) fn();
}

void Port_SetResumeSite(u8 site) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.set_resume_site; fn != nullptr) fn(site);
}

int Port_UiSuppress(int screen_id) {
    return bof3::bridge::HookSystem::ShouldSuppressUiScreen(screen_id) ? 1 : 0;
}

void Port_OnFieldCamera(Bof3FieldCamera pose) {
    auto& reg = bof3::bridge::s_registry;
    reg.last_camera_frame = pose.frame;
    reg.has_camera_frame = true;
    if (const auto fn = reg.lifecycle.on_field_camera; fn != nullptr) fn(pose);
}

void Port_ResetFieldCamera(void) {
    auto& reg = bof3::bridge::s_registry;
    reg.has_camera_frame = false;
    if (const auto fn = reg.lifecycle.reset_field_camera; fn != nullptr) fn();
}

int Port_HasRecentFieldCameraFrame(u32 frame) {
    const auto& reg = bof3::bridge::s_registry;
    return (reg.has_camera_frame && (frame - reg.last_camera_frame) <= 1u) ? 1 : 0;
}

void Port_ClearFieldCameraFrame(void) {
    bof3::bridge::s_registry.has_camera_frame = false;
}

void Port_OnPanorama(void) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.on_panorama; fn != nullptr) fn();
}

int Port_ViewportLeft(void) {
    const auto fn = bof3::bridge::s_registry.lifecycle.viewport_left;
    return fn != nullptr ? fn() : 0;
}

int Port_ViewportRight(void) {
    const auto fn = bof3::bridge::s_registry.lifecycle.viewport_right;
    return fn != nullptr ? fn() : psx::kRetailViewportWidth;
}

int Port_RingInset(int inset) {
    const auto fn = bof3::bridge::s_registry.lifecycle.ring_inset;
    return fn != nullptr ? fn(inset) : inset;
}

int Port_WorldMapCloudDepth(int otz, int cue) {
    const auto fn = bof3::bridge::s_registry.lifecycle.world_map_cloud_depth;
    return fn != nullptr ? fn(otz, cue) : cue;
}

void Port_BeginFieldDecal(const void* cell, unsigned scroll, unsigned drift) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.begin_field_decal; fn != nullptr) fn(cell, scroll, drift);
}

void Port_BeginFieldModel(const void* owner) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.begin_field_model; fn != nullptr) fn(owner);
}

void Port_BeginFieldSprite(const void* actor) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.begin_field_sprite; fn != nullptr) fn(actor);
}

void Port_EndFieldDraw(void) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.end_field_draw; fn != nullptr) fn();
}

void Port_UIPanelUpdateBegin(void) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.ui_panel_begin; fn != nullptr) fn();
}

void Port_UIPanelUpdateEnd(void) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.ui_panel_end; fn != nullptr) fn();
}

u8* Port_HookItemRecord(i32 /*category*/, i32 /*item_id*/, u8* record) {
    return record;
}

void Port_HookTextDrawBegin(i16 /*x*/, i16 /*y*/, const u8* /*text*/) {}

void Port_FixedEnemyCard(i32* x, i32* y) {
    if (const auto fn = bof3::bridge::s_registry.lifecycle.fixed_enemy_card; fn != nullptr) fn(x, y);
}

int Port_WrapPartyPanel(i16* x, i16* y, i16* last_x, i16* last_y) {
    const auto fn = bof3::bridge::s_registry.lifecycle.wrap_party_panel;
    return fn != nullptr ? fn(x, y, last_x, last_y) : 0;
}

} // extern "C"
