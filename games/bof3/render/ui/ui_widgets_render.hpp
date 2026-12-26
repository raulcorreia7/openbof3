#pragma once

#include <bof3/assets/schema/content.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>

namespace bof3::ui {

void RenderCommandRing(const battle::CommandRing& ring, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       core::f32 center_lx, core::f32 center_ly, WindowSkin skin, core::u32 tick,
                       core::u32 viewport_w = 640u, core::u32 viewport_h = 480u);

void RenderBattleHud(const RetailUiPresenter& presenter, UiDrawBatch& out, const battle::BattleHudView& hud,
                     WindowSkin skin, core::u32 tick, core::u32 viewport_w = 640u, core::u32 viewport_h = 480u);

void RenderDialogueBox(const dialogue::DialogueBox& box, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       WindowSkin skin, core::u32 tick, core::u32 viewport_w = 640u, core::u32 viewport_h = 480u);

void RenderCampMenu(const menu::CampMenu& camp_menu, const RetailUiPresenter& presenter, UiDrawBatch& out,
                    const menu::CampMenuBindings& bindings, core::u32 tick, core::u32 play_seconds = 0u,
                    core::u32 viewport_w = 640u, core::u32 viewport_h = 480u);

void RenderInn(const menu::InnController& inn, const RetailUiPresenter& presenter, UiDrawBatch& out,
               const party::PartyRoster& roster, const party::Inventory& inventory, WindowSkin skin, core::u32 tick,
               core::u32 viewport_w = 640u, core::u32 viewport_h = 480u);

void RenderShop(const menu::ShopController& shop, const RetailUiPresenter& presenter, UiDrawBatch& out,
                const GameContent& content, const party::Inventory& inventory, WindowSkin skin, core::u32 tick,
                core::u32 viewport_w = 640u, core::u32 viewport_h = 480u, const sim::EntityStore* registry = nullptr,
                const party::PartyRoster* roster = nullptr);

} // namespace bof3::ui
