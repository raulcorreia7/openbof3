#pragma once

// Single-authority bridge between live bof3-decomp state and EngineUI document screens
// (games/bof3/packs/base/ui/screens/*.rml). Syncs EngineUI's replaced screen mask into
// HookSystem so HOOK_UI_SUPPRESS guarantees strict 1:1 UI exclusivity with zero overlap.

#include <engine/core/i18n/catalog.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/ext/ui_action_router.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <sdk/contract.hpp>

namespace sim {
class ModGuiTree;
}

namespace bof3::bridge {

using ::core::f64;
using ::core::i64;
using ::core::Str;
using ::core::StrView;
using ::core::u32;

class UiRmlBridge {
public:
    void Attach(::core::i18n::LocalizationCatalog* i18n, bool vanilla = false) noexcept;
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept { m_vanilla = !policy.rmlui_overlay; }
    void SetVanillaMode(bool vanilla) noexcept { m_vanilla = vanilla; }
    void SetViewportSize(u32 width, u32 height) noexcept;

    // Reads EngineUI::get_replaced_ui_screens_mask and updates HOOK_UI_SUPPRESS state.
    u32 SyncReplacedScreensMask(const sdk::HostServiceTable* services) noexcept;

    // Single-source-of-truth screen selection and live data bindings for active document UI screens.
    void PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                           const Str& status_banner = {}, const UiActionRouterState* router_state = nullptr);

    // Projects live ModGuiTree (gui.*) into OverlayBand::ModWidgets with zero-pixel bypass when empty or vanilla.
    void PushModWidgets(const sdk::HostServiceTable* services, const ::sim::ModGuiTree& tree);

    // Human-readable display names with zero debug/internal jargon.
    [[nodiscard]] Str ResolveAreaDisplayName(u32 area_id) const;
    [[nodiscard]] Str ResolveCharacterName(u32 character_id) const;
    [[nodiscard]] Str ResolveEnemyName(u32 enemy_type) const;
    [[nodiscard]] Str ResolveUiText(StrView key, StrView en_fallback, StrView ja_fallback) const;

private:
    [[nodiscard]] u32 SyncFrameVisibility(const sdk::HostServiceTable* services, const WorldState& world);
    [[nodiscard]] Str ResolveLocalizedEnemyName(u32 enemy_type) const;

    ::core::i18n::LocalizationCatalog* m_i18n = nullptr;
    bool m_vanilla = false;
    u32 m_viewport_w = 1280u;
    u32 m_viewport_h = 720u;
    u32 m_last_mask = 0u;
    StrView m_last_active_screen{};
    bool m_mod_widgets_visible = false;
    bool m_visibility_synced = false;
    bool m_seeded = false;
};

} // namespace bof3::bridge
