#include "game/game.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using reborn::game::Action;
using reborn::game::Phase;
using reborn::game::State;
using reborn::game::step;

void expect(bool condition, std::string_view description) {
    if (!condition) {
        throw std::runtime_error(std::string(description));
    }
}

content::data::Campaign make_campaign() {
    const content::data::Chapter chapter{
        "River Gate", "A lantern drifts away.", "Brass Wren", "Follow the light", "Shelter the wren",
        "The river grows quiet.", 18, 4, 7,
    };
    return {
        "river-gate", "River Gate", "Follow the lost lantern.", "Nara", "Firelight", "Dew Flask",
        "The new gate opens.", "The old gate holds.", {0x112233, 0x445566, 0x778899, 0xaabbcc},
        30, 4, 10, {chapter, chapter, chapter},
    };
}

void move(const content::data::Campaign& campaign, State& state, int steps, Action direction = Action::Right) {
    for (int i = 0; i < steps; ++i) {
        step(campaign, state, direction);
    }
}

void round_trip(const content::data::Campaign& campaign, const State& state) {
    const auto bytes = reborn::game::save(campaign, state);
    const auto loaded = reborn::game::load(campaign, bytes);
    expect(reborn::game::save(campaign, loaded) == bytes, "save round trip should preserve every field");
}

void reach_battle(const content::data::Campaign& campaign, State& state) {
    move(campaign, state, 9 - state.x);
    step(campaign, state, Action::Interact);
    expect(state.phase == Phase::Battle, "field interaction should open the battle on tile 9");
}

void win(const content::data::Campaign& campaign, State& state) {
    reach_battle(campaign, state);
    for (int i = 0; i < 10 && state.phase == Phase::Battle; ++i) {
        step(campaign, state, state.charge == 2 ? Action::Secondary : Action::Primary);
    }
    expect(state.phase == Phase::Choice, "winning the battle should open the choice");
    round_trip(campaign, state);
}

void shop_and_battle() {
    const auto campaign = make_campaign();
    State state = reborn::game::start(campaign);
    expect(state.phase == Phase::Field && state.chapter == 0 && state.x == 0 && state.hp == 30 &&
               state.coins == 20 && state.message == campaign.chapters[0].intro,
           "start should set up the first chapter with full HP and 20 coins");
    const auto initial_save = reborn::game::save(campaign, state);
    step(campaign, state, Action::Left);
    step(campaign, state, Action::Interact);
    step(campaign, state, Action::Primary);
    expect(reborn::game::save(campaign, state) == initial_save, "unavailable field actions should do nothing");

    move(campaign, state, 3);
    step(campaign, state, Action::Interact);
    expect(state.phase == Phase::Shop, "shop should open on tile 3");
    round_trip(campaign, state);
    step(campaign, state, Action::Primary);
    step(campaign, state, Action::Primary);
    step(campaign, state, Action::Primary);
    expect(state.coins == 6 && state.tonics == 2, "affordable purchases should add one tonic each");
    step(campaign, state, Action::Secondary);
    expect(state.phase == Phase::Field && state.x == 3, "leaving the shop should keep the field position");

    move(campaign, state, 20);
    step(campaign, state, Action::Interact);
    expect(state.x == 10 && state.phase == Phase::Field, "tile 10 should be reachable without an encounter");
    step(campaign, state, Action::Left);
    reach_battle(campaign, state);
    round_trip(campaign, state);
    step(campaign, state, Action::Tonic);
    expect(state.tonics == 2 && state.turn == 0, "healing at full HP should preserve the tonic and turn");
    step(campaign, state, Action::Primary);
    expect(state.enemy_hp == 14 && state.hp == 26 && state.charge == 1 && state.turn == 1,
           "strike should deal base damage, add charge, and allow retaliation");
    step(campaign, state, Action::Secondary);
    expect(state.enemy_hp == 14 && state.hp == 25 && state.charge == 2 && state.turn == 2,
           "bracing should add charge and reduce damage to one quarter");
    step(campaign, state, Action::Tonic);
    expect(state.enemy_hp == 14 && state.hp == 26 && state.tonics == 1 && state.turn == 3,
           "tonic should heal up to max HP before retaliation");
    round_trip(campaign, state);
    auto resumed = reborn::game::load(campaign, reborn::game::save(campaign, state));
    step(campaign, state, Action::Secondary);
    step(campaign, resumed, Action::Secondary);
    expect(state.enemy_hp == 2 && state.hp == 22 && state.charge == 0 && state.turn == 4,
           "charged ability should spend both charges and deal triple damage");
    expect(reborn::game::save(campaign, state) == reborn::game::save(campaign, resumed),
           "resumed battle should respond deterministically");
    step(campaign, state, Action::Primary);
    expect(state.phase == Phase::Choice && state.hp == 22 && state.coins == 18 && state.enemy_hp == 0,
           "victory should grant 12 coins without retaliation");
    step(campaign, state, Action::Primary);
    expect(state.phase == Phase::Result && state.score == 1 && state.decisions == 1,
           "choice A should set the chapter decision and add to the score");
    round_trip(campaign, state);
    step(campaign, state, Action::Interact);
    expect(state.phase == Phase::Field && state.chapter == 1 && state.x == 0 && state.hp == 30 &&
               state.coins == 18 && state.tonics == 1 && state.charge == 1 && state.turn == 0,
           "next chapter should restore HP and carry forward inventory, coins, and choice A charge");
    round_trip(campaign, state);
}

void check_ending(const content::data::Campaign& campaign, std::string_view decisions, bool ending_a) {
    State state = reborn::game::start(campaign);
    for (std::size_t chapter = 0; chapter < decisions.size(); ++chapter) {
        win(campaign, state);
        const bool chose_a = decisions[chapter] == 'A';
        const int before = state.tonics;
        step(campaign, state, chose_a ? Action::Primary : Action::Secondary);
        expect(state.phase == Phase::Result, "each choice should open its chapter result");
        if (!chose_a && chapter + 1 < decisions.size()) {
            expect(state.tonics == before + 1, "choice B should award a tonic for later chapters");
        }
        round_trip(campaign, state);
        step(campaign, state, Action::Interact);
    }
    expect(state.phase == Phase::Ending && state.message == (ending_a ? campaign.ending_a : campaign.ending_b),
           "ending should follow the scored decisions with ties favoring A");
    expect(state.coins == 20 + 12 * static_cast<int>(decisions.size()), "each chapter should award its coins");
    round_trip(campaign, state);
    step(campaign, state, Action::Interact);
    expect(reborn::game::save(campaign, state) == reborn::game::save(campaign, reborn::game::start(campaign)),
           "ending interaction should start a fresh run");
}

void retry_after_defeat() {
    auto campaign = make_campaign();
    campaign.chapters[0].power = 30;
    auto state = reborn::game::start(campaign);
    reach_battle(campaign, state);
    step(campaign, state, Action::Tonic);
    expect(state.hp == 30 && state.turn == 0, "an empty inventory should preserve HP and turn");
    step(campaign, state, Action::Primary);
    expect(state.phase == Phase::Defeat && state.hp == 0 && state.enemy_hp == 14 && state.coins == 20,
           "lethal retaliation should defeat the hero without granting victory rewards");
    round_trip(campaign, state);
    step(campaign, state, Action::Interact);
    expect(reborn::game::save(campaign, state) == reborn::game::save(campaign, reborn::game::start(campaign)),
           "defeat interaction should reset the run");
}

void expect_rejected(const content::data::Campaign& campaign, std::string_view bytes) {
    try {
        reborn::game::load(campaign, bytes);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("invalid or incompatible save was accepted");
}

void save_validation() {
    const auto campaign = make_campaign();
    auto valid_state = reborn::game::start(campaign);
    const auto bytes = reborn::game::save(campaign, valid_state);
    expect_rejected(campaign, "");
    expect_rejected(campaign, bytes.substr(0, bytes.size() - 1));
    expect_rejected(campaign, bytes + "extra");
    expect_rejected(campaign, std::string(1025, 'x'));
    auto altered = bytes;
    altered[7] = '2';
    expect_rejected(campaign, altered);
    altered = bytes;
    altered[altered.find('\n') + 1] = '1';
    expect_rejected(campaign, altered);

    for (const auto field : {&content::data::Campaign::id, &content::data::Campaign::title, &content::data::Campaign::tagline,
                             &content::data::Campaign::hero, &content::data::Campaign::ability, &content::data::Campaign::item,
                             &content::data::Campaign::ending_a, &content::data::Campaign::ending_b}) {
        auto changed = campaign;
        (changed.*field).front() ^= 1;
        expect_rejected(changed, bytes);
    }
    for (const auto field : {&content::data::Campaign::max_hp, &content::data::Campaign::attack, &content::data::Campaign::heal}) {
        auto changed = campaign;
        ++(changed.*field);
        expect_rejected(changed, bytes);
    }
    for (const auto field : {&content::data::Chapter::place, &content::data::Chapter::intro, &content::data::Chapter::foe,
                             &content::data::Chapter::choice_a, &content::data::Chapter::choice_b, &content::data::Chapter::outro}) {
        auto changed = campaign;
        (changed.chapters.back().*field).front() ^= 1;
        expect_rejected(changed, bytes);
    }
    for (const auto field : {&content::data::Chapter::hp, &content::data::Chapter::power, &content::data::Chapter::price}) {
        auto changed = campaign;
        ++(changed.chapters.back().*field);
        expect_rejected(changed, bytes);
    }
    auto changed = campaign;
    ++changed.palette[0];
    expect_rejected(changed, bytes);
    changed = campaign;
    changed.chapters.push_back(changed.chapters.front());
    expect_rejected(changed, bytes);

    valid_state.charge = 3;
    try {
        reborn::game::save(campaign, valid_state);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("invalid game state was saved");
}

} // namespace

int main() {
    try {
        shop_and_battle();
        auto campaign = make_campaign();
        check_ending(campaign, "ABA", true);
        check_ending(campaign, "BAB", false);
        campaign.chapters.push_back(campaign.chapters.front());
        check_ending(campaign, "ABAB", true);
        retry_after_defeat();
        save_validation();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
