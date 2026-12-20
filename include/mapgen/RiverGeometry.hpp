#pragma once

#include "mapgen/RoadMesh.hpp"

#include <SFML/Graphics/Rect.hpp>
#include <optional>

using LocalSegment = std::pair<sf::Vector2f, sf::Vector2f>;

struct BridgeSpan {
  std::vector<sf::Vector2f> path;
  sf::Vector2f center;
  float length;
};

class RiverGeometry {
public:
  void addStrip(const std::vector<sf::Vertex>& strip);
  const std::vector<sf::Vertex>& vertices() const { return stripVertices; }
  std::vector<LocalSegment> centerlines(sf::FloatRect bounds) const;
  std::vector<BridgeSpan> crossings(const std::vector<sf::Vector2f>& road, float halfWidth) const;
  std::optional<RoadCenterline> stayOnBank(const RoadCenterline& road, float halfWidth) const;
  void clipRoads(std::vector<sf::Vertex>& roads) const;
  bool contains(sf::Vector2f point) const;

private:
  struct Reach {
    std::array<sf::Vector2f, 4> corners;
    sf::FloatRect bounds;
    std::size_t river;
  };
  struct BankHit {
    float distance;
    std::size_t section;
    int bank;
  };
  struct WaterRun {
    BankHit first, last;
    float width;
  };

  std::vector<std::size_t> nearby(sf::FloatRect bounds) const;
  std::vector<WaterRun> wetRuns(const RoadCenterline& road, const std::vector<float>& distances) const;
  bool drySegment(sf::Vector2f a, sf::Vector2f b) const;
  std::vector<sf::Vertex> stripVertices;
  std::vector<Reach> reaches;
  std::map<std::pair<int, int>, std::vector<std::size_t>> buckets;
  std::size_t riverCount = 0;
};
