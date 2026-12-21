#pragma once

#include "mapgen/RiverGeometry.hpp"

struct DrainageCell {
  sf::Vector2f center;
  float height;
  float moisture;
  bool land;
  std::vector<std::size_t> neighbors;
};

struct StreamOutlet {
  std::size_t cell;
  sf::Vector2f position;
  bool river;
};

struct SmallStream {
  RoadCenterline path;
  float width;
  bool tributary;
};

std::vector<SmallStream> buildTributaries(const std::vector<DrainageCell>& cells,
                                         const std::vector<StreamOutlet>& outlets);

struct RiverChannel {
  RoadCenterline path;
  float sourceWidth;
  float widening;
};

// Channels are ordered from downstream to upstream. A tributary ends on a receiving channel's control point.
std::vector<std::vector<float>> riverChannelWidths(const std::vector<RiverChannel>& channels);
