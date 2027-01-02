#include "games/bof3/bridge/ext/ui_action_router.hpp"

#include <engine/core/hash.hpp>

#include "games/bof3/bridge/ext/ui_rml_bridge.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace bof3::bridge {
namespace {

constexpr u8 kAccessories = 3u;
constexpr u8 kVitalItems = 4u;
constexpr std::array<StrView, 6> kCampTabs{{
    "Item",
    "Equip",
    "Status",
    "Skill",
    "Formation",
    "Config",
}};

[[nodiscard]] constexpr u64 HashAction(StrView name) noexcept {
    return ::core::Fnv1a64Str(name);
}

constexpr u64 kActTitleNewGame = HashAction("title.new_game");
constexpr u64 kActTitleContinue = HashAction("title.continue");
constexpr u64 kActTitleConfirm = HashAction("title.confirm");

constexpr u64 kActFieldOpenCamp = HashAction("field.open_camp");
constexpr u64 kActFieldOpenMap = HashAction("field.open_map");

constexpr u64 kActDialogueAdvance = HashAction("dialogue.advance");
constexpr u64 kActDialogueConfirm = HashAction("dialogue.confirm");
constexpr u64 kActDialogueCancel = HashAction("dialogue.cancel");
constexpr u64 kActDialogueChoiceUp = HashAction("dialogue.choice_up");
constexpr u64 kActDialogueChoiceDown = HashAction("dialogue.choice_down");
constexpr u64 kActDialogueChoiceSelect = HashAction("dialogue.choice_select");

constexpr u64 kActCampTabItem = HashAction("camp.tab_item");
constexpr u64 kActCampTabEquip = HashAction("camp.tab_equip");
constexpr u64 kActCampTabStatus = HashAction("camp.tab_status");
constexpr u64 kActCampTabSkill = HashAction("camp.tab_skill");
constexpr u64 kActCampTabFormation = HashAction("camp.tab_formation");
constexpr u64 kActCampTabConfig = HashAction("camp.tab_config");
constexpr u64 kActCampTabPrev = HashAction("camp.tab_prev");
constexpr u64 kActCampTabNext = HashAction("camp.tab_next");
constexpr u64 kActCampItemCat0 = HashAction("camp.item_cat_0");
constexpr u64 kActCampItemCat1 = HashAction("camp.item_cat_1");
constexpr u64 kActCampItemCat2 = HashAction("camp.item_cat_2");
constexpr u64 kActCampItemCat3 = HashAction("camp.item_cat_3");
constexpr u64 kActCampItemCat4 = HashAction("camp.item_cat_4");
constexpr u64 kActCampConfirm = HashAction("camp.confirm");
constexpr u64 kActCampCancel = HashAction("camp.cancel");
constexpr u64 kActCampClose = HashAction("camp.close");
constexpr u64 kActCampUp = HashAction("camp.up");
constexpr u64 kActCampDown = HashAction("camp.down");
constexpr u64 kActCampLeft = HashAction("camp.left");
constexpr u64 kActCampRight = HashAction("camp.right");

constexpr u64 kActBattleAttack = HashAction("battle.cmd_attack");
constexpr u64 kActBattleAbility = HashAction("battle.cmd_ability");
constexpr u64 kActBattleItem = HashAction("battle.cmd_item");
constexpr u64 kActBattleGene = HashAction("battle.cmd_gene");
constexpr u64 kActBattleDefend = HashAction("battle.cmd_defend");
constexpr u64 kActBattleRun = HashAction("battle.cmd_run");
constexpr u64 kActBattleTargetPrev = HashAction("battle.target_prev");
constexpr u64 kActBattleTargetNext = HashAction("battle.target_next");
constexpr u64 kActBattleTargetConfirm = HashAction("battle.target_confirm");
constexpr u64 kActBattleGeneSelect = HashAction("battle.gene_select");
constexpr u64 kActBattleCancel = HashAction("battle.cancel");
constexpr u64 kActBattleConfirm = HashAction("battle.confirm");

} // namespace

void UiActionRouter::SetVanillaMode(bool vanilla) noexcept {
    m_vanilla = vanilla;
    if (m_vanilla) m_pulses.clear();
}

void UiActionRouter::Reset() noexcept {
    m_state = {};
    m_pulses.clear();
}

void UiActionRouter::PushPulse(u32 input_mask, u8 frames) {
    if (m_vanilla || input_mask == 0u || frames == 0u) return;
    if (m_pulses.size() >= kMaxQueuedPulses) m_pulses.pop_front();
    m_pulses.push_back(PadPulse{.mask = input_mask, .frames = frames});
}

void UiActionRouter::CycleCampTab(i32 delta) noexcept {
    i32 idx = 0;
    for (i32 i = 0; std::cmp_less(i, kCampTabs.size()); ++i) {
        if (kCampTabs[static_cast<::core::usize>(i)] == m_state.camp_active_tab) {
            idx = i;
            break;
        }
    }
    const i32 count = static_cast<i32>(kCampTabs.size());
    idx = (idx + delta % count + count) % count;
    m_state.camp_active_tab = kCampTabs[static_cast<::core::usize>(idx)];
}

u32 UiActionRouter::DrainActions(const sdk::HostServiceTable* services) {
    if (m_vanilla || services == nullptr) return 0u;
    u32 count = 0u;
    sdk::UiActionEvent ev{};
    while (count < kMaxActionsPerTick && sdk::PollUiAction(services, ev)) {
        HandleAction(ev);
        ++count;
    }
    return count;
}

void UiActionRouter::HandleAction(const sdk::UiActionEvent& ev) {
    if (m_vanilla) return;
    ++m_state.actions_processed;

    switch (ev.element_hash) {
    case kActTitleNewGame:
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActTitleContinue:
        PushPulse(sdk::kInputDown, 1u);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActTitleConfirm:
        PushPulse(sdk::kInputConfirm, 2u);
        break;

    case kActFieldOpenCamp:
        PushPulse(UiRmlBridge::FieldCampInput(), 2u);
        break;
    case kActFieldOpenMap:
        PushPulse(sdk::kInputSelect, 2u);
        break;

    case kActDialogueAdvance:
    case kActDialogueConfirm:
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActDialogueCancel:
        PushPulse(sdk::kInputCancel, 2u);
        break;
    case kActDialogueChoiceUp:
        m_state.dialogue_choice_index = std::max(0, m_state.dialogue_choice_index - 1);
        PushPulse(sdk::kInputUp, 1u);
        break;
    case kActDialogueChoiceDown:
        ++m_state.dialogue_choice_index;
        PushPulse(sdk::kInputDown, 1u);
        break;
    case kActDialogueChoiceSelect:
        if (!UiRmlBridge::SelectDialogueChoice(ev.value_i64)) break;
        m_state.dialogue_choice_index = static_cast<i32>(ev.value_i64);
        PushPulse(sdk::kInputConfirm, 2u);
        break;

    case kActCampTabItem:
        m_state.camp_active_tab = "Item";
        break;
    case kActCampTabEquip:
        m_state.camp_active_tab = "Equip";
        break;
    case kActCampTabStatus:
        m_state.camp_active_tab = "Status";
        break;
    case kActCampTabSkill:
        m_state.camp_active_tab = "Skill";
        break;
    case kActCampTabFormation:
        m_state.camp_active_tab = "Formation";
        break;
    case kActCampTabConfig:
        m_state.camp_active_tab = "Config";
        break;
    case kActCampTabPrev:
        CycleCampTab(-1);
        PushPulse(sdk::kInputPrevious, 1u);
        break;
    case kActCampTabNext:
        CycleCampTab(1);
        PushPulse(sdk::kInputNext, 1u);
        break;
    case kActCampItemCat0:
        m_state.camp_item_category = 0u;
        break;
    case kActCampItemCat1:
        m_state.camp_item_category = 1u;
        break;
    case kActCampItemCat2:
        m_state.camp_item_category = 2u;
        break;
    case kActCampItemCat3:
        m_state.camp_item_category = kAccessories;
        break;
    case kActCampItemCat4:
        m_state.camp_item_category = kVitalItems;
        break;
    case kActCampConfirm:
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActCampCancel:
    case kActCampClose:
        PushPulse(sdk::kInputCancel, 2u);
        break;
    case kActCampUp:
        PushPulse(sdk::kInputUp, 1u);
        break;
    case kActCampDown:
        PushPulse(sdk::kInputDown, 1u);
        break;
    case kActCampLeft:
        PushPulse(sdk::kInputLeft, 1u);
        break;
    case kActCampRight:
        PushPulse(sdk::kInputRight, 1u);
        break;

    case kActBattleAttack:
        m_state.battle_command_phase = "attack";
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleAbility:
        m_state.battle_command_phase = "ability";
        PushPulse(sdk::kInputUp, 1u);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleItem:
        m_state.battle_command_phase = "item";
        PushPulse(sdk::kInputRight, 1u);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleGene:
        m_state.battle_command_phase = "gene";
        PushPulse(sdk::kInputLeft, 1u);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleDefend:
        m_state.battle_command_phase = "defend";
        PushPulse(sdk::kInputDown, 1u);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleRun:
        m_state.battle_command_phase = "run";
        PushPulse(sdk::kInputPrevious, 1u);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleTargetPrev:
        m_state.selected_enemy_index = std::max(0, m_state.selected_enemy_index - 1);
        PushPulse(sdk::kInputLeft, 1u);
        break;
    case kActBattleTargetNext:
        ++m_state.selected_enemy_index;
        PushPulse(sdk::kInputRight, 1u);
        break;
    case kActBattleTargetConfirm:
    case kActBattleConfirm:
        m_state.battle_command_phase = "root";
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleGeneSelect:
        m_state.selected_gene_index = static_cast<i32>(ev.value_i64);
        PushPulse(sdk::kInputConfirm, 2u);
        break;
    case kActBattleCancel:
        m_state.battle_command_phase = "root";
        PushPulse(sdk::kInputCancel, 2u);
        break;
    default:
        break;
    }
}

u32 UiActionRouter::ConsumeSyntheticInputMask() noexcept {
    if (m_vanilla || m_pulses.empty()) return 0u;
    PadPulse& front = m_pulses.front();
    const u32 mask = front.mask;
    if (front.frames <= 1u) {
        m_pulses.pop_front();
    } else {
        --front.frames;
    }
    return mask;
}

} // namespace bof3::bridge
