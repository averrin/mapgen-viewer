#pragma once

#include <random>

class Map;
class Region;

struct RuralResources {
  float pasture = 0.f;
  float game = 0.f;
};

RuralResources ruralResources(const Region& region);

void foundFishingVillages(Map& map, std::mt19937& random);
void rebuildUrbanFootprints(Map& map);
void foundRoadsideSettlements(Map& map, std::mt19937& random);
