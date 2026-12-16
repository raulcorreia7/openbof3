#pragma once

#include <bof3/ability_rules.hpp>
#include <bof3/battle_party.hpp>
#include <bof3/cage_escape.hpp>
#include <bof3/camera_orbit.hpp>
#include <bof3/campaign_entry.hpp>
#include <bof3/cedar_scene.hpp>
#include <bof3/chapter_flow.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/config_menu.hpp>
#include <bof3/continue_menu.hpp>
#include <bof3/diary_menu.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/field_motion.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/menu_exit.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/name_editor.hpp>
#include <bof3/roster.hpp>
#include <bof3/scripted_battle.hpp>
#include <bof3/shop_prices.hpp>
#include <bof3/title_choice.hpp>
#include <bof3/title_sequence.hpp>
#include <bof3/whelp_scene.hpp>
#include <bof3/woods_triggers.hpp>

#include <cstdint>
#include <span>

namespace bof3 {

// Borrowed output remains valid until the next tick. A null image repeats the last display.
struct SessionFrame {
    std::uint64_t ticks{};
    const char* last_image{};
    const std::uint8_t* rgba{};
    std::uint32_t width{}, height{};
    float aspect{};
    const std::int16_t* samples{};
    std::uint32_t sample_count{};
    std::uint32_t stub_count{};
};

// Borrowed only for one tick. Menus request repeats at their own cadence.
struct SessionControls {
    void* world{};
    std::uint32_t (*repeat)(void*, std::uint32_t held, std::uint32_t pressed) noexcept {};
    void (*reset)(void*, bool clear_delay) noexcept {};
    TitleSequence* title{};
    TitleSequence::Action (*advance_title)(TitleSequence&, const TitleSequence::Input&) noexcept =
        [](TitleSequence& sequence, const TitleSequence::Input& input) noexcept { return sequence.advance(input); };
    const MenuLabels* labels{};
    TitleChoice* choice{};
    const ContinueMenu* load{};
    const DiaryMenu* diary{};
    TitleChoice::Destination (*leave_menu)(const TitleChoice&, bool, StartingRoster, int (*)(),
                                           void (*)(unsigned)) = leave_start_menu;
    NameEditor* editor{};
    ConfigMenu* config{};
    ConfigMenu::Step (*advance_config)(ConfigMenu&, ConfigMenu::Input) noexcept =
        [](ConfigMenu& menu, ConfigMenu::Input input) noexcept { return menu.advance(input); };
    TitleChoice::Notice (*begin_choice)(TitleChoice&, TitleChoice::Card, TitleChoice::Card) noexcept =
        [](TitleChoice& menu, TitleChoice::Card first, TitleChoice::Card second) noexcept {
            return menu.begin(first, second);
        };
    TitleChoice::Step (*choose)(TitleChoice&, TitleChoice::Input) noexcept =
        [](TitleChoice& menu, TitleChoice::Input input) noexcept { return menu.advance(input); };
    void (*reset_name)(NameEditor&, std::span<const NameEditor::Glyph>) =
        [](NameEditor& name, std::span<const NameEditor::Glyph> initial) { name.reset(initial); };
    NameEditor::Effects (*edit_name)(NameEditor&, NameEditor::Grid, std::span<const NameEditor::Glyph>,
                                     NameEditor::Input) noexcept =
        [](NameEditor& name, NameEditor::Grid grid, std::span<const NameEditor::Glyph> fallback,
           NameEditor::Input input) noexcept { return name.advance(grid, fallback, input); };

    CageEscape* cage{};
    CageEscape::Cue (*advance_cage)(CageEscape&, const CageEscape::Input&) noexcept =
        [](CageEscape& scene, const CageEscape::Input& input) noexcept { return scene.advance(input); };
    CameraOrbit* orbit{};
    CameraOrbit::Effect (*advance_orbit)(CameraOrbit&, CameraOrbit::Range, CameraOrbit::Input) noexcept =
        [](CameraOrbit& orbit, CameraOrbit::Range range, CameraOrbit::Input input) noexcept {
            return orbit.advance(range, input);
        };
    const ChapterFlow* chapters{};
    CampaignEntry* entry{};
    void (*advance_entry)(CampaignEntry&, CampaignEntry::Event) noexcept =
        [](CampaignEntry& entry, CampaignEntry::Event event) noexcept { entry.advance(event); };
    const WoodsTriggers* woods{};
    WoodsEvent (*woods_hit)(const WoodsTriggers&, WoodsTriggers::Input) noexcept =
        [](const WoodsTriggers& triggers, WoodsTriggers::Input input) noexcept {
            return WoodsTriggers::test(triggers.rules, input);
        };
    const MineTriggers* mine{};
    MineTriggers::Effect (*mine_step)(const MineTriggers&, unsigned, unsigned, int,
                                      std::span<const std::uint8_t>) noexcept =
        [](const MineTriggers& triggers, unsigned area, unsigned room, int column,
           std::span<const std::uint8_t> flags) noexcept { return triggers.test(area, room, column, flags); };
    const PartyRoster* roster{};
    const FieldControls* field{};
    WalkingParty walkers{};
    const InventoryRules* inventory{};
    const ShopPrices* shop{};
    const AbilityRules* abilities{};
    const CombatFormulas* combat{};
    BattleParty* lineup{};
    ScriptedBattle* battle{};
    bool (*advance_battle)(ScriptedBattle&, ScriptedBattle::Event) noexcept =
        [](ScriptedBattle& battle, ScriptedBattle::Event event) noexcept { return battle.advance(event); };
    CedarScene* cedar{};
    CedarScene::Cue (*advance_cedar)(CedarScene&, CedarScene::Input) noexcept =
        [](CedarScene& scene, CedarScene::Input input) noexcept { return scene.advance(input); };
    WhelpScene* whelp{};
    WhelpScene::Effects (*advance_whelp)(WhelpScene&, const WhelpScene::Input&, bool) noexcept =
        [](WhelpScene& scene, const WhelpScene::Input& input, bool rolled) noexcept {
            return scene.advance(input, rolled);
        };

    [[nodiscard]] bool valid() const noexcept {
        return cage && advance_cage && world && repeat && reset && title && advance_title && labels && choice && load &&
               load->valid() && diary && diary->valid() && begin_choice && choose && leave_menu && editor &&
               reset_name && edit_name && config && advance_config && chapters && chapters->select && entry &&
               advance_entry && woods && woods_hit && mine && mine_step && roster && roster->valid() && field &&
               field->valid() && walkers.valid() && inventory && inventory->valid() && shop && shop->valid() &&
               abilities && abilities->valid() && combat && combat->valid() && lineup && battle && advance_battle &&
               cedar && advance_cedar && whelp && advance_whelp && orbit && advance_orbit;
    }
};

struct SessionPad {
    SessionControls controls{};
    bool up{}, down{}, left{}, right{};
    bool confirm{}, cancel{}, menu{}, select{}, west{}, north{};
    bool previous{}, next{}, action{}, leader{}, l3{}, r3{};
};

struct Session {
    static constexpr std::uint64_t schema = 0x424f463353455301ULL;
    static constexpr std::uint32_t version = 28;
    enum class OpenError : std::uint32_t { Incompatible, Media, Verification, Startup, None };
    std::uint32_t abi_version{version};
    std::uint32_t struct_size{sizeof(Session)};
    std::uint32_t sample_rate{};
    double tick_rate{};
    void* instance{};
    bool (*bind_profile)(void*, const char*) noexcept {};
    bool (*tick)(void*, const SessionPad*, SessionFrame*) noexcept {};
    void (*destroy)(void*) noexcept {};
    // A provider that rejects the ABI must leave the caller's storage untouched.
    OpenError open_error{OpenError::Incompatible};

    [[nodiscard]] bool valid() const noexcept {
        return abi_version == version && struct_size >= sizeof(Session) && sample_rate && tick_rate > 0 && instance &&
               bind_profile && tick && destroy;
    }
};
} // namespace bof3

extern "C" bool bof3_open_session(const char* path, bof3::Session* session) noexcept;
