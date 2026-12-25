#pragma once

// Full 7-tab retail BOF3 Camp Menu (namespace bof3::menu):
// Item, 6-slot Equip, field Magic (Warp/Escape/Cure), Status, Formation, Skill, Config.

#include <bof3/battle/battle_contracts.hpp>
#include <bof3/rules/components.hpp>
#include <bof3/rules/systems/inventory.hpp>
#include <bof3/rules/systems/party.hpp>
#include <bof3/rules/systems/stats.hpp>
#include <bof3/rules/types.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/ui/retail_ui_presenter.hpp>
#include <openbof/contract.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <vector>

namespace bof3::menu {

using namespace core;

inline constexpr usize kRetailEquipSlotCount = 6u;

enum class CampMenuTab : u8 {
    Item = 0,
    Equip = 1,
    Magic = 2,
    Status = 3,
    Formation = 4,
    Skill = 5,
    Config = 6,
    Count = 7,
};

enum class EquipSlot : u8 {
    Weapon = 0,
    Shield = 1,
    Helm = 2,
    Armor = 3,
    Acc1 = 4,
    Acc2 = 5,
};

enum class FieldMagicKind : u8 {
    None = 0,
    Cure = 1,
    Warp = 2,
    Escape = 3,
};

struct FieldMagicRequest {
    FieldMagicKind kind = FieldMagicKind::None;
    entt::entity caster = entt::null;
    entt::entity target = entt::null;
    u32 ability_id = 0u;
    i64 amount_healed = 0;
};

struct EquipStatDelta {
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    bool eligible = true;
};

struct SkillNoteBook {
    std::vector<u32> skill_ids{};

    [[nodiscard]] bool HasSkill(u32 id) const noexcept {
        for (const u32 s : skill_ids) {
            if (s == id) return true;
        }
        return false;
    }

    bool AddSkill(u32 id) {
        if (HasSkill(id)) return false;
        skill_ids.push_back(id);
        return true;
    }
};

struct CampMenuConfig {
    u8 window_skin = 0u;
    u8 message_speed = 1u;
    bool stereo = true;
    bool cursor_memory = false;
    bool vibration = true;
};

struct CampMenuBindings {
    entt::registry* registry = nullptr;
    systems::PartyRoster* roster = nullptr;
    systems::Inventory* inventory = nullptr;
    const GameContent* content = nullptr;
    CampMenuConfig* config = nullptr;
    bool in_dungeon = false;
    bool free_skill_notes = false;
};

enum class CampMenuResult : u8 {
    Active = 0,
    Closed = 1,
    WarpRequested = 2,
    EscapeRequested = 3,
};

class CampMenu {
public:
    void Open(CampMenuTab initial_tab = CampMenuTab::Item) noexcept;
    void Close() noexcept { m_open = false; }

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] CampMenuTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] usize SelectedMemberIndex() const noexcept { return m_member_index; }
    [[nodiscard]] usize SelectedRow() const noexcept { return m_row; }
    [[nodiscard]] EquipSlot SelectedEquipSlot() const noexcept { return m_equip_slot; }
    [[nodiscard]] battle::FormationId SelectedFormation() const noexcept { return m_formation; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }
    [[nodiscard]] const FieldMagicRequest& LastFieldMagic() const noexcept { return m_last_magic; }

    void SelectTab(CampMenuTab tab) noexcept;
    void SelectMember(usize index) noexcept { m_member_index = index; }
    void SelectEquipSlot(EquipSlot slot) noexcept { m_equip_slot = slot; }
    void SetFormation(battle::FormationId formation) noexcept { m_formation = formation; }

    [[nodiscard]] CampMenuResult Tick(u32 repeated, u32 pressed, CampMenuBindings& bindings);

    // Renders the authentic retail 7-tab Camp Menu (Item, Equip, Magic, Status, Formation, Skill, Config),
    // party status cards with 4bpp portraits, Zenny/PlayTime windows, proportional font, and white-glove cursor.
    void Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const CampMenuBindings& bindings,
                u32 tick, u32 play_seconds = 0u, u32 viewport_w = 640u, u32 viewport_h = 480u) const;

    // 6-slot retail equipment operations (Weapon, Shield, Helm, Armor, Acc1, Acc2).
    [[nodiscard]] static core::StrID EquipSlotId(EquipSlot slot) noexcept;
    [[nodiscard]] static StrView EquipSlotName(EquipSlot slot) noexcept;
    [[nodiscard]] static StrView TabName(CampMenuTab tab) noexcept;
    [[nodiscard]] static bool IsItemEligible(const Item& item, u32 char_bit) noexcept;
    [[nodiscard]] static EquipStatDelta PreviewEquipDelta(const entt::registry& reg, entt::entity member,
                                                          const Item& candidate, EquipSlot slot,
                                                          const GameContent* content) noexcept;
    static bool EquipItem(entt::registry& reg, entt::entity member, systems::Inventory& inventory, const Item& item,
                          EquipSlot slot, u32 char_bit);
    static bool UnequipItem(entt::registry& reg, entt::entity member, systems::Inventory& inventory, EquipSlot slot);

    // Field Magic: Cure (HP/status recovery), Warp (fast travel), Escape (exit dungeon).
    [[nodiscard]] FieldMagicRequest CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power,
                                                   entt::entity caster, entt::entity target,
                                                   CampMenuBindings& bindings);

    // Skill Note transfer (consumes 1 Skill Ink unless free_skill_notes is true).
    static bool TransferSkillNote(entt::registry& reg, systems::Inventory& inventory, entt::entity donor,
                                  entt::entity recipient, u32 skill_id, bool free_skill_notes = false);

private:
    [[nodiscard]] entt::entity ActiveMember(const CampMenuBindings& bindings) const noexcept;
    void TickItem(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickEquip(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    CampMenuResult TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickFormation(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickSkill(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickConfig(u32 repeated, u32 pressed, CampMenuBindings& bindings);

    CampMenuTab m_tab = CampMenuTab::Item;
    usize m_member_index = 0u;
    usize m_row = 0u;
    EquipSlot m_equip_slot = EquipSlot::Weapon;
    battle::FormationId m_formation = battle::FormationId::Normal;
    bool m_open = false;
    Str m_status{};
    FieldMagicRequest m_last_magic{};
};

} // namespace bof3::menu
