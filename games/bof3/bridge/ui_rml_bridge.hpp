#pragma once

// Reads live party HP/AP/level/status, battle enemies/boss HP, area/mode/zenny/dialogue,
// camp/shop/save state directly from bof3-decomp runtime structs and populates EngineUI
// bindings for games/bof3/packs/base/ui/screens/*.rml. Also syncs EngineUI's replaced
// screen mask directly into HookSystem so HOOK_UI_SUPPRESS keeps exactly ONE UI active.

#include <engine/core/i18n/catalog.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/native_runtime.hpp"

#include <sdk/contract.hpp>

namespace bof3::bridge {

using ::core::i64;
using ::core::Str;
using ::core::StrView;
using ::core::u32;

class UiRmlBridge {
public:
    void Attach(::core::i18n::LocalizationCatalog* i18n, bool vanilla = false) noexcept;
    void SetVanillaMode(bool vanilla) noexcept { m_vanilla = vanilla; }
    void SetViewportSize(u32 width, u32 height) noexcept {
        m_viewport_w = width;
        m_viewport_h = height;
    }

    // Reads EngineUI::get_replaced_ui_screens_mask and updates HOOK_UI_SUPPRESS state.
    u32 SyncReplacedScreensMask(const sdk::HostServiceTable* services) noexcept;

    // Pushes live bof3-decomp state bindings to EngineUI for active document UI screens.
    void PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                           const Str& status_banner = {});

    // Human-readable location name with zero debug/jargon strings.
    [[nodiscard]] Str ResolveAreaDisplayName(u32 area_id) const;
    [[nodiscard]] Str ResolveCharacterName(u32 character_id) const;
    [[nodiscard]] Str ResolveEnemyName(u32 enemy_type) const;

private:
    ::core::i18n::LocalizationCatalog* m_i18n = nullptr;
    bool m_vanilla = false;
    u32 m_viewport_w = 1280u;
    u32 m_viewport_h = 720u;
    u32 m_last_mask = 0u;
    StrView m_last_active_screen{};
    bool m_visibility_synced = false;
    bool m_seeded = false;
};

} // namespace bof3::bridge
