#pragma once

#include <bof3/components.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/world.hpp>

#include "menu/config_window.hpp"
#include "menu/window_chrome.hpp"

#include <array>
#include <entt/entity/registry.hpp>
#include <vector>

namespace bof3 {

using namespace core;

enum class MenuTab : u8 {
    Items = 0,
    Magic,
    Equip,
    Status,
    Formation,
    Switch,
    SkillNotes,
    Config,
    Count,
};

struct EquipStatDelta {
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    bool eligible = true;
};

inline constexpr i64 kDefaultExpToNext = 100;
inline constexpr u32 kDefaultFormationDefense = 6u;
inline constexpr usize kFormationPartySize = 3u;

struct MemberProgression {
    i64 exp = 0;
    i64 exp_to_next = kDefaultExpToNext;
    u32 class_bit = 0u;
    std::vector<u32> learned_abilities{};
    std::vector<u32> learned_enemy_skills{};
};

struct FormationSlotOffset {
    i32 x = 0;
    i32 y = 0;
};

struct FormationSpec {
    cstr name = "";
    u32 defense_weight = kDefaultFormationDefense;
    std::array<FormationSlotOffset, kFormationPartySize> offsets{};
};

inline constexpr usize kFormationCount = 6u;
inline constexpr core::StrID kSkillInkItemKey = []() constexpr noexcept {
    using namespace core::literals;
    return "item.skill_ink"_id;
}();
inline constexpr u32 kSkillInkItemIndex = 120u;

struct FormationPresetTable {
    static constexpr std::array<FormationSpec, kFormationCount> kPresets = {{
        {"Normal", 6u, {{{-8, -8}, {8, -8}, {0, 0}}}},
        {"Attack", 6u, {{{0, -8}, {-8, 8}, {8, 8}}}},
        {"Defense", 7u, {{{0, 0}, {-8, 0}, {8, 0}}}},
        {"Chain", 5u, {{{-4, -12}, {0, 0}, {4, 12}}}},
        {"Magic", 5u, {{{-12, -4}, {12, -4}, {0, 4}}}},
        {"Refuge", 6u, {{{0, -12}, {-8, 0}, {8, 12}}}},
    }};
};

[[nodiscard]] const FormationSpec& GetFormationSpec(usize index) noexcept;

enum class MenuResult : u8 {
    Active = 0,
    Closed,
};

struct MenuBindings {
    entt::registry* registry = nullptr;
    systems::PartyRoster* roster = nullptr;
    systems::Inventory* inventory = nullptr;
    const GameContent* content = nullptr;
    SessionConfig* config = nullptr;
    std::vector<systems::MasterSpec> masters{};
    bool free_skill_notes = false;
};

// Complete multi-pane camp/pause menu:
// Items (with Auto-Sort), Magic, Equip (4-stat delta + eligibility), Status,
// Formation (6 BOF3 formations), Switch (Party Change Anywhere), SkillNotes, and Config.
class FieldMenu {
public:
    void Open(MenuTab initial_tab = MenuTab::Items) noexcept;
    void Close() noexcept { m_open = false; }
    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] MenuTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] usize SelectedMemberIndex() const noexcept { return m_member_index; }
    [[nodiscard]] usize SelectedRow() const noexcept { return m_row; }
    [[nodiscard]] usize SelectedFormation() const noexcept { return m_formation_index; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }

    void SelectTab(MenuTab tab) noexcept;
    void SelectMember(usize index) noexcept { m_member_index = index; }
    void SetFormation(usize index) noexcept;

    [[nodiscard]] MenuResult Tick(u32 repeated, u32 pressed, MenuBindings& bindings);
    void Render(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const MenuBindings& bindings) const;

    // Direct operations exposed cleanly for scripts, UI bindings, and tests.
    static void AutoSortInventory(systems::Inventory& inventory, const GameContent* content);
    [[nodiscard]] static EquipStatDelta PreviewEquipDelta(const entt::registry& reg, entt::entity member,
                                                          const Item& candidate, u32 equip_slot,
                                                          const GameContent* content) noexcept;
    [[nodiscard]] static bool IsItemEligible(const Item& item, u32 char_bit) noexcept;
    static bool EquipCatalogItem(entt::registry& reg, entt::entity member, systems::Inventory& inventory,
                                 const Item& item, core::StrID slot_id, u32 char_bit);
    static bool TransferSkillNote(entt::registry& reg, systems::Inventory& inventory, entt::entity donor,
                                  entt::entity recipient, u32 skill_id, bool free_skill_notes = false);
    [[nodiscard]] static i64 SkillInkCount(const systems::Inventory& inventory, const GameContent* content) noexcept;

private:
    [[nodiscard]] entt::entity ActiveMember(const MenuBindings& bindings) const noexcept;
    void TickItems(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickMagic(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickEquip(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickStatus(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickFormation(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickSwitch(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickSkillNotes(u32 repeated, u32 pressed, MenuBindings& bindings);
    void TickConfig(u32 repeated, u32 pressed, MenuBindings& bindings);

    void RenderItems(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                     const MenuBindings& bindings) const;
    void RenderMagic(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                     const MenuBindings& bindings) const;
    void RenderEquip(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                     const MenuBindings& bindings) const;
    void RenderStatus(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                      const MenuBindings& bindings) const;
    void RenderFormation(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                         const MenuBindings& bindings) const;
    void RenderSwitch(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                      const MenuBindings& bindings) const;
    void RenderSkillNotes(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                          const MenuBindings& bindings) const;
    static void RenderConfig(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                             const MenuBindings& bindings);

    MenuTab m_tab = MenuTab::Items;
    usize m_member_index = 0u;
    usize m_row = 0u;
    usize m_sub_row = 0u;
    usize m_formation_index = 0u;
    bool m_open = false;
    Str m_status{};
    ConfigWindow m_config_window{};
};

} // namespace bof3
