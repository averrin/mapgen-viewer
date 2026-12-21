#pragma once

#include "mapgen/RiverGeometry.hpp"

enum class Surface { Land, Lake, Sea };
class Region;

struct ShoreCell {
  sf::Vector2f center;
  std::vector<sf::Vector2f> boundary;
  Surface surface;
};

std::optional<sf::Vector2f> sharedEdgeCrossing(const Region& first, const Region& second);
RoadCenterline shippingPath(const std::vector<Region*>& regions, const WaterFootprint& water);
RoadCenterline fishingPath(const Region& harbor, const WaterFootprint& water);

class Shoreline {
public:
  explicit Shoreline(std::vector<ShoreCell> cells);

  const std::vector<sf::Vector2f>& boundary(std::size_t cell) const { return cells[cell].boundary; }
  const std::vector<LocalSegment>& edges(std::size_t cell) const { return shoreEdges[cell]; }
  std::shared_ptr<const WaterFootprint> water() const { return footprint; }
  const std::vector<sf::Vertex>& lakes() const { return lakeMesh; }
  const std::vector<sf::Vertex>& shallows() const { return shelfMesh; }
  const std::vector<sf::Vertex>& banks() const { return bankMesh; }
  void blendLakeMouths(std::vector<sf::Vertex>& rivers) const;

private:
  std::vector<ShoreCell> cells;
  std::vector<std::vector<LocalSegment>> shoreEdges;
  std::shared_ptr<WaterFootprint> footprint;
  std::vector<sf::Vertex> lakeMesh, shelfMesh, bankMesh;
  std::vector<LocalSegment> lakeEdges;
  std::map<std::pair<int, int>, std::vector<std::size_t>> lakeIndex;
};
