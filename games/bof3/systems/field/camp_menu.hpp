#pragma once

// Full 7-tab retail BOF3 Camp Menu (namespace bof3::menu):
// Item, 6-slot Equip, field Magic (Warp/Escape/Cure), Status, Formation, Skill, Config.

#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/contracts.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/stats.hpp>

#include <array>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::menu {

using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using ::core::Vec3;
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

// Sub-views reachable within retail tabs without altering CampMenuTab::Count:
// Item -> VitalItems, Status -> DragonGenes, Formation -> PartyOrder, Skill -> SkillNotesVault.
enum class CampSubTab : u8 {
    Main = 0,
    VitalItems = 1,
    PartyOrder = 2,
    DragonGenes = 3,
    SkillNotesVault = 4,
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
    Purify = 4,
    Revive = 5,
};

struct WarpDestination {
    u16 area_id = 16u;
    StrView name{};
    Vec3 spawn_pos{0.0f};
    bool to_world_map = true;
};

struct FieldMagicSpell {
    FieldMagicKind kind = FieldMagicKind::None;
    u32 ability_id = 0u;
    u32 ap_cost = 0u;
    i64 heal_power = 0;
    bool party_wide = false;
    bool full_heal = false;
    bool cures_status = false;
    StrView name{};
};

struct FieldMagicRequest {
    FieldMagicKind kind = FieldMagicKind::None;
    CharacterId caster = kInvalidCharacterId;
    CharacterId target = kInvalidCharacterId;
    u32 ability_id = 0u;
    i64 amount_healed = 0;
    u16 target_area = 0u;
    Vec3 target_pos{0.0f};
    bool to_world_map = true;
    bool party_wide = false;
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
        if (id == 0u || HasSkill(id)) return false;
        skill_ids.push_back(id);
        return true;
    }

    bool RemoveSkill(u32 id) noexcept {
        for (usize i = 0u; i < skill_ids.size(); ++i) {
            if (skill_ids[i] == id) {
                skill_ids.erase(skill_ids.begin() + static_cast<::core::isize>(i));
                return true;
            }
        }
        return false;
    }

    void Clear() noexcept { skill_ids.clear(); }
};

struct CampCursorMemory {
    std::array<usize, static_cast<usize>(CampMenuTab::Count)> tab_rows{};
    usize last_tab = 0u;
    usize last_member = 0u;
};

struct CampMenuConfig {
    u8 window_skin = 0u;
    u8 message_speed = 1u;
    bool stereo = true;
    bool cursor_memory = false;
    bool vibration = true;
    u8 window_clut = 0u;
    bool auto_run = false;
    bool bgm_muted = false;
    bool battle_panel_off = false;
    u8 controller_preset = 0u;
};

struct CampMenuBindings {
    party::PartyRoster* roster = nullptr;
    party::Inventory* inventory = nullptr;
    const GameContent* content = nullptr;
    CampMenuConfig* config = nullptr;
    bool in_dungeon = false;
    bool free_skill_notes = false;
    bool allow_dev_room = false;
    CampCursorMemory* cursor_memory = nullptr;
    SkillNoteBook* skill_notes = nullptr;
    Span<const WarpDestination> warp_destinations{};
    bool require_known_spells = false;
    bool use_warp_picker = false;
    u8 unlocked_formations_mask = 0xFFu;
};

enum class CampMenuResult : u8 {
    Active = 0,
    Closed = 1,
    WarpRequested = 2,
    EscapeRequested = 3,
    EnterDevRoom = 4,
};

enum class CampMenuSfx : u8 {
    None = 0,
    Cursor = 1,
    Confirm = 2,
    Cancel = 3,
};

class CampMenu {
public:
    void Open(CampMenuTab initial_tab = CampMenuTab::Item) noexcept;
    void Close() noexcept { m_open = false; }

    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] CampMenuTab ActiveTab() const noexcept { return m_tab; }
    [[nodiscard]] CampSubTab ActiveSubTab() const noexcept { return m_sub_tab; }
    [[nodiscard]] usize SelectedMemberIndex() const noexcept { return m_member_index; }
    [[nodiscard]] usize SelectedRow() const noexcept { return m_row; }
    [[nodiscard]] EquipSlot SelectedEquipSlot() const noexcept { return m_equip_slot; }
    [[nodiscard]] bool IsEquipPickerOpen() const noexcept { return m_equip_picker_open; }
    [[nodiscard]] usize EquipPickerRow() const noexcept { return m_equip_picker_row; }
    [[nodiscard]] bool IsItemTargetOpen() const noexcept { return m_item_target_open; }
    [[nodiscard]] usize ItemTargetRow() const noexcept { return m_item_target_row; }
    [[nodiscard]] bool IsWarpPickerOpen() const noexcept { return m_warp_picker_open; }
    [[nodiscard]] usize WarpPickerRow() const noexcept { return m_warp_picker_row; }
    [[nodiscard]] Opt<usize> OrderSwapFrom() const noexcept { return m_order_swap_from; }
    [[nodiscard]] const SkillNoteBook& SkillNotes() const noexcept { return m_skill_notes; }
    [[nodiscard]] SkillNoteBook& SkillNotes() noexcept { return m_skill_notes; }
    [[nodiscard]] const CampCursorMemory& CursorMemory() const noexcept { return m_cursor_memory; }
    [[nodiscard]] battle::FormationId SelectedFormation() const noexcept { return m_formation; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }
    [[nodiscard]] const FieldMagicRequest& LastFieldMagic() const noexcept { return m_last_magic; }
    [[nodiscard]] CampMenuSfx LastSfx() const noexcept { return m_last_sfx; }

    void RestoreCursorMemory(const CampCursorMemory& memory) noexcept;
    void SelectTab(CampMenuTab tab) noexcept;
    void SelectSubTab(CampSubTab sub_tab) noexcept;
    void SelectMember(usize index) noexcept;
    void SelectEquipSlot(EquipSlot slot) noexcept { m_equip_slot = slot; }
    void SetFormation(battle::FormationId formation) noexcept { m_formation = formation; }
    bool QuickHeal(CampMenuBindings& bindings);

    [[nodiscard]] CampMenuResult Tick(u32 repeated, u32 pressed, CampMenuBindings& bindings);

    [[nodiscard]] CharacterId ActiveMemberId(const CampMenuBindings& bindings) const noexcept {
        return ActiveMember(bindings);
    }

    // 6-slot equipment operations (Weapon, Shield, Helm, Armor, Acc1, Acc2).
    [[nodiscard]] static ::core::StrID EquipSlotId(EquipSlot slot) noexcept;
    [[nodiscard]] static StrView EquipSlotName(EquipSlot slot) noexcept;
    [[nodiscard]] static StrView TabName(CampMenuTab tab) noexcept;
    [[nodiscard]] static StrView SubTabName(CampSubTab sub_tab) noexcept;
    [[nodiscard]] static StrView FormationName(battle::FormationId formation) noexcept;
    [[nodiscard]] static Span<const WarpDestination> DefaultWarpDestinations() noexcept;
    [[nodiscard]] static std::vector<FieldMagicSpell> CollectKnownFieldSpells(const CampMenuBindings& bindings,
                                                                              CharacterId caster);
    [[nodiscard]] static std::vector<u32> CollectVitalItems(const party::Inventory& inventory);
    [[nodiscard]] static std::vector<party::GeneId> CollectUnlockedGenes(const party::PartyRoster& roster,
                                                                         CharacterId member);
    static bool SwapPartyOrder(party::PartyRoster& roster, usize index_a, usize index_b) noexcept;
    [[nodiscard]] static const Item* FindItemByStackId(const GameContent* content, ::core::StrID stack_id);
    [[nodiscard]] static const Item* FindFirstEquipCandidate(const party::PartyRoster& roster, CharacterId member,
                                                             const party::Inventory& inventory,
                                                             const GameContent* content, EquipSlot slot);
    [[nodiscard]] static std::vector<std::pair<const Item*, ::core::StrID>>
    CollectEquipCandidates(const party::PartyRoster& roster, CharacterId member, const party::Inventory& inventory,
                           const GameContent* content, EquipSlot slot);
    [[nodiscard]] static bool IsItemEligible(const Item& item, u32 char_bit) noexcept;
    [[nodiscard]] static EquipStatDelta PreviewEquipDelta(const party::PartyRoster& roster, CharacterId member,
                                                          const Item& candidate, EquipSlot slot,
                                                          const GameContent* content,
                                                          const party::Inventory* inventory = nullptr) noexcept;
    static bool EquipItem(party::PartyRoster& roster, CharacterId member, party::Inventory& inventory, const Item& item,
                          EquipSlot slot, u32 char_bit = 0u, const GameContent* content = nullptr);
    static bool UnequipItem(party::PartyRoster& roster, CharacterId member, party::Inventory& inventory, EquipSlot slot,
                            const GameContent* content = nullptr);

    // Field Magic: Cure (HP/status recovery), Warp (fast travel), Escape (exit dungeon).
    [[nodiscard]] FieldMagicRequest CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power, CharacterId caster,
                                                   CharacterId target, CampMenuBindings& bindings,
                                                   bool party_wide = false, bool full_heal = false,
                                                   bool cures_status = false, u32 ability_id = 0u);

    // Skill Note transfer & vault (consumes 1 Skill Ink (cat=0, id=88) unless free_skill_notes or Fountain Pen).
    static bool TransferSkillNote(party::PartyRoster& roster, party::Inventory& inventory, CharacterId donor,
                                  CharacterId recipient, u32 skill_id, bool free_skill_notes = false);
    static bool DepositSkillNote(party::PartyRoster& roster, party::Inventory& inventory, SkillNoteBook& notes,
                                 CharacterId donor, u32 skill_id, bool free_skill_notes = false);
    static bool WithdrawSkillNote(party::PartyRoster& roster, SkillNoteBook& notes, CharacterId recipient,
                                  u32 skill_id);

private:
    [[nodiscard]] CharacterId ActiveMember(const CampMenuBindings& bindings) const noexcept;
    [[nodiscard]] SkillNoteBook& ResolveSkillNotes(CampMenuBindings& bindings) noexcept;
    void ResetSubmenus() noexcept;
    void SyncMemoryFromBindings(const CampMenuBindings& bindings) noexcept;
    void SyncMemoryToBindings(const CampMenuBindings& bindings) const noexcept;
    void RecordMemory(const CampMenuBindings& bindings) noexcept;
    CampMenuResult HandleCancel(const CampMenuBindings& bindings) noexcept;
    void SwitchTab(CampMenuTab next_tab, const CampMenuBindings& bindings) noexcept;
    void TickItem(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickVitalItems(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickItemTarget(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickEquip(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    CampMenuResult TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    CampMenuResult TickWarpPicker(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickStatus(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickFormation(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickPartyOrder(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    void TickSkill(u32 repeated, u32 pressed, CampMenuBindings& bindings);
    CampMenuResult TickConfig(u32 repeated, u32 pressed, CampMenuBindings& bindings);

    CampMenuTab m_tab = CampMenuTab::Item;
    CampSubTab m_sub_tab = CampSubTab::Main;
    usize m_member_index = 0u;
    usize m_row = 0u;
    EquipSlot m_equip_slot = EquipSlot::Weapon;
    bool m_equip_picker_open = false;
    usize m_equip_picker_row = 0u;
    bool m_item_target_open = false;
    usize m_item_target_row = 0u;
    bool m_warp_picker_open = false;
    usize m_warp_picker_row = 0u;
    u32 m_pending_warp_ap_cost = 8u;
    u32 m_pending_warp_ability_id = 17u;
    Opt<usize> m_order_swap_from{};
    SkillNoteBook m_skill_notes{};
    bool m_needs_memory_restore = false;
    CampCursorMemory m_cursor_memory{};
    battle::FormationId m_formation = battle::FormationId::Normal;
    bool m_open = false;
    CampMenuSfx m_last_sfx = CampMenuSfx::None;
    Str m_status{};
    FieldMagicRequest m_last_magic{};
};

} // namespace bof3::menu
