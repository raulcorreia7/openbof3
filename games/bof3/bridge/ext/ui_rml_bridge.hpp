#pragma once

// Single-authority bridge between live bof3-decomp state and EngineUI document screens
// (games/bof3/packs/base/ui/screens/*.rml). Syncs EngineUI's replaced screen mask into
// HookSystem so HOOK_UI_SUPPRESS guarantees strict 1:1 UI exclusivity with zero overlap.

#include <bof3/view/ui_action_router.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <array>
#include <memory>
#include <sdk/contract.hpp>

namespace sim {
class ModGuiTree;
}

namespace bof3::bridge {
using view::UiActionRouter;
using view::UiActionRouterState;

using ::core::f64;
using ::core::i64;
using ::core::Str;
using ::core::StrView;
using ::core::u32;

struct DisplayPageBuffer;

enum class LatinSheet : ::core::u8 { Missing, Packed, Page };

class UiRmlBridge {
public:
    void Attach(::core::i18n::LocalizationCatalog* i18n, bool vanilla = false) noexcept;
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept { m_vanilla = !policy.rmlui_overlay; }
    void SetVanillaMode(bool vanilla) noexcept { m_vanilla = vanilla; }
    [[nodiscard]] static u32 FieldCampInput() noexcept;
    [[nodiscard]] static UiActionRouter MakeActionRouter();
    [[nodiscard]] static bool SelectDialogueChoice(i64 index) noexcept;
    void SetViewportSize(u32 width, u32 height) noexcept;

    // Reads EngineUI::get_replaced_ui_screens_mask and updates HOOK_UI_SUPPRESS state.
    u32 SyncReplacedScreensMask(const sdk::HostServiceTable* services) noexcept;

    // Single-source-of-truth screen selection and live data bindings for active document UI screens.
    void PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                           const Str& status_banner = {}, const UiActionRouterState* router_state = nullptr,
                           DisplayPageBuffer* page = nullptr);

    // Projects live ModGuiTree (gui.*) into OverlayBand::ModWidgets with zero-pixel bypass when empty or vanilla.
    void PushModWidgets(const sdk::HostServiceTable* services, const ::sim::ModGuiTree& tree);

    // Human-readable display names with zero debug/internal jargon.
    struct AreaName {
        StrView text;
        std::shared_ptr<const ::core::i18n::CatalogSnapshot> locale{};
    };
    [[nodiscard]] AreaName LookupAreaName(u32 area_id) const;
    [[nodiscard]] Str ResolveAreaDisplayName(u32 area_id) const;
    [[nodiscard]] Str ResolveCharacterName(u32 character_id) const;
    [[nodiscard]] Str ResolveEnemyName(u32 enemy_type) const;
    [[nodiscard]] Str ResolveUiText(StrView key, StrView en_fallback, StrView ja_fallback) const;

private:
    struct OverlayFrame {
        const WorldState& world;
        const DisplayPageBuffer* page;
    };
    [[nodiscard]] u32 SyncFrameVisibility(const sdk::HostServiceTable* services, OverlayFrame frame);
    [[nodiscard]] bool BindDialogue(const sdk::HostServices& host_svc, bool in_dialogue, const DisplayPageBuffer* page);
    void BindGameplay(const sdk::HostServices& host, const WorldState& world, u32 mask, f64 play_seconds,
                      const Str& status_banner, DisplayPageBuffer* page) const;
    void ProjectAuxiliaryInk(const sdk::HostServiceTable* services, DisplayPageBuffer* page, u32 effective_mask);
    [[nodiscard]] Str ResolveLocalizedEnemyName(u32 enemy_type) const;

    struct DialoguePen {
        const ::core::u8* entry = nullptr;
        u32 frame = 0;
        ::core::i32 count = 0;
        ::core::i32 x = 0;
        ::core::i32 y = 0;
        ::core::i32 selected = -1;
        ::core::i32 drawn = -1;
    };
    std::array<DialoguePen, 2> m_dialogue_pens{};
    ::core::i18n::LocalizationCatalog* m_i18n = nullptr;
    bool m_vanilla = false;
    u32 m_viewport_w = 1280u;
    u32 m_viewport_h = 720u;
    u32 m_last_mask = 0u;
    StrView m_last_active_screen{};
    bool m_mod_widgets_visible = false;
    bool m_visibility_synced = false;
    enum class DialogueArt : ::core::u8 { None, Panel, Choice, Page, ColorPanel, ColorPage };
    DialogueArt m_dialogue_art = DialogueArt::None;
    LatinSheet m_latin = LatinSheet::Missing;
    bool m_auxiliary_art_ready = false;
    bool m_seeded = false;
};

inline UiActionRouter UiRmlBridge::MakeActionRouter() {
    UiActionRouter router;
    router.camp_input = []() noexcept { return FieldCampInput(); };
    router.select_choice = [](i64 index) noexcept { return SelectDialogueChoice(index); };
    return router;
}

} // namespace bof3::bridge
