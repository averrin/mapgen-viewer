#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mapgen/RiverGeometry.hpp"

enum class LocalLandUse { Countryside, Town };
enum class LocalSite { Civic, Port, Fishing, Market, Mine, Farm, Inn, Fort, Lighthouse, Cave, Mill, Bridge };

struct LocalFeature {
  std::size_t parent;
  LocalSite kind;
  std::size_t ordinal;
  sf::Vector2f position;
  float radius;
  std::string name;
};

const char* localSiteName(LocalSite site);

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
};

struct LocalDetailMesh {
  std::vector<sf::Vertex> ground;
  std::vector<sf::Vertex> edges;
  std::vector<sf::Vertex> streets;
  std::vector<sf::Vertex> buildings;
  std::vector<std::vector<sf::Vector2f>> walks;
  std::vector<LocalFeature> features;
};

void appendLocalDetail(LocalDetailMesh& mesh, const LocalCellInput& cell,
                       const std::vector<LocalSegment>& waterways = {});
void appendBridges(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                   const std::vector<sf::Vector2f>& road, const RiverGeometry& rivers,
                   std::size_t parent, std::size_t& ordinal, float width);
