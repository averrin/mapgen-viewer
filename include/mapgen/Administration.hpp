#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <SFML/System/Vector2.hpp>

class Map;
class Region;
class State;

using BorderEdge = std::pair<sf::Vector2f, sf::Vector2f>;

struct Province {
  const State* state;
  std::string name;
  sf::Vector2f labelPosition;
  std::size_t tint = 0;
  std::vector<Region*> regions;
};

class Administration {
public:
  void rebuild(const Map& map);
  const Province* provinceFor(const Region* region) const;
  const std::vector<Province>& provinces() const { return divisions; }
  const std::vector<BorderEdge>& provinceBorders() const { return provinceEdges; }
  const std::vector<BorderEdge>& countryBorders() const { return countryEdges; }

private:
  std::vector<Province> divisions;
  std::unordered_map<const Region*, std::size_t> membership;
  std::vector<BorderEdge> provinceEdges;
  std::vector<BorderEdge> countryEdges;
};
