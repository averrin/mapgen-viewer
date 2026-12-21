#pragma once

#include <memory>
#include <optional>

#include "mapgen/Vegetation.hpp"

namespace sf {
class RenderTarget;
class View;
}

class Map;
class Region;
class Shoreline;

std::optional<sf::Vector2f> localRoadCrossing(const Region& first, const Region& second);

class LocalMap {
public:
  LocalMap();
  ~LocalMap();

  void reset();
  void prepare(const Map& map);
  RoadPointId anchor(const Region& region) const;
  const RoadCrossing* crossing(const Region& first, const Region& second) const;
  std::optional<LocalFeature> featureAt(sf::Vector2f position, bool roads) const;
  void setRiverGeometry(std::shared_ptr<const RiverGeometry> rivers);
  void setShoreline(std::shared_ptr<const Shoreline> shoreline);
  void setTravelerDensity(int percent);
  void setVegetationDensity(int percent);
  void setArterialCrossings(std::vector<LocalFeature> features, std::vector<RiverCrossing> crossings,
                         std::map<std::size_t, sf::Vector2f> roadAnchors,
                         std::vector<RoadClearance> mainRoads);
  void draw(sf::RenderTarget& target, const sf::View& view, bool roads, bool showTraffic,
            float elapsed, bool waitForVisible, bool vegetation = true, double trafficTime = 0.0);

private:
  struct Cache;
  std::unique_ptr<Cache> cache;
};
