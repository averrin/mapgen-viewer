#include "mapgen/Administration.hpp"

#include <algorithm>
#include <limits>
#include <unordered_set>

#include <Edge.h>

#include "mapgen/Map.hpp"

namespace {
constexpr auto unassigned = std::numeric_limits<std::size_t>::max();

bool partOfCountry(const Region& region) {
  return region.state && region.megaCluster && region.megaCluster->isLand &&
         region.biom != biom::LAKE;
}
}

void Administration::rebuild(const Map& map) {
  divisions.clear();
  membership.clear();
  provinceEdges.clear();
  countryEdges.clear();

  std::vector<Region*> regions;
  std::unordered_map<const Region*, std::size_t> index;
  for (auto* region : map.regions) {
    if (!partOfCountry(*region)) continue;
    index.emplace(region, regions.size());
    regions.push_back(region);
  }

  std::vector<std::vector<std::size_t>> neighbors(regions.size());
  for (std::size_t i = 0; i < regions.size(); ++i) {
    for (const auto* neighbor : regions[i]->neighbors) {
      if (neighbor->state != regions[i]->state) continue;
      const auto found = index.find(neighbor);
      if (found != index.end()) neighbors[i].push_back(found->second);
    }
  }

  const auto targetSize = std::clamp<std::size_t>(map.regions.size() / 55, 60, 260);
  std::vector<std::size_t> owner(regions.size(), unassigned);
  std::vector<std::size_t> distance(regions.size(), unassigned);
  std::vector<bool> visited(regions.size());
  std::unordered_map<const State*, std::size_t> countryNumbers;
  std::vector<std::size_t> component;
  std::vector<std::size_t> wave;
  for (std::size_t start = 0; start < regions.size(); ++start) {
    if (visited[start]) continue;
    component.assign(1, start);
    visited[start] = true;
    sf::Vector2<double> centroid{};
    for (std::size_t i = 0; i < component.size(); ++i) {
      const auto node = component[i];
      centroid += *regions[node]->site;
      for (const auto neighbor : neighbors[node]) {
        if (visited[neighbor]) continue;
        visited[neighbor] = true;
        component.push_back(neighbor);
      }
    }
    centroid /= static_cast<double>(component.size());
    auto seed = *std::min_element(component.begin(), component.end(), [&](auto a, auto b) {
      const auto* cityA = regions[a]->city;
      const auto* cityB = regions[b]->city;
      if (bool(cityA) != bool(cityB)) return cityA != nullptr;
      return (*regions[a]->site - centroid).lengthSquared() <
             (*regions[b]->site - centroid).lengthSquared();
    });

    const auto count = std::max<std::size_t>(1, (component.size() + targetSize / 2) / targetSize);
    const auto* state = regions[start]->state;
    for (std::size_t i = 0; i < count; ++i) {
      const auto id = divisions.size();
      const auto number = ++countryNumbers[state];
      const auto name = regions[seed]->city ? regions[seed]->city->name + " Province" :
          state->name + " Province " + std::to_string(number);
      divisions.push_back({state, name, sf::Vector2f(*regions[seed]->site), 0, {}});

      // Each seed expands through the same-country graph only where it is closer.
      // Equal distances keep the earlier province, which also gives stable borders.
      distance[seed] = 0;
      owner[seed] = id;
      wave.assign(1, seed);
      for (std::size_t j = 0; j < wave.size(); ++j) {
        const auto node = wave[j];
        const auto nextDistance = distance[node] + 1;
        for (const auto neighbor : neighbors[node]) {
          if (distance[neighbor] <= nextDistance) continue;
          distance[neighbor] = nextDistance;
          owner[neighbor] = id;
          wave.push_back(neighbor);
        }
      }

      if (i + 1 == count) break;
      seed = *std::max_element(component.begin(), component.end(),
                               [&](auto a, auto b) { return distance[a] < distance[b]; });
      const auto farthest = distance[seed];
      std::size_t town = unassigned;
      for (const auto node : component) {
        if (regions[node]->city && distance[node] > 0 && distance[node] * 3 >= farthest * 2 &&
            (town == unassigned || distance[node] > distance[town])) town = node;
      }
      if (town != unassigned) seed = town;
    }
  }

  membership.reserve(regions.size());
  std::unordered_map<const Cell*, std::size_t> byCell;
  for (std::size_t i = 0; i < regions.size(); ++i) {
    membership.emplace(regions[i], owner[i]);
    divisions[owner[i]].regions.push_back(regions[i]);
    if (regions[i]->cell) byCell.emplace(regions[i]->cell, owner[i]);
  }

  // Put labels at an interior cell near the center of each province.
  for (auto& province : divisions) {
    sf::Vector2<double> centroid{};
    for (const auto* region : province.regions) centroid += *region->site;
    centroid /= static_cast<double>(province.regions.size());
    const auto* label = *std::min_element(province.regions.begin(), province.regions.end(),
        [&](const Region* a, const Region* b) {
          return (*a->site - centroid).lengthSquared() < (*b->site - centroid).lengthSquared();
        });
    province.labelPosition = sf::Vector2f(*label->site);
  }

  std::vector<std::unordered_set<std::size_t>> adjacent(divisions.size());
  std::unordered_set<const Edge*> drawnEdges;
  for (const auto* region : regions) {
    if (!region->cell) continue;
    for (const auto* half : region->cell->halfEdges) {
      const auto* edge = half->edge;
      if (!edge || !edge->lSite || !edge->rSite || !edge->vertA || !edge->vertB) continue;
      const auto left = byCell.find(edge->lSite->cell);
      const auto right = byCell.find(edge->rSite->cell);
      if (left == byCell.end() || right == byCell.end() || left->second == right->second ||
          !drawnEdges.insert(edge).second) continue;

      const auto first = left->second;
      const auto second = right->second;
      const BorderEdge segment{sf::Vector2f(*edge->vertA), sf::Vector2f(*edge->vertB)};
      if (divisions[first].state != divisions[second].state) {
        countryEdges.push_back(segment);
      } else {
        provinceEdges.push_back(segment);
        adjacent[first].insert(second);
        adjacent[second].insert(first);
      }
    }
  }

  for (std::size_t i = 0; i < divisions.size(); ++i) {
    std::unordered_set<std::size_t> used;
    for (const auto neighbor : adjacent[i]) {
      if (neighbor < i) used.insert(divisions[neighbor].tint);
    }
    while (used.count(divisions[i].tint)) ++divisions[i].tint;
  }
}

const Province* Administration::provinceFor(const Region* region) const {
  const auto found = membership.find(region);
  return found == membership.end() ? nullptr : &divisions[found->second];
}
