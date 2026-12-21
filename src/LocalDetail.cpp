#include "mapgen/LocalDetail.hpp"
#include "mapgen/SiteLayout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <random>

namespace {
using Point = sf::Vector2f;
using Polygon = std::vector<Point>;

Point normal(Point direction) {
  return {-direction.y, direction.x};
}

Polygon clip(const Polygon& boundary, Point first, Point second) {
  Polygon result;
  if (boundary.empty()) return result;
  result.reserve(boundary.size() + 1);
  const auto middle = (first + second) / 2.f;
  const auto direction = second - first;
  auto previous = boundary.back();
  auto previousSide = (previous - middle).dot(direction);
  for (const auto point : boundary) {
    const auto side = (point - middle).dot(direction);
    if ((side <= 0.f) != (previousSide <= 0.f)) {
      result.push_back(previous + (point - previous) * (previousSide / (previousSide - side)));
    }
    if (side <= 0.f) result.push_back(point);
    previous = point;
    previousSide = side;
  }
  return result;
}

template<typename ColorAt>
void fill(std::vector<sf::Vertex>& out, const Polygon& polygon, ColorAt color) {
  for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
    out.insert(out.end(), {{polygon.front(), color(polygon.front())}, {polygon[i], color(polygon[i])},
                           {polygon[i + 1], color(polygon[i + 1])}});
  }
}

void quad(std::vector<sf::Vertex>& out, Point a, Point b, Point c, Point d, sf::Color color) {
  out.insert(out.end(), {{a, color}, {b, color}, {c, color}, {a, color}, {c, color}, {d, color}});
}

float roomAround(const Polygon& polygon, Point origin) {
  float radius = std::numeric_limits<float>::max();
  for (std::size_t i = 0; i < polygon.size(); ++i) {
    const auto point = polygon[i];
    const auto edge = polygon[(i + 1) % polygon.size()] - point;
    const auto length = edge.length();
    if (length > 0.0001f) radius = std::min(radius, std::abs(edge.cross(origin - point)) / length);
  }
  return radius;
}

std::optional<std::pair<Point, Point>> sharedFace(const Polygon& parcel, Point first, Point second) {
  const auto middle = (first + second) / 2.f;
  const auto direction = second - first;
  const auto tolerance = direction.length() * 0.001f;
  for (std::size_t i = 0; i < parcel.size(); ++i) {
    const auto a = parcel[i];
    const auto b = parcel[(i + 1) % parcel.size()];
    if (std::abs((a - middle).dot(direction)) <= tolerance &&
        std::abs((b - middle).dot(direction)) <= tolerance &&
        (b - a).lengthSquared() > 0.0001f) return std::pair{a, b};
  }
  return std::nullopt;
}

float distanceToSegment(Point point, Point first, Point second) {
  const auto segment = second - first;
  const auto lengthSquared = segment.lengthSquared();
  if (lengthSquared <= 0.0001f) return (point - first).length();
  const auto t = std::clamp((point - first).dot(segment) / lengthSquared, 0.f, 1.f);
  return (point - (first + segment * t)).length();
}

float distanceToArterial(Point point, const LocalCellInput& cell) {
  float distance = std::numeric_limits<float>::max();
  for (const auto& road : cell.roadCrossings) {
    distance = std::min(distance, distanceToSegment(point, cell.center, road.position));
  }
  return distance;
}

std::vector<Point> parcelSites(const LocalCellInput& cell, std::mt19937& random) {
  const auto unit = [&] { return std::generate_canonical<float, 24>(random); };

  std::vector<float> triangleAreas;
  float area = 0.f;
  const auto origin = cell.boundary.front();
  for (std::size_t i = 1; i + 1 < cell.boundary.size(); ++i) {
    area += std::abs((cell.boundary[i] - origin).cross(cell.boundary[i + 1] - origin)) / 2.f;
    triangleAreas.push_back(area);
  }
  if (area <= 0.0001f) return {};

  const auto townDensity = cell.use == LocalLandUse::Town ? 3 + std::min(3u, cell.residents / 18000u) : 0u;
  const std::size_t count = 5 + random() % 4 + townDensity;
  const float scale = std::sqrt(area);
  const auto interior = [&] {
    const auto found = std::upper_bound(triangleAreas.begin(), triangleAreas.end(), area * unit());
    const auto i = std::min(static_cast<std::size_t>(found - triangleAreas.begin()) + 1, cell.boundary.size() - 2);
    const auto spread = std::sqrt(unit());
    const auto side = unit();
    return origin + (cell.boundary[i] - origin) * (spread * (1.f - side)) +
                    (cell.boundary[i + 1] - origin) * (spread * side);
  };

  std::vector<Point> sites{interior()};
  sites.reserve(count);
  while (sites.size() < count) {
    Point best;
    float bestScore = 0.f;
    for (int attempt = 0; attempt < 14; ++attempt) {
      const auto candidate = interior();
      float clearance = std::numeric_limits<float>::max();
      for (const auto point : sites) clearance = std::min(clearance, (candidate - point).lengthSquared());
      const float nearRoad = 1.f - std::min(1.f, distanceToArterial(candidate, cell) / (scale * 0.38f));
      const float score = clearance * (0.74f + unit() * 0.52f + nearRoad * 1.35f);
      if (score > bestScore) {
        best = candidate;
        bestScore = score;
      }
    }
    if (bestScore <= 0.0001f) break;
    sites.push_back(best);
  }
  return sites;
}

struct Face {
  std::size_t first, second;
  Point center;
};

struct ParcelRoad {
  std::size_t node;
  std::size_t previous;
  std::array<std::size_t, 2> edges{};
  float distance = 0.f;
  unsigned traffic = 0;
};
}

void appendLocalDetail(LocalDetailMesh& mesh, const LocalCellInput& cell,
                       const std::vector<LocalSegment>& waterways, const RiverGeometry* rivers) {
  if (cell.boundary.size() < 3) return;
  std::mt19937 random(cell.seed);
  const auto sites = parcelSites(cell, random);
  if (sites.empty()) return;
  const auto count = sites.size();
  const auto unit = [&] { return std::generate_canonical<float, 24>(random); };
  const auto coastFade = [&](Point point, sf::Color color) {
    float distance = 4.5f;
    for (const auto& [a, b] : cell.shoreBlend) distance = std::min(distance, distanceToSegment(point, a, b));
    for (const auto& [a, b] : waterways) {
      distance = std::min(distance, std::max(0.f, (distanceToSegment(point, a, b) - 1.15f) * 2.f));
    }
    const auto t = distance / 4.5f;
    color.a = static_cast<std::uint8_t>(color.a * t * t * (3.f - 2.f * t));
    return color;
  };

  std::vector<Polygon> parcels;
  parcels.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    auto parcel = cell.boundary;
    for (std::size_t j = 0; j < count; ++j) {
      if (i != j) parcel = clip(parcel, sites[i], sites[j]);
    }
    const auto opacity = static_cast<std::uint8_t>(7.f + unit() * 21.f);
    const auto shade = unit() < 0.5f ? sf::Color(233, 217, 153, opacity) : sf::Color(10, 24, 21, opacity);
    fill(mesh.ground, parcel, [&](Point point) { return coastFade(point, shade); });
    parcels.push_back(std::move(parcel));
  }

  std::vector<Face> faces;
  const sf::Color outline(44, 49, 37, cell.townPlan ? 24 : 52);
  for (std::size_t i = 0; i < count; ++i) {
    for (std::size_t j = i + 1; j < count; ++j) {
      if (const auto face = sharedFace(parcels[i], sites[i], sites[j])) {
        mesh.edges.insert(mesh.edges.end(), {{face->first, coastFade(face->first, outline)},
                                             {face->second, coastFade(face->second, outline)}});
        faces.push_back({i, j, (face->first + face->second) / 2.f});
      }
    }
  }

  if (cell.townPlan) return;
  const bool town = cell.use == LocalLandUse::Town;
  const bool traveled = std::any_of(cell.roadCrossings.begin(), cell.roadCrossings.end(),
                                    [](const auto& road) { return road.traffic > 0; });
  const bool ruralFarm = !town && cell.fertility > 0.6f && traveled && unit() < 0.25f;
  const bool mine = !town && !cell.site && traveled && cell.elevation > 0.30f && cell.elevation < 1.f &&
                    cell.minerals > 0.36f && cell.seed % (cell.minerals > 0.68f ? 3 : 6) == 1;
  const bool pasture = !town && traveled && cell.pasture > 0.55f && cell.seed % 6 == 2 &&
                       (!cell.site || cell.site == LocalSite::Farm);
  const bool hunt = !town && !cell.site && cell.game > 0.58f && cell.seed % (traveled ? 11 : 37) == 4;
  const bool garrison = !town && !cell.site && cell.nearFortification && cell.seed % 7 == 3 &&
                        std::any_of(cell.roadCrossings.begin(), cell.roadCrossings.end(),
                                    [](const auto& road) { return road.traffic >= 8; });
  const bool bandits = !town && !cell.site && !cell.nearFortification && traveled &&
                       cell.game > 0.58f && cell.seed % 23 == 9;
  const bool ruralMill = !town && traveled && (!cell.site || cell.site == LocalSite::Farm || cell.site == LocalSite::Inn);
  const bool watermill = ruralMill && !waterways.empty() && cell.fertility > 0.34f && cell.seed % 5 == 0;
  const bool windmill = ruralMill && cell.fertility > 0.50f && cell.seed % 7 == 0 &&
                        (cell.cover == VegetationCover::Meadow || cell.cover == VegetationCover::Sparse);
  if (cell.site || ruralFarm || watermill || windmill || mine || pasture || hunt || garrison || bandits) {
    std::vector<LocalSegment> approaches;
    for (const auto& road : cell.roadCrossings) approaches.emplace_back(cell.center, road.position);
    std::vector<SitePlot> occupied;
    const auto publish = [&](LocalSite site) {
      const auto plot = appendSiteLayout(mesh, cell, site, approaches, waterways, occupied, rivers);
      if (!plot) return false;
      occupied.push_back(*plot);
      return true;
    };
    auto primary = cell.site;
    if (!primary) {
      if (garrison) primary = LocalSite::Garrison;
      else if (bandits) primary = LocalSite::BanditCamp;
      else if (mine) primary = LocalSite::Mine;
      else if (pasture) primary = LocalSite::Pasture;
      else if (hunt) primary = LocalSite::HuntingCamp;
      else if (ruralFarm) primary = LocalSite::Farm;
    }
    const bool settled = primary && (*primary != LocalSite::Inn || traveled) && publish(*primary);
    if (settled && !town && (*primary == LocalSite::Inn ||
        (*primary == LocalSite::Farm && (cell.site || cell.seed % 3 == 0)))) publish(LocalSite::Well);
    if (pasture && cell.site == LocalSite::Farm) publish(LocalSite::Pasture);
    if (!settled || primary == LocalSite::Farm || primary == LocalSite::Inn) {
      const bool hasWatermill = watermill && publish(LocalSite::Mill);
      if (windmill && !hasWatermill) publish(LocalSite::Windmill);
    }
  }
  if (!town) return;

  RoadGraph graph;
  const auto root = static_cast<std::size_t>(std::min_element(sites.begin(), sites.end(), [&](Point a, Point b) {
    return (a - cell.center).lengthSquared() < (b - cell.center).lengthSquared();
  }) - sites.begin());
  std::vector<std::optional<ParcelRoad>> reached(count);
  reached[root] = ParcelRoad{graph.addNode({RoadPointKind::Anchor, cell.parent}, {cell.center, true}), root};
  auto last = root;

  // A connected street tree over real parcel neighbors, with the original town site as its root.
  const auto budget = std::min<std::size_t>(count - 1, 3 + cell.residents / 10000);
  for (std::size_t i = 0; i < budget; ++i) {
    std::size_t from = 0;
    std::size_t to = count;
    Point connection;
    float shortest = std::numeric_limits<float>::max();
    for (const auto& face : faces) {
      if (reached[face.first].has_value() == reached[face.second].has_value()) continue;
      const auto a = reached[face.first] ? face.first : face.second;
      const auto b = a == face.first ? face.second : face.first;
      if (distanceToArterial(face.center, cell) < 0.70f &&
          distanceToArterial(sites[b], cell) < 0.85f) continue;
      const auto start = graph.nodes()[reached[a]->node].position;
      const auto length = (start - face.center).length() + (face.center - sites[b]).length();
      if (length < shortest) {
        shortest = length;
        from = a;
        to = b;
        connection = face.center;
      }
    }
    if (to == count) break;

    const auto endpoint = graph.addNode({RoadPointKind::Parcel, cell.parent, to}, {sites[to], true});
    const auto mid = graph.addNode({RoadPointKind::ParcelBoundary, cell.parent, to}, {connection, true});
    unsigned traffic = reached[from]->traffic;
    if (from == root && !cell.roadCrossings.empty()) {
      const auto feeder = std::min_element(cell.roadCrossings.begin(), cell.roadCrossings.end(),
          [&](const RoadCrossing& a, const RoadCrossing& b) {
            return (a.position - connection).lengthSquared() < (b.position - connection).lengthSquared();
          });
      traffic = feeder->traffic;
    }
    const auto first = graph.addEdge(reached[from]->node, mid, traffic, RoadKind::Street);
    const auto second = graph.addEdge(mid, endpoint, traffic, RoadKind::Street);
    reached[to] = ParcelRoad{endpoint, from, {first, second}, reached[from]->distance + shortest, traffic};
    if (reached[to]->distance > reached[last]->distance) last = to;
  }

  auto streets = buildRoadMesh(graph.nodes(), graph.edges());
  mesh.streets.insert(mesh.streets.end(), streets.vertices.begin(), streets.vertices.end());
  if (cell.townCenter && last != root) {
    std::vector<std::size_t> route;
    for (auto next = last; next != root; next = reached[next]->previous) {
      route.push_back(reached[next]->edges[1]);
      route.push_back(reached[next]->edges[0]);
    }
    auto& walk = mesh.walks.emplace_back(1, cell.center);
    for (auto it = route.rbegin(); it != route.rend(); ++it) {
      const auto& line = streets.centerlines[*it];
      walk.insert(walk.end(), line.begin() + 1, line.end());
    }
  }

  for (std::size_t i = 0; i < count; ++i) {
    if (i == root || !reached[i] || parcels[i].size() < 3) continue;
    const auto site = sites[i];
    const auto radius = roomAround(parcels[i], site);
    if (radius < 0.25f) continue;
    const auto& centerline = streets.centerlines[reached[i]->edges[1]];
    const auto delta = site - centerline[centerline.size() - 2];
    if (delta.lengthSquared() <= 0.0001f) continue;
    const auto direction = delta.normalized();
    const auto across = normal(direction);
    for (float side : {-1.f, 1.f}) {
      const auto center = site + across * (side * radius * 0.50f);
      if (distanceToArterial(center, cell) < 0.75f + radius * 0.32f) continue;
      const auto along = direction * (radius * (0.23f + unit() * 0.09f));
      const auto width = across * (radius * 0.18f);
      const sf::Color roof = side < 0 ? sf::Color(128, 69, 45, 237) : sf::Color(180, 108, 65, 240);
      quad(mesh.buildings, center - along - width, center + along - width,
           center + along + width, center - along + width, roof);
    }
  }
}

const char* localSiteName(LocalSite site) {
  switch (site) {
  case LocalSite::Civic: return "Civic square";
  case LocalSite::Port: return "Harbor";
  case LocalSite::Fishing: return "Fishing landing";
  case LocalSite::Market: return "Market";
  case LocalSite::Mine: return "Mine";
  case LocalSite::Farm: return "Farm";
  case LocalSite::Pasture: return "Livestock pasture";
  case LocalSite::HuntingCamp: return "Hunting camp";
  case LocalSite::Inn: return "Roadside inn";
  case LocalSite::Fort: return "Fort";
  case LocalSite::Castle: return "Castle";
  case LocalSite::CityWall: return "City wall";
  case LocalSite::CityGate: return "City gate";
  case LocalSite::Garrison: return "Garrison";
  case LocalSite::BanditCamp: return "Bandit camp";
  case LocalSite::Lighthouse: return "Lighthouse";
  case LocalSite::Cave: return "Cave";
  case LocalSite::Mill: return "Watermill";
  case LocalSite::Windmill: return "Windmill";
  case LocalSite::Bridge: return "Bridge";
  case LocalSite::Ford: return "Ford";
  case LocalSite::Well: return "Well";
  }
  return "";
}

void appendBridges(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                   const std::vector<sf::Vector2f>& road, const RiverGeometry& rivers,
                   std::size_t parent, std::size_t& ordinal, float width) {
  for (const auto& bridge : rivers.crossings(road, width)) {
    if (std::any_of(features.begin(), features.end(), [&](const LocalFeature& feature) {
          return feature.kind == LocalSite::Bridge && (feature.position - bridge.center).lengthSquared() < 0.25f;
        })) continue;

    appendBridgeDeck(vertices, features, bridge, parent, ordinal++, width);
  }
}

void appendCrossing(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                    const RiverCrossing& crossing, std::size_t ordinal) {
  const auto& span = crossing.span;
  if (crossing.kind == CrossingKind::Bridge) {
    appendBridgeDeck(vertices, features, span, crossing.parent, ordinal, crossing.halfWidth);
    return;
  }
  const auto heading = (span.path.back() - span.path.front()).normalized();
  const auto halfWidth = std::clamp(crossing.halfWidth * 0.82f, 0.33f, 0.86f);
  const auto side = normal(heading) * halfWidth;
  const auto wetStart = span.center - heading * (crossing.waterWidth / 2.f);
  const auto wetEnd = span.center + heading * (crossing.waterWidth / 2.f);
  quad(vertices, wetStart - side, wetEnd - side, wetEnd + side, wetStart + side, {116, 128, 112, 145});

  const auto stones = std::max(2, static_cast<int>(std::ceil(crossing.waterWidth / 0.42f)));
  for (int i = 0; i < stones; ++i) {
    const auto middle = wetStart + (wetEnd - wetStart) * ((i + 0.5f) / stones);
    const auto stoneCenter = middle + side * (i % 2 ? 0.2f : -0.2f);
    const auto along = heading * (crossing.waterWidth / stones * 0.28f);
    const auto across = side * 0.50f;
    quad(vertices, stoneCenter - along - across, stoneCenter + along - across,
                   stoneCenter + along + across, stoneCenter - along + across, {200, 190, 155, 204});
  }
  features.push_back({crossing.parent, LocalSite::Ford, ordinal, span.center,
                      std::max(halfWidth, span.length / 2.f), {}});
}

void appendBridgeDeck(std::vector<sf::Vertex>& vertices, std::vector<LocalFeature>& features,
                      const BridgeSpan& bridge, std::size_t parent, std::size_t ordinal, float width) {
  constexpr sf::Color rail(86, 66, 47);
  constexpr sf::Color deck(156, 128, 94);
  sf::Vector2f lastSide;
  for (std::size_t i = 0; i < bridge.path.size(); ++i) {
    const auto a = bridge.path[i == 0 ? i : i - 1];
    const auto b = bridge.path[std::min(i + 1, bridge.path.size() - 1)];
    const auto tangent = b - a;
    const auto side = tangent.lengthSquared() > 0.0001f ? normal(tangent.normalized()) * width : lastSide;
    if (i > 0) {
      const auto first = bridge.path[i - 1];
      const auto last = bridge.path[i];
      quad(vertices, first - lastSide, last - side, last + side, first + lastSide, rail);
      quad(vertices, first - lastSide * 0.76f, last - side * 0.76f,
           last + side * 0.76f, first + lastSide * 0.76f, deck);
    }
    lastSide = side;
  }
  features.push_back({parent, LocalSite::Bridge, ordinal, bridge.center,
                      std::max(width, bridge.length / 2.f), {}});
}
