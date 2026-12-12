#pragma once

#include "battle/battle.hpp"
#include "ui/panel.hpp"

namespace reborn::ui {
// Two combatants, one result per action. The rules resolve exactly once per turn.
// Rendering samples the recorded results without drawing from the simulation RNG.
class Duel {
public:
	using Time = std::chrono::milliseconds;
	Duel(BattleRules rules, BattleState initial, AbilityId ability);
	bool act(Time now);
	bool busy(Time now) const;
	bool finished() const;
	const BattleState& state() const { return current; }
	void draw(Panel, Time now, bool reduced_motion) const;

private:
	struct Beat {
		ActionResult result;
		BattleState before;
	};
	BattleRules rules;
	BattleState current;
	AbilityId ability;
	std::vector<Beat> beats;
	Time started{};
};
}
