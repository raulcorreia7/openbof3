#pragma once

// Interactive retail ShopController (namespace bof3::menu):
// Root -> Buy/Sell -> Quantity -> Confirm state machine reading real GameContent::stores & items.

#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/shop_prices.hpp>
#include <engine/sim/event_bus.hpp>

#include <sdk/contract.hpp>
#include <vector>

namespace bof3::core {
class CatalogView;
} // namespace bof3::core

namespace bof3::menu {

using ::core::i64;
using ::core::Span;
using ::core::Str;
using ::core::u32;
using ::core::u8;
using ::core::usize;
enum class ShopTab : u8 {
    All = 0,
    Weapons = 1,
    Armor = 2,
    Accessories = 3,
    Items = 4,
    Count = 5,
};

enum class ShopMode : u8 {
    Closed = 0,
    Root = 1,
    Buy = 2,
    Sell = 3,
    Quantity = 4,
    Confirm = 5,
    ManilloBarter = 6,
    InoculationMember = 7,
    InoculationType = 8,
    InoculationConfirm = 9,
};

// Retail BOF3 8 inoculation resistances (bits 0..7 -> resistance slots 0,1,2,3,4,6,7,8; Holy=5 skipped).
enum class InoculationType : u8 {
    Fire = 0,
    Frost = 1,
    Electric = 2,
    Earth = 3,
    Wind = 4,
    Psionic = 5,
    Status = 6,
    Death = 7,
    Count = 8,
};

struct ShopBarterIngredient {
    u32 fish_id = 56u;
    u32 quantity = 1u;
};

struct ShopManilloOffer {
    u32 trade_id = 0u;
    u32 item_id = 0u;
    u32 category = 0u;
    u32 slot = 0u;
    std::vector<ShopBarterIngredient> fish_cost{};
    bool offer_equip = false;
};

struct ShopListing {
    u32 item_id = 0u;
    u32 category = 0u;
    u32 slot = 0u;
    i64 unit_price = 0;
    bool offer_equip = false;
};

struct ShopConfig {
    bool antique_buyer = false;
    bool offers_equip_on_buy = true;
    ShopDiscounts discounts{};
    bool manillo_barter = false;
    u32 manillo_spot_index = 0u;
    bool inoculation_clinic = false;
};

class ShopController {
public:
    static constexpr i64 kInoculationCostPerLevel = 10;
    static constexpr u8 kInoculationResistBonus = 2u;

    void Open(u32 store_index, const GameContent& content, const ShopConfig& config = {}, sim::EventBus* bus = nullptr,
              const core::CatalogView* catalog = nullptr);
    void OpenManilloBarter(u32 spot_index, const GameContent& content, const core::CatalogView* catalog = nullptr,
                           sim::EventBus* bus = nullptr);
    void OpenInoculation(sim::EventBus* bus = nullptr);
    void SetCatalog(const core::CatalogView* catalog) noexcept { m_catalog = catalog; }
    void SetManilloOffers(Span<const ShopManilloOffer> offers);
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_mode != ShopMode::Closed; }
    [[nodiscard]] ShopMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] ShopTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] u32 StoreIndex() const noexcept { return m_store_index; }
    [[nodiscard]] u32 Quantity() const noexcept { return m_quantity; }
    [[nodiscard]] usize SelectedRow() const noexcept { return m_row; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }
    [[nodiscard]] Span<const ShopListing> Listings() const noexcept { return m_listings; }
    [[nodiscard]] Span<const ShopManilloOffer> ManilloOffers() const noexcept { return m_manillo_offers; }
    [[nodiscard]] usize EquipTargetMemberIndex() const noexcept { return m_equip_member_idx; }
    [[nodiscard]] usize InoculationMemberIndex() const noexcept { return m_inoc_member_idx; }
    [[nodiscard]] InoculationType SelectedInoculation() const noexcept { return m_inoc_type; }

    void SetTab(ShopTab tab, const GameContent& content);
    void Tick(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory);
    void Tick(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory,
              party::PartyRoster* roster);

    [[nodiscard]] bool IsBuying() const noexcept { return m_side == ShopSide::Buy; }
    [[nodiscard]] usize RootRow() const noexcept { return m_root_row; }
    [[nodiscard]] bool ConfirmYes() const noexcept { return m_confirm_yes; }
    [[nodiscard]] bool IsEquipPromptOpen() const noexcept { return m_equip_prompt_open; }
    [[nodiscard]] bool EquipPromptYes() const noexcept { return m_equip_prompt_yes; }
    [[nodiscard]] u32 LastBoughtItemId() const noexcept { return m_last_bought_item_id; }

    [[nodiscard]] bool BuyItem(u32 item_id, u32 quantity, const GameContent& content, party::Inventory& inventory);
    [[nodiscard]] bool SellItem(u32 item_id, u32 quantity, const GameContent& content, party::Inventory& inventory);
    [[nodiscard]] bool CanAffordManilloOffer(usize index, const party::Inventory& inventory) const noexcept;
    [[nodiscard]] bool BarterManilloOffer(usize index, const GameContent& content, party::Inventory& inventory,
                                          party::PartyRoster* roster = nullptr);

    // Inoculation helpers (retail menu_inoculation.c & char_apply_master.c).
    [[nodiscard]] static usize InoculationResistSlot(InoculationType type) noexcept;
    [[nodiscard]] static StrView InoculationName(InoculationType type) noexcept;
    [[nodiscard]] static i64 InoculationCost(const party::Character& ch) noexcept;
    [[nodiscard]] static u8 GetCharacterInoculation(const party::Character& ch) noexcept;
    static bool ApplyInoculation(party::Character& ch, InoculationType type, party::Inventory& inventory);
    static bool ClearInoculation(party::Character& ch) noexcept;

    [[nodiscard]] static ::core::StrID ItemStackId(u32 category, u32 item_id);

private:
    void RebuildBuyListings(const GameContent& content);
    void RebuildSellListings(const GameContent& content, const party::Inventory& inventory);
    void RebuildManilloOffers(const GameContent& content);
    [[nodiscard]] u32 MaxQuantityForSelection(const party::Inventory& inventory) const noexcept;
    void TickRoot(u32 repeated, u32 pressed, const GameContent& content, const party::Inventory& inventory);
    void TickList(u32 repeated, u32 pressed, const GameContent& content, const party::Inventory& inventory);
    void TickQuantity(u32 repeated, u32 pressed, const party::Inventory& inventory);
    void TickConfirm(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory);
    void TickEquipPrompt(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory,
                         party::PartyRoster* roster);
    void TickManilloBarter(u32 repeated, u32 pressed, const GameContent& content, party::Inventory& inventory,
                           party::PartyRoster* roster);
    void TickInoculationMember(u32 repeated, u32 pressed, const party::PartyRoster* roster);
    void TickInoculationType(u32 repeated, u32 pressed, const party::Inventory& inventory,
                             const party::PartyRoster* roster);
    void TickInoculationConfirm(u32 repeated, u32 pressed, party::Inventory& inventory, party::PartyRoster* roster);

    ShopMode m_mode = ShopMode::Closed;
    ShopTab m_tab = ShopTab::All;
    ShopSide m_side = ShopSide::Buy;
    ShopConfig m_config{};
    u32 m_store_index = 0u;
    usize m_root_row = 0u;
    usize m_row = 0u;
    u32 m_quantity = 1u;
    bool m_confirm_yes = true;
    bool m_equip_prompt_open = false;
    bool m_equip_prompt_yes = true;
    usize m_equip_member_idx = 0u;
    u32 m_last_bought_item_id = 0u;
    u32 m_last_bought_category = 0u;
    u32 m_last_bought_slot = 0u;
    usize m_inoc_member_idx = 0u;
    InoculationType m_inoc_type = InoculationType::Fire;
    std::vector<ShopListing> m_listings{};
    std::vector<ShopManilloOffer> m_manillo_offers{};
    Str m_status{};
    const core::CatalogView* m_catalog = nullptr;
};

} // namespace bof3::menu
