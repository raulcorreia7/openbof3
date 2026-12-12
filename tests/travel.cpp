#include "scenario/travel.hpp"

#include <stdexcept>

using namespace reborn::scenario;

void check(bool success, const char* message) {
	if (!success) throw std::runtime_error(message);
}

int main() {
	const Field home{AreaId{1}, EntranceId{1}}, harbor{AreaId{2}, EntranceId{3}};
	const NodeId west{1}, east{2};
	const RouteId leave{1}, cross{2}, enter{3}, back{4};
	const Conditions open{{{FlagId{4}, true}}, {}};
	const EventId unlock{9};
	Events events({42, 3, {FlagId{4}}, {}, {{unlock, {Repeat::Once, {}, open}}}});
	World world{{{home, 32}, {west, 8}, {east, 8}, {harbor, 64}}, {
		{leave, {home.area, west, open, 1}},
		{cross, {west, east, {}, 2}},
		{enter, {east, harbor, {}, 1}},
		{back, {harbor.area, home, {}, 1}}
	}};
	Travel travel(world, home);
	const auto closed = events.save();
	check(travel.begin(cross, events, 8) == std::unexpected(TravelError::WrongOrigin), "origin");
	check(travel.begin(leave, events, 8) == std::unexpected(TravelError::Locked), "locked door");
	check(events.apply(unlock) && travel.begin(leave, events, 7) == std::unexpected(TravelError::Budget)
	      && travel.current() == Location{home}, "budget preflight");

	auto start = [&](RouteId route, Location to) {
		auto request = travel.begin(route, events, 64);
		check(request && request->destination == to, "wrong target");
		return request->ticket;
	};
	auto door = start(leave, west);
	check(events.restore(closed) && travel.tick(door, Load::Ready, events) ==
	      std::unexpected(TravelError::Locked) && travel.current() == Location{home}, "guard changed");
	check(events.apply(unlock).has_value(), "unlock again");
	door = start(leave, west);
	check(travel.begin(leave, events, 8) == std::unexpected(TravelError::Busy), "double launch");
	check(travel.tick(door, Load::Pending, events) == Progress::Loading &&
	      travel.current() == Location{home}, "premature departure");
	check(travel.tick(door, Load::Ready, events) == Progress::Arrived &&
	      travel.current() == Location{west}, "map entry");

	const auto cancelled = start(cross, east);
	check(travel.tick(cancelled, Load::Ready, events) == Progress::Moving &&
	      travel.cancel(cancelled) && travel.current() == Location{west}, "cancellation");
	const auto path = start(cross, east);
	check(!travel.cancel(cancelled) && travel.tick(cancelled, Load::Ready, events) ==
	      std::unexpected(TravelError::Stale), "stale completion");
	check(travel.tick(path, Load::Ready, events) == Progress::Moving &&
	      travel.tick(path, Load::Ready, events) == Progress::Arrived &&
	      travel.current() == Location{east}, "world path duration");
	check(travel.tick(start(enter, harbor), Load::Failed, events) ==
	      std::unexpected(TravelError::Interrupted) && travel.current() == Location{east}, "interruption");
	check(travel.tick(start(enter, harbor), Load::Ready, events) == Progress::Arrived &&
	      travel.current() == Location{harbor}, "retry at exact entrance");
	check(travel.tick(start(back, home), Load::Ready, events) == Progress::Arrived &&
	      travel.current() == Location{home}, "direct field transition");

	world.required_bytes.erase(harbor);
	try {
		Travel invalid(world, home);
	} catch (const std::invalid_argument&) {
		return 0;
	}
	throw std::runtime_error("accepted missing destination");
}
