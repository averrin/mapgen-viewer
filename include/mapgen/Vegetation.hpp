#pragma once

#include "mapgen/LocalDetail.hpp"

struct RoadClearance {
  LocalSegment segment;
  float radius;
};

void appendVegetation(LocalDetailMesh& mesh, const std::vector<LocalCellInput>& cells,
                      const std::vector<RoadClearance>& roads, const RiverGeometry* rivers);
