#include "mapgen/TransportDemand.hpp"

#include <algorithm>
#include <cmath>

#include "mapgen/Map.hpp"

namespace {
auto edgeKey(std::size_t a, std::size_t b) {
  return std::pair{std::min(a, b), std::max(a, b)};
}

unsigned units(float load) {
  return static_cast<unsigned>(std::lround(load));
}

float freightProduction(LocationType type) {
  switch (type) {
  case PORT: return 1.6f;
  case AGRO:
  case MINE:
  case FISHERY: return 1.3f;
  case FORT: return 0.25f;
  default: return 0.75f;
  }
}

// These factors model relative demand. The units are for the existing road and
// crossing styles, with budgets shared among reachable destinations.
struct Market {
  const City* city;
  float mass;
  TripDemand choices;

  TripDemand departures() const {
    return {9.f * mass, 7.f * mass * freightProduction(city->type)};
  }
};

TripDemand attraction(const Market& from, const Market& to, float cost) {
  const auto decay = [](float tripCost, float scale) {
    const auto distance = tripCost / scale;
    return 1.f / (1.f + distance * distance);
  };
  const float complement = from.city->type == to.city->type && from.city->type != PORT ? 0.45f : 1.f;
  return {to.mass * (to.city->type == FORT ? 0.55f : 1.f) * decay(cost, 24.f),
          to.mass * complement * decay(cost, 19.f)};
}

TripDemand assigned(const Market& origin, TripDemand choice) {
  const auto budget = origin.departures();
  return {budget.passengers * choice.passengers / std::max(1.f, origin.choices.passengers),
          budget.freight * choice.freight / std::max(1.f, origin.choices.freight)};
}
}

void TransportDemand::index(const Map& map) {
  regions.reserve(map.regions.size());
  for (const auto* region : map.regions) regions.emplace(region, regions.size());
  regionalLoad.resize(regions.size());
}

void TransportDemand::addRoute(const Road& road, float load) {
  auto previous = regions.end();
  for (const auto* region : road.regions) {
    const auto next = regions.find(region);
    if (next != regions.end()) {
      regionalLoad[next->second] += load;
      if (previous != regions.end() && previous->second != next->second) {
        edgeLoads[edgeKey(previous->second, next->second)] += load;
      }
    }
    previous = next;
  }
}

TransportDemand TransportDemand::countRoutes(const Map& map) {
  TransportDemand result;
  if (map.roads.empty()) return result;
  result.index(map);
  for (const auto* road : map.roads) {
    if (road) result.addRoute(*road, 1.f);
  }
  return result;
}

void TransportDemand::rebuild(const Map& map) {
  *this = {};
  index(map);

  std::unordered_map<const Region*, std::size_t> marketIndex;
  std::vector<Market> markets;
  for (const auto* city : map.cities) {
    marketIndex.emplace(city->region, markets.size());
    markets.push_back({city, std::sqrt(std::max(1, city->population) / 1000.f), {}});
  }
  const float cellWidth = std::sqrt(std::max(1.0, map.worldSize.x * map.worldSize.y) /
                                    std::max<std::size_t>(1, map.regions.size()));
  struct Journey {
    const Road* road;
    std::size_t from, to;
    TripDemand outward, inward;
  };
  std::vector<Journey> journeys;
  std::map<Edge, const Road*> shortest;
  for (const auto* road : map.roads) {
    if (!road || road->regions.size() < 2) continue;
    const auto from = marketIndex.find(road->regions.front());
    const auto to = marketIndex.find(road->regions.back());
    if (from == marketIndex.end() || to == marketIndex.end()) {
      // The service tracks to lighthouses and other landmarks carry a little traffic.
      addRoute(*road, 1.f);
      continue;
    }
    if (from->second == to->second || !std::isfinite(road->cost) || road->cost < 0.f) continue;
    const auto [it, added] = shortest.try_emplace(edgeKey(from->second, to->second), road);
    if (!added && road->cost < it->second->cost) it->second = road;
  }
  for (const auto& [key, road] : shortest) {
    auto& from = markets[key.first];
    auto& to = markets[key.second];
    const auto cost = road->cost / std::max(1.f, cellWidth);
    const auto outward = attraction(from, to, cost);
    const auto inward = attraction(to, from, cost);
    from.choices.passengers += outward.passengers;
    from.choices.freight += outward.freight;
    to.choices.passengers += inward.passengers;
    to.choices.freight += inward.freight;
    journeys.push_back({road, key.first, key.second, outward, inward});
  }
  for (const auto& [road, from, to, outward, inward] : journeys) {
    const auto a = assigned(markets[from], outward);
    const auto b = assigned(markets[to], inward);
    const TripDemand demand{a.passengers + b.passengers, a.freight + b.freight};
    trips.emplace(edgeKey(regions.at(road->regions.front()), regions.at(road->regions.back())), demand);
    addRoute(*road, demand.total());
  }
}

unsigned TransportDemand::edgeLoad(const Region& a, const Region& b) const {
  const auto first = regions.find(&a);
  const auto last = regions.find(&b);
  if (first == regions.end() || last == regions.end()) return 0;
  const auto found = edgeLoads.find(edgeKey(first->second, last->second));
  return found == edgeLoads.end() ? 0 : units(found->second);
}

unsigned TransportDemand::regionLoad(const Region& region) const {
  const auto found = regions.find(&region);
  return found == regions.end() ? 0 : units(regionalLoad[found->second]);
}

TripDemand TransportDemand::between(const Region& a, const Region& b) const {
  const auto first = regions.find(&a);
  const auto last = regions.find(&b);
  if (first == regions.end() || last == regions.end()) return {};
  const auto found = trips.find(edgeKey(first->second, last->second));
  return found == trips.end() ? TripDemand{} : found->second;
}
