#pragma once

#include "mapgen/RoadMesh.hpp"

#include <SFML/Graphics/Rect.hpp>
#include <memory>
#include <optional>

using LocalSegment = std::pair<sf::Vector2f, sf::Vector2f>;

class WaterFootprint {
public:
  void addFace(sf::Vector2f center, const std::vector<sf::Vector2f>& boundary);
  bool contains(sf::Vector2f point) const;
  bool intersects(sf::Vector2f a, sf::Vector2f b) const;
  bool covers(sf::Vector2f a, sf::Vector2f b) const;
  void clip(std::vector<sf::Vertex>& vertices) const;

private:
  struct Face {
    std::vector<sf::Vector2f> boundary;
    sf::Vector2f center;
    sf::FloatRect bounds;
  };
  std::vector<std::size_t> nearby(sf::FloatRect bounds) const;
  std::vector<Face> faces;
  std::map<std::pair<int, int>, std::vector<std::size_t>> buckets;
};

struct BridgeSpan {
  std::vector<sf::Vector2f> path;
  sf::Vector2f center;
  float length;
};

struct RiverRoad {
  RoadCenterline path;
  unsigned traffic;
  float halfWidth;
  std::size_t parent;
};

enum class CrossingKind { Bridge, Ford };

struct RiverCrossing {
  BridgeSpan span;
  std::size_t parent;
  float halfWidth;
  std::array<std::size_t, 2> sections;
  int firstBank;
  float waterWidth;
  CrossingKind kind = CrossingKind::Bridge;
};

struct RiverRoadPlan {
  // No value keeps the original route. An empty path means no dry connection was found.
  std::vector<std::optional<RoadCenterline>> paths;
  std::vector<RiverCrossing> crossings;
};

class RiverGeometry {
public:
  void addStrip(const std::vector<sf::Vertex>& strip);
  void setWaterFootprint(std::shared_ptr<const WaterFootprint> footprint);
  void sampleFordTerrain(const float* heights, sf::Vector2i size, std::size_t stride);
  std::vector<sf::Vertex> drawableVertices() const;
  std::vector<LocalSegment> centerlines(sf::FloatRect bounds) const;
  std::vector<BridgeSpan> crossings(const std::vector<sf::Vector2f>& road, float halfWidth) const;
  RiverRoadPlan planRoads(const std::vector<RiverRoad>& roads,
                          const std::vector<RiverCrossing>& existing = {}) const;
  std::optional<RoadCenterline> stayOnBank(const RoadCenterline& road, float halfWidth) const;
  void clipRoads(std::vector<sf::Vertex>& roads) const;
  bool contains(sf::Vector2f point) const;
  sf::Vector2f roadAnchor(sf::Vector2f point, sf::Vector2f toward) const;
  bool dryFootprint(const std::array<sf::Vector2f, 4>& corners) const;

private:
  struct Reach {
    std::array<sf::Vector2f, 4> corners;
    sf::FloatRect bounds;
    std::size_t river;
    bool gentleBanks = true;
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
  bool oppositeBanks(const WaterRun& run) const;
  std::optional<RiverCrossing> transverseCrossing(sf::Vector2f target, std::size_t section, int firstBank,
                                              std::size_t parent, float halfWidth) const;
  bool drySegment(sf::Vector2f a, sf::Vector2f b) const;
  bool dryPath(const RoadCenterline& path) const;
  RoadCenterline dryDetour(sf::Vector2f start, sf::Vector2f end, float budget) const;
  std::optional<RoadCenterline> followBank(const RoadCenterline& road, float halfWidth) const;
  RoadCenterline bankPath(sf::Vector2f start, std::size_t first, sf::Vector2f end,
                          std::size_t last, int bank, float clearance) const;
  std::vector<sf::Vertex> riverVertices;
  std::shared_ptr<const WaterFootprint> lakesAndSea;
  std::vector<Reach> reaches;
  std::map<std::pair<int, int>, std::vector<std::size_t>> buckets;
  std::size_t riverCount = 0;
};
