#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include <SFML/Graphics/Vertex.hpp>

struct RoadNode {
  sf::Vector2f position;
  bool land;
};

struct RoadEdge {
  std::size_t first;
  std::size_t second;
  unsigned traffic;
};

using RoadCenterline = std::array<sf::Vector2f, 9>;

struct RoadMesh {
  std::vector<sf::Vertex> vertices;
  std::vector<RoadCenterline> centerlines;
};

RoadMesh buildRoadMesh(const std::vector<RoadNode>& nodes, const std::vector<RoadEdge>& edges);
