#pragma once

#include "mapgen/LocalDetail.hpp"

struct SitePlot {
  sf::Vector2f center;
  float radius;
};

std::optional<SitePlot> appendSiteLayout(LocalDetailMesh& mesh, const LocalCellInput& cell,
                                         LocalSite site, const std::vector<LocalSegment>& streets,
                                         const std::vector<LocalSegment>& waterways,
                                         const std::vector<SitePlot>& occupied = {},
                                         const RiverGeometry* rivers = nullptr);
