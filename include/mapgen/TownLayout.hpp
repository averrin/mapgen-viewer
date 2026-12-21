#pragma once

#include <optional>
#include <memory>
#include <utility>
#include <vector>

#include "mapgen/LocalDetail.hpp"

struct TownConnection {
  std::size_t first;
  std::size_t second;
  sf::Vector2f crossing;
  float grade;
  std::optional<unsigned> arterialTraffic;
};

struct LocalTownInput {
  std::vector<LocalCellInput> cells;
  std::vector<TownConnection> connections;
  std::vector<LocalSegment> waterways;
  std::size_t center = 0;
  unsigned population = 0;
  bool capital = false;
  std::shared_ptr<const RiverGeometry> rivers;
  std::shared_ptr<const std::vector<RiverCrossing>> arterialCrossings;
};

void appendTownLayout(LocalDetailMesh& mesh, const LocalTownInput& town,
                      const std::vector<RoadClearance>& arterialRoads = {});
