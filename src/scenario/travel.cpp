#include "scenario/travel.hpp"

#include <stdexcept>
#include <utility>

namespace reborn::scenario {
namespace {

Origin origin(Location location) {
	if (auto field = std::get_if<Field>(&location)) return field->area;
	return std::get<NodeId>(location);
}

bool valid(Location location) {
	if (auto field = std::get_if<Field>(&location)) {
		return field->area != AreaId{} && field->entrance != EntranceId{};
	}
	return std::get<NodeId>(location) != NodeId{};
}

}

Travel::Travel(World world, Location start) : world_(std::move(world)), current_(start) {
	if (!world_.required_bytes.contains(start)) throw std::invalid_argument("Unknown starting location");

	std::set<Origin> origins;
	for (const auto& [location, bytes] : world_.required_bytes) {
		if (!valid(location)) throw std::invalid_argument("Invalid location");
		origins.insert(origin(location));
	}
	for (const auto& [id, route] : world_.routes) {
		if (id == RouteId{} || !route.ticks || !origins.contains(route.from) ||
		    !world_.required_bytes.contains(route.to)) {
			throw std::invalid_argument("Invalid travel route");
		}
	}
}

std::expected<Request, TravelError>
Travel::begin(RouteId id, const Events& events, std::uint64_t available_bytes) {
	if (pending_) return std::unexpected(TravelError::Busy);
	const auto found = world_.routes.find(id);
	if (found == world_.routes.end()) return std::unexpected(TravelError::Unknown);

	const auto& route = found->second;
	if (route.from != origin(current_)) return std::unexpected(TravelError::WrongOrigin);
	if (!events.matches(route.guards)) return std::unexpected(TravelError::Locked);
	if (world_.required_bytes.at(route.to) > available_bytes) return std::unexpected(TravelError::Budget);

	pending_ = Journey{id, route.ticks};
	return Request{Ticket{++generation_}, route.to};
}

std::expected<Progress, TravelError>
Travel::tick(Ticket ticket, Load load, const Events& events) {
	if (!pending_ || ticket != Ticket{generation_}) return std::unexpected(TravelError::Stale);
	if (load == Load::Pending) return Progress::Loading;
	if (load != Load::Ready) {
		pending_.reset();
		return std::unexpected(TravelError::Interrupted);
	}

	const auto& route = world_.routes.at(pending_->route);
	if (!events.matches(route.guards)) {
		pending_.reset();
		return std::unexpected(TravelError::Locked);
	}
	if (--pending_->remaining) return Progress::Moving;
	current_ = route.to;
	pending_.reset();
	return Progress::Arrived;
}

bool Travel::cancel(Ticket ticket) {
	if (!pending_ || ticket != Ticket{generation_}) return false;
	pending_.reset();
	return true;
}

}
