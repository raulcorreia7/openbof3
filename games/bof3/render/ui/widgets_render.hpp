#pragma once

#include <bof3/render/ui/window_chrome.hpp>
#include <engine/core/scalars.hpp>

namespace bof3 {
struct GameContent;
} // namespace bof3

namespace bof3::battle {
struct BattleHudView;
class CommandRing;
} // namespace bof3::battle

namespace bof3::dialogue {
class DialogueBox;
} // namespace bof3::dialogue

namespace bof3::menu {
class CampMenu;
struct CampMenuBindings;
class InnController;
class ShopController;
} // namespace bof3::menu

namespace bof3::party {
struct Inventory;
struct PartyRoster;
} // namespace bof3::party

namespace bof3::ui {

class UICanvas;
using RetailUiPresenter = UICanvas;
struct UiDrawBatch;

void RenderCommandRing(const battle::CommandRing& ring, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       ::core::f32 center_lx, ::core::f32 center_ly, WindowSkin skin, ::core::u32 tick,
                       ::core::u32 viewport_w = 640u, ::core::u32 viewport_h = 480u);

void RenderBattleHud(const RetailUiPresenter& presenter, UiDrawBatch& out, const battle::BattleHudView& hud,
                     WindowSkin skin, ::core::u32 tick, ::core::u32 viewport_w = 640u, ::core::u32 viewport_h = 480u);

void RenderDialogueBox(const dialogue::DialogueBox& box, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       WindowSkin skin, ::core::u32 tick, ::core::u32 viewport_w = 640u, ::core::u32 viewport_h = 480u);

void RenderCampMenu(const menu::CampMenu& camp_menu, const RetailUiPresenter& presenter, UiDrawBatch& out,
                    const menu::CampMenuBindings& bindings, ::core::u32 tick, ::core::u32 play_seconds = 0u,
                    ::core::u32 viewport_w = 640u, ::core::u32 viewport_h = 480u);

void RenderInn(const menu::InnController& inn, const RetailUiPresenter& presenter, UiDrawBatch& out,
               const party::PartyRoster& roster, const party::Inventory& inventory, WindowSkin skin, ::core::u32 tick,
               ::core::u32 viewport_w = 640u, ::core::u32 viewport_h = 480u);

void RenderShop(const menu::ShopController& shop, const RetailUiPresenter& presenter, UiDrawBatch& out,
                const GameContent& content, const party::Inventory& inventory, WindowSkin skin, ::core::u32 tick,
                ::core::u32 viewport_w = 640u, ::core::u32 viewport_h = 480u,
                const party::PartyRoster* roster = nullptr);

} // namespace bof3::ui
