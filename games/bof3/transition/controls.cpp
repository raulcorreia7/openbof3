#include <bof3/session_controls.hpp>
#include <bof3/types.hpp>

#include "ability_session.h"
#include "cage.hpp"
#include "cedar.hpp"
#include "console/bus/console.h"
#include "orbit.hpp"
#include "roster.h"
#include "scripted.hpp"
#include "session_chapter.h"
#include "session_combat.h"
#include "session_field.h"
#include "session_formation.h"
#include "session_inventory.h"
#include "session_labels.h"
#include "session_pace.h"
#include "session_play_clock.h"
#include "session_scenario_conditions.h"
#include "session_scenario_variables.h"
#include "session_shop.h"
#include "session_title.h"
#include "whelp.hpp"
#include "woods.hpp"

using bof3::u16;
using bof3::u32;

const bof3::PlayClock& session_play_clock() {
    return *psx::ActiveConsole()->controls->story.clock;
}

const bof3::ScenarioConditions& session_scenario_conditions() {
    return *psx::ActiveConsole()->controls->story.conditions;
}

const bof3::ScenarioVariables& session_scenario_variables() {
    return *psx::ActiveConsole()->controls->story.variables;
}

extern "C" SessionSceneFrame* session_scene_frame() {
    return &psx::ActiveConsole()->scene;
}

const bof3::MenuLabels& session_labels() {
    return *psx::ActiveConsole()->controls->menu.labels;
}

EncounterChanges session_battle(EncounterEvent input) {
    return bof3::transition::dispatch_battle(psx::ActiveConsole()->controls->combat, input);
}

CageUpdate session_cage(CageInput input) {
    return bof3::transition::dispatch_cage(psx::ActiveConsole()->controls->story, input);
}

OrbitUpdate session_orbit(OrbitInput input) {
    return bof3::transition::dispatch_orbit(psx::ActiveConsole()->controls->field, input);
}

WoodsHit session_woods(WoodsInput input) {
    return bof3::transition::dispatch_woods(psx::ActiveConsole()->controls->story, input);
}

MineHit session_mine_step(bof3::u32 area, bof3::u32 room, bof3::i32 column, const bof3::u8* flags, bof3::u32 size) {
    const auto& controls = psx::ActiveConsole()->controls->story;
    const auto hit = controls.mine_step(*controls.mine, area, room, column, {flags, size});
    return {hit.scene, hit.blocks_step, hit.script_active};
}

ChapterStart session_chapter_start(bof3::u32 chapter, bof3::i32 advance) {
    return bof3::transition::chapter_start(*psx::ActiveConsole()->controls->story.chapters, chapter, advance != 0);
}

const bof3::PartyRoster& session_roster() {
    return *psx::ActiveConsole()->controls->field.roster;
}

const bof3::InventoryRules& session_inventory() {
    return *psx::ActiveConsole()->controls->combat.inventory;
}

const bof3::ShopPrices& session_shop() {
    return *psx::ActiveConsole()->controls->combat.shop;
}

const bof3::AbilityRules& session_abilities() {
    return *psx::ActiveConsole()->controls->combat.abilities;
}

const bof3::CombatFormulas& session_combat() {
    return *psx::ActiveConsole()->controls->combat.formulas;
}

bof3::BattleMembers session_battle_members() {
    return psx::ActiveConsole()->controls->combat.members;
}

bof3::PartyGather& session_party_gather() {
    return *psx::ActiveConsole()->controls->combat.gather;
}

bof3::WalkingParty session_walkers() {
    return psx::ActiveConsole()->controls->field.walkers;
}

bof3::EncounterPacing::Progress& session_pace() {
    return *psx::ActiveConsole()->controls->field.pace;
}

const bof3::FieldControls& session_field_controls() {
    return *psx::ActiveConsole()->controls->field.rules;
}

bof3::TurnRamps& session_turn_ramps() {
    return *psx::ActiveConsole()->controls->field.turns;
}

CedarUpdate session_cedar(CedarInput input) {
    return bof3::transition::dispatch_cedar(psx::ActiveConsole()->controls->story, input);
}

void session_whelp_reset() {
    psx::ActiveConsole()->controls->story.whelp->invalidate();
}

void session_whelp_prepare(WhelpDispatch* frame) {
    bof3::transition::prepare_whelp(psx::ActiveConsole()->controls->story, *frame);
}

bof3::i32 session_whelp_commit(WhelpSequence sequence, const WhelpUpdate* update) {
    return bof3::transition::commit_whelp(psx::ActiveConsole()->controls->story, sequence, *update);
}

WhelpUpdate session_whelp(WhelpDispatch input) {
    return bof3::transition::dispatch_whelp(psx::ActiveConsole()->controls->story, input);
}

// Called synchronously by the original input consumers on the running game fiber.
extern "C" bof3::i32 session_repeat(bof3::u32 held, bof3::u32 pressed) noexcept {
    const auto& controls = psx::ActiveConsole()->controls->input;
    return static_cast<bof3::i32>(controls.repeat(controls.world, held, pressed));
}

extern "C" void session_repeat_reset(bof3::i32 clear_delay) noexcept {
    const auto& controls = psx::ActiveConsole()->controls->input;
    controls.reset(controls.world, clear_delay != 0);
}

static TitleFrame session_title_snapshot(const bof3::TitleFades& fades) noexcept {
    TitleFrame frame{};
    frame.scroll = fades.scroll;
    frame.marker = fades.marker_brightness();
    frame.prompt = static_cast<bof3::u32>(fades.prompt);
    frame.primary = fades.primary;
    frame.secondary = fades.secondary;
    return frame;
}

extern "C" {
void session_title_load();
void session_title_prompt();
void session_title_fade();
void session_title_watch();
void session_title_draw();
void session_title_end();
void session_title_clear();
void session_title_select();
void session_title_leave();

void session_title_reset() noexcept {
    psx::ActiveConsole()->controls->menu.title->reset();
}

using TitleEffect = void (*)();

void session_title_commit(u16 phase, u32 timer, TitleEffect effect) noexcept {
    auto& title = *psx::ActiveConsole()->controls->menu.title;
    title.phase = static_cast<bof3::TitleSequence::Phase>(phase);
    title.remaining = timer;
    if (effect == session_title_load) title.fades.begin();
    if (effect == session_title_prompt) title.fades.open_prompt();
    if (effect == session_title_watch) title.fades = {};
}

TitleFrame session_title_frame(bof3::i32 left) {
    auto& fades = psx::ActiveConsole()->controls->menu.title->fades;
    const auto tiles = fades.advance(left);
    TitleFrame frame = session_title_snapshot(fades);
    std::ranges::copy(tiles, frame.tiles);
    return frame;
}

TitleFrame session_title_view(void) {
    const auto& fades = psx::ActiveConsole()->controls->menu.title->fades;
    return session_title_snapshot(fades);
}

TitleEffect session_title_step(bof3::i32 enabled, bof3::i32 start, bof3::i32 ready, bof3::i32 window_idle,
                               bof3::i32 main_idle, bof3::i32 action, u16* phase, u32* timer) noexcept {
    const auto& controls = psx::ActiveConsole()->controls->menu;
    // A load or scene change can suspend the effect for many ticks.
    // The current phase stays observable until the game thread resumes.
    auto title = *controls.title;
    const auto effect = controls.advance_title(
        title, {enabled != 0, start != 0, ready != 0, window_idle != 0, main_idle != 0, title.fades.prompt_open(),
                title.fades.mural == bof3::TitleFades::Phase::Full, action != 0});
    *phase = static_cast<u16>(title.phase);
    *timer = title.remaining;
    using enum bof3::TitleSequence::Action;
    switch (effect) {
    case Wait:
        return nullptr;
    case Load:
        return session_title_load;
    case OpenPrompt:
        return session_title_prompt;
    case FadeToAttract:
        return session_title_fade;
    case StartAttract:
        return session_title_watch;
    case DrawChoice:
        return session_title_draw;
    case EndAttract:
        return session_title_end;
    case ClearChoice:
        return session_title_clear;
    case Select:
        return session_title_select;
    case Leave:
        return session_title_leave;
    }
    return nullptr;
}
}
