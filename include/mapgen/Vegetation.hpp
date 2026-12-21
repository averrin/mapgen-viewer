#pragma once

#include "mapgen/LocalDetail.hpp"
#include "mapgen/MapDensity.hpp"

void appendVegetation(LocalDetailMesh& mesh, const std::vector<LocalCellInput>& cells,
                      const std::vector<RoadClearance>& roads, const RiverGeometry* rivers,
                      int percent = MapDensity::normal);
