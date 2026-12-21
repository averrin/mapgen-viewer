#pragma once

#include "mapgen/TownLayout.hpp"

std::vector<std::vector<LocalSegment>> appendTownWalls(LocalDetailMesh& mesh, const LocalTownInput& town,
                                                       const std::vector<RoadClearance>& roads);
