#include "mapgen/Settlements.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>

#include "mapgen/Map.hpp"
#include "mapgen/names.hpp"

namespace {
bool dryLand(const Region& region) {
  return region.megaCluster->isLand && region.biom != biom::LAKE;
}

double typicalCellWidth(const Map& map) {
  return std::sqrt(std::max(1.0, map.worldSize.x * map.worldSize.y) /
                   std::max<std::size_t>(1, map.regions.size()));
}

double distance(const Region& a, const Region& b) {
  return (*a.site - *b.site).length();
}

double cellArea(Region& region) {
  const auto points = region.getPoints();
  double twiceArea = 0.0;
  for (std::size_t i = 0; i < points.size(); ++i) {
    twiceArea += points[i]->cross(*points[(i + 1) % points.size()]);
  }
  return std::abs(twiceArea) / 2.0;
}

void addRoadsideLocation(Map& map, Region* region, LocationType type, std::mt19937& random) {
  const auto suffix = type == INN ? " Inn" : " Farm";
  auto location = std::make_unique<Location>(region, names::generateCityName(&random) + suffix, type);
  map.locations.push_back(location.get());
  map.roadsideLocations.push_back(std::move(location));
}

struct RoadCell {
  Region* region;
  std::vector<std::size_t> neighbors;
  double fromStop = std::numeric_limits<double>::infinity();
};
using RoadQueue = std::priority_queue<std::pair<double, std::size_t>,
    std::vector<std::pair<double, std::size_t>>, std::greater<>>;

void routeDistances(std::vector<RoadCell>& roads, RoadQueue& queue) {
  while (!queue.empty()) {
    const auto [length, index] = queue.top();
    queue.pop();
    const auto& current = roads[index];
    if (length > current.fromStop) continue;
    for (const auto next : current.neighbors) {
      auto& neighbor = roads[next];
      const double travel = length + distance(*current.region, *neighbor.region);
      if (travel >= neighbor.fromStop) continue;
      neighbor.fromStop = travel;
      queue.emplace(travel, next);
    }
  }
}
}

RuralResources ruralResources(const Region& region) {
  if (!dryLand(region)) return {};
  const auto& biome = region.biom;
  const auto moisture = std::clamp(region.humidity, 0.f, 1.f);
  RuralResources resources;
  if (biome == biom::MEADOW || biome == biom::GRASS || biome == biom::PRAIRIE) {
    resources.pasture = std::clamp(0.35f + 0.45f * biome.feritlity + 0.20f * moisture, 0.f, 1.f);
  }
  if (biome == biom::FORREST || biome == biom::RAIN_FORREST) {
    resources.game = 0.63f + 0.25f * moisture;
  }
  return resources;
}

void foundFishingVillages(Map& map, std::mt19937& random) {
  std::vector<Region*> candidates;
  for (auto* region : map.regions) {
    if (!dryLand(*region)) continue;
    float waters = 0.f;
    for (const auto* neighbor : region->neighbors) {
      if (neighbor->biom == biom::LAKE) {
        waters += 0.7f;
      } else if (!neighbor->megaCluster->isLand) {
        waters += neighbor->biom == biom::SHORE || neighbor->biom == biom::SHALLOW ? 1.f : 0.35f;
      }
    }
    region->fishery = std::min(waters / 3.f, 1.f);
    if (!region->location && region->fishery >= 0.38f) candidates.push_back(region);
  }
  std::stable_sort(candidates.begin(), candidates.end(), [](const Region* a, const Region* b) {
    return a->fishery + a->nice * 0.25f > b->fishery + b->nice * 0.25f;
  });

  const double spacing = typicalCellWidth(map) * 7.5;
  std::vector<Region*> coastSettlements;
  for (const auto* city : map.cities) {
    if (city->region->fishery > 0.f) coastSettlements.push_back(city->region);
  }
  for (auto* region : candidates) {
    if (std::any_of(coastSettlements.begin(), coastSettlements.end(), [&](const Region* other) {
          return distance(*region, *other) < spacing;
        })) continue;

    auto* village = new City(region, names::generateCityName(&random), FISHERY);
    map.cities.push_back(village);
    region->megaCluster->cities.push_back(village);
    coastSettlements.push_back(region);
  }
}

void rebuildUrbanFootprints(Map& map) {
  for (auto* region : map.regions) region->urbanCity = nullptr;
  for (auto* city : map.cities) {
    city->builtUp.assign(1, city->region);
    city->region->urbanCity = city;
  }

  auto cities = map.cities;
  std::stable_sort(cities.begin(), cities.end(), [](const City* a, const City* b) {
    return a->population > b->population;
  });
  // Keep the map's physical area independent of its pixel dimensions.
  // This is a nominal map 1,000 km by 625 km at 750 residents per urban km².
  constexpr double mapAreaKm2 = 625000.0;
  constexpr double urbanDensity = 750.0;
  const double areaPerUnit = mapAreaKm2 / std::max(1.0, map.worldSize.x * map.worldSize.y);
  for (auto* city : cities) {
    const auto& center = *city->region;
    double area = cellArea(*city->region) * areaPerUnit;
    const double target = city->population / urbanDensity;
    if (area >= target) continue;

    std::vector<std::pair<Region*, double>> frontier;
    std::unordered_set<Region*> seen;
    const auto extend = [&](const Region& cell) {
      for (auto* next : cell.neighbors) {
        if (next->urbanCity || next->location || !dryLand(*next) || next->state != center.state ||
            !seen.insert(next).second) continue;
        frontier.emplace_back(next, cellArea(*next) * areaPerUnit);
      }
    };
    extend(center);
    for (;;) {
      auto best = frontier.end();
      double shortest = std::numeric_limits<double>::infinity();
      for (auto it = frontier.begin(); it != frontier.end(); ++it) {
        const auto [candidate, candidateArea] = *it;
        if (candidateArea <= 0.0 || area + candidateArea / 2.0 > target) continue;
        const double delta = (*candidate->site - *center.site).lengthSquared();
        if (delta < shortest) {
          best = it;
          shortest = delta;
        }
      }
      if (best == frontier.end()) break;

      const auto [cell, addedArea] = *best;
      frontier.erase(best);
      cell->urbanCity = city;
      city->builtUp.push_back(cell);
      area += addedArea;
      extend(*cell);
    }
  }
}

void foundRoadsideSettlements(Map& map, std::mt19937& random) {
  const auto trafficAt = [&](const Region& region) {
    return map.transportDemand.empty() ? static_cast<unsigned>(std::max(0, region.traffic))
                                      : map.transportDemand.regionLoad(region);
  };
  std::vector<RoadCell> roads;
  std::unordered_map<const Region*, std::size_t> index;
  for (auto* region : map.regions) {
    if (!dryLand(*region)) continue;
    index.emplace(region, roads.size());
    roads.push_back({region, {}});
  }
  for (const auto& entry : map.roadMap) {
    if (!entry.second) continue;
    auto previous = index.end();
    for (const auto* region : entry.second->regions) {
      const auto here = index.find(region);
      if (previous != index.end() && here != index.end() && previous->second != here->second) {
        auto& neighbors = roads[previous->second].neighbors;
        if (std::find(neighbors.begin(), neighbors.end(), here->second) == neighbors.end()) {
          neighbors.push_back(here->second);
          roads[here->second].neighbors.push_back(previous->second);
        }
      }
      previous = here;
    }
  }

  const double cellWidth = typicalCellWidth(map);
  std::vector<std::size_t> routes;
  RoadQueue stops;
  for (std::size_t i = 0; i < roads.size(); ++i) {
    auto& road = roads[i];
    if (road.neighbors.empty()) continue;
    routes.push_back(i);
    if (road.region->urbanCity) {
      road.fromStop = 0.0;
      stops.emplace(0.0, i);
    }
  }
  routeDistances(roads, stops);

  for (std::size_t i = 0; i < routes.size() / 24 + 1; ++i) {
    std::size_t best = roads.size();
    double bestScore = 0.0;
    for (const auto route : routes) {
      const auto& node = roads[route];
      if (node.region->location || node.region->urbanCity || !std::isfinite(node.fromStop) ||
          node.fromStop < 5.5 * cellWidth) continue;
      const double score = std::min(node.fromStop / cellWidth, 22.0) +
                           std::log1p(trafficAt(*node.region)) +
                           (node.neighbors.size() > 2 ? 3.0 : 0.0);
      if (score > bestScore) {
        best = route;
        bestScore = score;
      }
    }
    if (best == roads.size()) break;
    addRoadsideLocation(map, roads[best].region, INN, random);
    roads[best].fromStop = 0.0;
    stops.emplace(0.0, best);
    routeDistances(roads, stops);
  }

  std::unordered_map<const Region*, double> roadAccess;
  for (const auto route : routes) {
    const auto& road = roads[route];
    const double access = std::min(1.0, std::log1p(trafficAt(*road.region)) / 5.0);
    for (const auto* neighbor : road.region->neighbors) {
      if (neighbor->state == road.region->state) {
        auto& value = roadAccess[neighbor];
        value = std::max(value, access);
      }
    }
  }
  std::vector<std::pair<double, Region*>> farms;
  for (const auto& road : roads) {
    auto* region = road.region;
    const auto access = roadAccess.find(region);
    if (access == roadAccess.end() || region->location || region->urbanCity ||
        region->biom.feritlity < 0.45f) continue;
    const double productivity = region->biom.feritlity + region->nice * 0.4 + region->fishery * 0.2;
    farms.emplace_back(productivity + access->second * 0.55, region);
  }
  std::stable_sort(farms.begin(), farms.end(), [](const auto& a, const auto& b) {
    return a.first > b.first;
  });
  std::vector<Region*> placed;
  for (const auto& candidate : farms) {
    auto* region = candidate.second;
    if (placed.size() >= routes.size() / 16 + 1) break;
    if (std::any_of(placed.begin(), placed.end(), [&](const Region* other) {
          return distance(*region, *other) < 3.5 * cellWidth;
        })) continue;
    addRoadsideLocation(map, region, FARMSTEAD, random);
    placed.push_back(region);
  }
}
