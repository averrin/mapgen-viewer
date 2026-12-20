#pragma once

#include <memory>
#include <optional>

#include "mapgen/LocalDetail.hpp"

namespace sf {
class RenderTarget;
class View;
}

class Map;
class Region;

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
  void setArterialBridges(std::vector<LocalFeature> features);
  void draw(sf::RenderTarget& target, const sf::View& view, bool roads, bool showWalkers,
            float elapsed, bool waitForVisible);

private:
  struct Cache;
  std::unique_ptr<Cache> cache;
};
