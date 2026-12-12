#pragma once

#include <content/campaign.hpp>
#include <string>
#include <string_view>

namespace reborn {
enum class Phase { Field, Shop, Battle, Choice, Result, Ending, Defeat };
enum class Action { Left, Right, Interact, Primary, Secondary, Tonic };
struct State {
    Phase phase = Phase::Field;
    int chapter = 0, x = 0, hp = 0, enemy_hp = 0, coins = 0, tonics = 0, charge = 0, score = 0;
    unsigned decisions = 0, turn = 0;
    std::string message;
};
State start(const content::data::Campaign& campaign);
void step(const content::data::Campaign& campaign, State& state, Action action);
std::string save(const content::data::Campaign& campaign, const State& state);
State load(const content::data::Campaign& campaign, std::string_view bytes);
}
