#pragma once

#include "scenario/events.hpp"

#include <compare>
#include <optional>
#include <variant>

namespace reborn::scenario {

enum class AreaId : std::uint32_t {};
enum class NodeId : std::uint32_t {};
enum class EntranceId : std::uint32_t {};
enum class RouteId : std::uint32_t {};
enum class Ticket : std::uint64_t {};

struct Field {
	AreaId area;
	EntranceId entrance;
	auto operator<=>(const Field&) const = default;
};
using Location = std::variant<Field, NodeId>;
using Origin = std::variant<AreaId, NodeId>;

// Directed door, map exit or world path. Duration counts ready ticks only.
struct Route {
	Origin from;
	Location to;
	Conditions guards;
	std::uint32_t ticks;
};

struct World {
	std::map<Location, std::uint64_t> required_bytes;
	std::map<RouteId, Route> routes;
};

struct Request {
	Ticket ticket;
	Location destination;
};
enum class Load { Pending, Ready, Failed };
enum class TravelError { Busy, Unknown, WrongOrigin, Locked, Budget, Stale, Interrupted };
enum class Progress { Loading, Moving, Arrived };

class Travel {
public:
	// Throws invalid_argument for unknown endpoints, invalid IDs or zero durations.
	Travel(World world, Location start);
	[[nodiscard]] Location current() const { return current_; }

	// The host stages destination resources with the returned ticket.
	// Current stays active until Arrived. Discard staged data on failure.
	[[nodiscard]] std::expected<Request, TravelError>
	begin(RouteId id, const Events& events, std::uint64_t available_bytes);
	[[nodiscard]] std::expected<Progress, TravelError>
	tick(Ticket ticket, Load load, const Events& events);
	[[nodiscard]] bool cancel(Ticket ticket);

private:
	struct Journey {
		RouteId route;
		std::uint32_t remaining;
	};
	World world_;
	Location current_;
	std::optional<Journey> pending_;
	std::uint64_t generation_ = 0;
};

}
