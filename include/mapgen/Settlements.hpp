#pragma once

#include <random>

class Map;

void foundFishingVillages(Map& map, std::mt19937& random);
void rebuildUrbanFootprints(Map& map);
void foundRoadsideSettlements(Map& map, std::mt19937& random);
