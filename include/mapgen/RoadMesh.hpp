#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <tuple>
#include <vector>

#include <SFML/Graphics/Vertex.hpp>

struct RoadNode {
  sf::Vector2f position;
  bool land;
};

enum class RoadPointKind { Anchor, Crossing, Parcel, ParcelBoundary };

struct RoadPointId {
  RoadPointKind kind;
  std::size_t first;
  std::size_t second = 0;

  bool operator<(const RoadPointId& other) const {
    return std::tie(kind, first, second) < std::tie(other.kind, other.first, other.second);
  }
};

struct RoadCrossing {
  RoadPointId id;
  sf::Vector2f position;
  unsigned traffic = 0;
};

enum class RoadKind { Main, Street, Track };

struct RoadEdge {
  std::size_t first;
  std::size_t second;
  unsigned traffic;
  RoadKind kind = RoadKind::Main;
};

class RoadGraph {
public:
  std::size_t addNode(RoadPointId id, RoadNode node);
  std::size_t addEdge(std::size_t first, std::size_t second, unsigned traffic,
                      RoadKind kind = RoadKind::Main);
  const std::vector<RoadNode>& nodes() const { return points; }
  const std::vector<RoadEdge>& edges() const { return links; }

private:
  std::map<RoadPointId, std::size_t> index;
  std::vector<RoadNode> points;
  std::vector<RoadEdge> links;
};

using RoadCenterline = std::vector<sf::Vector2f>;

struct RoadMesh {
  std::vector<sf::Vertex> vertices;
  std::vector<RoadCenterline> centerlines;
};

class RiverGeometry;
RoadMesh buildRoadMesh(const std::vector<RoadNode>& nodes, const std::vector<RoadEdge>& edges,
                       const RiverGeometry* rivers = nullptr);
float landRoadRadius(const RoadEdge& edge);
