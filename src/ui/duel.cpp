#include "ui/duel.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace reborn::ui {
namespace {
using namespace std::chrono_literals;
constexpr auto duration = 600ms;
constexpr auto impact = 200ms;
constexpr auto settle = 400ms;
}

Duel::Duel(BattleRules rules, BattleState initial, AbilityId ability)
	: rules(std::move(rules)), current(std::move(initial)), ability(ability) {
	if (!valid(this->rules, current) || this->rules.slots.size() != 2 ||
	    this->rules.slots[0].side != Side::Party || this->rules.slots[1].side != Side::Enemy ||
	    !this->rules.abilities.contains(ability))
		throw std::invalid_argument("Invalid duel");
}

bool Duel::finished() const {
	return std::ranges::any_of(current.members, [](const auto& member) { return !member.second.hp; });
}

bool Duel::busy(Time now) const {
	return !beats.empty() && now - started < duration * int(beats.size());
}

bool Duel::act(Time now) {
	if (busy(now) || finished()) return false;
	const auto hero = rules.slots[0].id;
	const auto rival = rules.slots[1].id;
	auto next = current;
	const auto order = turn_order(rules, next, {{hero, ability}});
	if (!order || order->empty()) return false;

	std::vector<Beat> actions;
	for (const auto actor : *order) {
		const auto target = actor == hero ? rival : hero;
		auto before = next;
		const auto results = resolve(rules, next, {actor, ability, {target}});
		if (!results) return false;
		actions.push_back({results->front(), std::move(before)});
		if (!next.members.at(target).hp) break;
	}
	current = std::move(next);
	beats = std::move(actions);
	started = now;
	return true;
}

void Duel::draw(Panel panel, Time now, bool reduced_motion) const {
	using namespace presentation;
	const auto elapsed = std::max(0ms, now - started);
	const auto index = std::size_t(elapsed / duration);
	const auto beat = index < beats.size() ? &beats[index] : nullptr;
	const auto phase = elapsed % duration;
	const auto snapshot = index + (phase >= impact);
	const auto& visible = snapshot < beats.size() ? beats[snapshot].before : current;

	auto& scene = panel.scene;
	std::erase_if(scene.draws, [](const auto& draw) { return draw.layer == 1; });
	const int scale = panel.view.scale;
	const int width = panel.width();
	const int bottom = panel.height() - 34;
	panel.box(0, bottom, width, 34, ink);
	std::string prompt = "ENTER   ACT";
	if (beat) prompt = beat->result.target == rules.slots[1].id ? "TRAVELER" : "LOOKOUT";
	else if (finished()) prompt = visible.members.at(rules.slots[0].id).hp ? "WON    ENTER   RETURN" : "LOST    ENTER   RETURN";
	panel.text(12, bottom + 12, prompt, gold);

	for (int i = 0; i < 2; ++i) {
		const auto& slot = rules.slots[i];
		const int hp = visible.members.at(slot.id).hp;
		const int left = i ? width - 152 : 0;
		panel.box(left, 0, 152, 42, ink);
		panel.text(left + 8, 8, i ? "LOOKOUT" : "TRAVELER", paper);
		panel.text(left + 96, 8, std::to_string(hp), gold);
		panel.box(left + 8, 26, 136, 6, {64, 71, 96});
		if (hp) panel.box(left + 8, 26, 136 * hp / slot.max_hp, 6, {107, 218, 183});

		const int center = width * (i ? 3 : 1) / 4;
		const bool target = beat && beat->result.target == slot.id;
		const bool contact = target && phase >= impact && phase < settle;
		const int sign = i ? -1 : 1;
		int offset = 0;
		if (beat && !reduced_motion) {
			if (!target && phase < settle) offset = sign * int(200 - std::abs(phase.count() - 200)) / 5;
			if (contact && beat->result.hit) offset = -sign * int((settle - phase).count()) / 12;
		}
		if (hp || contact) {
			const auto sprite = figure(i ? Figure::Lookout : Figure::Traveler, 4 * scale);
			scene.draws.push_back({2, i, scene.camera.x + panel.view.safe.x + (center + offset - 22) * scale,
			                       scene.camera.y + panel.view.safe.y + 98 * scale, sprite});
		}
		if (contact) {
			const auto& result = beat->result;
			panel.box(center - 30, 66, 60, 22, ink);
			panel.text(center - 20, 72, result.hit ? std::to_string(-result.hp_delta) : "MISS", gold);
			if (result.hit && !reduced_motion) {
				panel.box(center - 12, 118, 24, 4, gold);
				panel.box(center - 2, 108, 4, 24, paper);
			}
		}
	}
}
}
