#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mapgen/RiverGeometry.hpp"

enum class LocalLandUse { Countryside, Town };
enum class LocalSite { Civic, Port, Fishing, Market, Mine, Farm, Inn, Fort, Lighthouse, Cave, Mill, Bridge, Well, Windmill, Ford, Pasture, HuntingCamp, Castle, CityWall, CityGate,
                       Garrison, BanditCamp };
enum class VegetationCover { None, Sparse, Meadow, Woodland, Rainforest };

struct LocalFeature {
  std::size_t parent;
  LocalSite kind;
  std::size_t ordinal;
  sf::Vector2f position;
  float radius;
  std::string name;
};

const char* localSiteName(LocalSite site);
inline bool isRiverCrossing(LocalSite site) {
  return site == LocalSite::Bridge || site == LocalSite::Ford;
}

struct LocalCellInput {
  std::vector<sf::Vector2f> boundary;
  sf::Vector2f center;
  std::vector<RoadCrossing> roadCrossings;
  std::size_t parent;
  std::uint32_t seed;
  LocalLandUse use;
  float fertility;
  unsigned residents = 0;
  bool townCenter = false;
  bool townPlan = false;
  std::optional<LocalSite> site;
  std::vector<LocalSegment> shore;
  std::optional<sf::Vector2f> landing;
  std::string siteName;
  std::vector<LocalSegment> shoreBlend;
  VegetationCover cover = VegetationCover::None;
  float moisture = 0.f;
  float elevation = 0.f;
  float minerals = 0.f;
  float pasture = 0.f;
  float game = 0.f;
  bool nearFortification = false;
};

struct RoadClearance {
  LocalSegment segment;
  float radius;
};

struct LocalDetailMesh {
  std::vector<sf::Vertex> ground;
  std::vector<sf::Vertex> edges;
  std::vector<sf::Vertex> streets;
  std::vector<sf::Vertex> buildings;
  std::vector<sf::Vertex> vegetation;
  std::vector<std::vector<sf::Vector2f>> walks;
  std::vector<LocalFeature> features;
};

void appendLocalDetail(LocalDetailMesh& mesh, const LocalCellInput& cell,
                       const std::vector<LocalSegment>& waterways = {}, const RiverGeometry* rivers = nullptr);
void appendBridges(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                   const std::vector<sf::Vector2f>& road, const RiverGeometry& rivers,
                   std::size_t parent, std::size_t& ordinal, float width);
void appendCrossing(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                    const RiverCrossing& crossing, std::size_t ordinal);
void appendBridgeDeck(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                      const BridgeSpan& bridge, std::size_t parent, std::size_t ordinal, float width);
