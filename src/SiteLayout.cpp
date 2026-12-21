#include "mapgen/SiteLayout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {
using Point = sf::Vector2f;

constexpr sf::Color stone(157, 145, 123, 242);
constexpr sf::Color slate(77, 89, 98, 251);
constexpr sf::Color tile(158, 77, 52, 251);
constexpr sf::Color wood(144, 105, 68, 249);
constexpr sf::Color yard(175, 149, 109, 211);
constexpr sf::Color paving(201, 181, 146, 242);
constexpr sf::Color grass(99, 123, 66, 227);

Point unit(Point direction) {
  return direction.lengthSquared() > 0.0001f ? direction.normalized() : Point{1.f, 0.f};
}

float distanceSquared(Point point, const LocalSegment& segment) {
  const auto& [a, b] = segment;
  const auto delta = b - a;
  const auto length = delta.lengthSquared();
  const auto fraction = length > 0.0001f ? std::clamp((point - a).dot(delta) / length, 0.f, 1.f) : 0.f;
  return (point - a - delta * fraction).lengthSquared();
}

Point project(Point point, const LocalSegment& segment) {
  const auto delta = segment.second - segment.first;
  if (delta.lengthSquared() <= 0.0001f) return segment.first;
  return segment.first + delta * std::clamp((point - segment.first).dot(delta) / delta.lengthSquared(), 0.f, 1.f);
}

bool fits(const LocalCellInput& cell, Point position, float radius) {
  for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
    const auto a = cell.boundary[i];
    const auto edge = cell.boundary[(i + 1) % cell.boundary.size()] - a;
    const float length = edge.length();
    const float sign = edge.cross(cell.center - a) < 0.f ? -1.f : 1.f;
    if (length > 0.001f && sign * edge.cross(position - a) < radius * length) return false;
  }
  return true;
}

std::optional<Point> riverBank(const RiverGeometry& rivers, Point dry, Point wet) {
  if (rivers.contains(dry) || !rivers.contains(wet)) return std::nullopt;
  for (int step = 0; step < 8; ++step) {
    const auto middle = (dry + wet) / 2.f;
    if (rivers.contains(middle)) wet = middle;
    else dry = middle;
  }
  return (dry + wet) / 2.f;
}

struct Plan {
  LocalDetailMesh& mesh;
  Point origin;
  Point along;
  float scale;

  Point at(Point local) const {
    return origin + (along * local.x + Point{-along.y, along.x} * local.y) * scale;
  }

  template<std::size_t N>
  void polygon(std::vector<sf::Vertex>& out, const std::array<Point, N>& points, sf::Color color) const {
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
      out.insert(out.end(), {{at(points.front()), color}, {at(points[i]), color}, {at(points[i + 1]), color}});
    }
  }

  void rect(std::vector<sf::Vertex>& out, Point low, Point high, sf::Color color) const {
    const std::array corners{low, Point{high.x, low.y}, high, Point{low.x, high.y}};
    polygon(out, corners, color);
  }

  void roof(Point low, Point high, sf::Color color) const {
    const Point shadow{0.05f, 0.07f};
    rect(mesh.buildings, low + shadow, high + shadow, sf::Color(37, 34, 30, 120));
    const auto ridge = (low.y + high.y) / 2.f;
    rect(mesh.buildings, low, {high.x, ridge}, color + sf::Color(24, 21, 17, 0));
    rect(mesh.buildings, {low.x, ridge}, high, color);
  }

  void disc(Point center, float radius, sf::Color color) const {
    std::array<Point, 9> points{center};
    for (std::size_t i = 1; i < points.size(); ++i) {
      points[i] = center + Point(radius, sf::degrees(static_cast<float>(i - 1) * 360.f / 7.f));
    }
    polygon(mesh.buildings, points, color);
  }
};

float preferredSize(LocalSite site) {
  switch (site) {
  case LocalSite::Civic: return 5.3f;
  case LocalSite::Fort: return 5.0f;
  case LocalSite::Castle: return 6.4f;
  case LocalSite::Garrison: return 4.4f;
  case LocalSite::BanditCamp: return 3.8f;
  case LocalSite::Farm: return 4.7f;
  case LocalSite::Pasture: return 5.4f;
  case LocalSite::HuntingCamp: return 3.2f;
  case LocalSite::Port:
  case LocalSite::Market: return 4.1f;
  case LocalSite::Mine: return 4.6f;
  case LocalSite::Inn:
  case LocalSite::Fishing: return 3.2f;
  case LocalSite::Lighthouse:
  case LocalSite::Cave: return 2.5f;
  case LocalSite::Mill: return 3.7f;
  case LocalSite::Windmill: return 3.2f;
  case LocalSite::Well: return 1.65f;
  case LocalSite::Bridge:
  case LocalSite::Ford:
  case LocalSite::CityWall:
  case LocalSite::CityGate: return 0.f;
  }
  return 3.f;
}

void drawSite(const Plan& plan, LocalSite site, std::uint32_t seed) {
  auto& ground = plan.mesh.ground;
  auto& buildings = plan.mesh.buildings;
  switch (site) {
  case LocalSite::Civic:
    plan.rect(ground, {-0.77f, -0.62f}, {0.77f, 0.63f}, paving);
    for (float x : {-0.65f, -0.2f, 0.25f, 0.70f}) {
      plan.rect(ground, {x, -0.61f}, {x + 0.025f, 0.62f}, yard);
    }
    plan.roof({-0.64f, -0.52f}, {0.64f, -0.12f}, slate);
    plan.roof({-0.16f, -0.64f}, {0.16f, 0.02f}, tile);
    plan.disc({0.f, 0.32f}, 0.15f, stone);
    plan.disc({0.f, 0.32f}, 0.10f, sf::Color(96, 142, 153));
    break;
  case LocalSite::Market:
    plan.rect(ground, {-0.71f, -0.65f}, {0.71f, 0.65f}, paving);
    plan.roof({-0.62f, -0.55f}, {0.62f, -0.27f}, wood);
    for (float y : {0.02f, 0.34f}) {
      for (float x : {-0.54f, -0.18f, 0.18f, 0.54f}) {
        plan.roof({x - 0.13f, y}, {x + 0.13f, y + 0.15f},
                  x * y > 0.f ? sf::Color(166, 74, 62) : sf::Color(180, 151, 87));
      }
    }
    break;
  case LocalSite::Port:
  case LocalSite::Fishing:
    plan.rect(ground, {-0.75f, -0.54f}, {0.75f, 0.54f}, yard);
    plan.roof({-0.61f, -0.48f}, {0.58f, -0.15f}, site == LocalSite::Port ? slate : tile);
    for (float x : {-0.46f, 0.12f, 0.44f}) {
      plan.roof({x - 0.09f, 0.14f}, {x + 0.16f, 0.44f}, wood);
    }
    break;
  case LocalSite::Fort:
    plan.rect(ground, {-0.69f, -0.66f}, {0.69f, 0.66f}, grass);
    for (float side : {-1.f, 1.f}) {
      const float y = side * 0.58f;
      const float x = side * 0.61f;
      plan.rect(buildings, {-0.66f, y - 0.055f}, {0.66f, y + 0.055f}, stone);
      plan.rect(buildings, {x - 0.055f, -0.60f}, {x + 0.055f, 0.60f}, stone);
    }
    for (float x : {-0.61f, 0.61f}) {
      for (float y : {-0.58f, 0.58f}) plan.disc({x, y}, 0.15f, slate);
    }
    plan.roof({-0.27f, -0.30f}, {0.27f, 0.22f}, slate);
    break;
  case LocalSite::Castle: {
    constexpr sf::Color wall(149, 144, 129);
    constexpr sf::Color cap(196, 187, 165);
    constexpr sf::Color foundation(79, 74, 65);
    plan.rect(ground, {-0.68f, -0.65f}, {0.68f, 0.63f}, paving);
    for (float x : {-0.67f, 0.58f}) {
      plan.rect(buildings, {x, -0.61f}, {x + 0.09f, 0.62f}, wall);
    }
    plan.rect(buildings, {-0.65f, -0.64f}, {0.65f, -0.55f}, wall);
    plan.rect(buildings, {-0.65f, 0.55f}, {-0.15f, 0.64f}, wall);
    plan.rect(buildings, {0.15f, 0.55f}, {0.65f, 0.64f}, wall);
    for (float x : {-0.61f, 0.61f}) {
      for (float y : {-0.59f, 0.59f}) {
        plan.disc({x + 0.035f, y + 0.038f}, 0.148f, foundation);
        plan.disc({x, y}, 0.15f, cap);
        plan.disc({x, y}, 0.101f, slate);
      }
    }
    for (float x : {-0.17f, 0.17f}) {
      plan.rect(buildings, {x - 0.039f, 0.49f}, {x + 0.039f, 0.67f}, cap);
    }
    plan.rect(buildings, {-0.34f, -0.40f}, {0.34f, 0.12f}, cap);
    plan.roof({-0.28f, -0.34f}, {0.25f, 0.055f}, slate);
    plan.rect(ground, {-0.12f, 0.08f}, {0.12f, 0.73f}, sf::Color(179, 152, 114, 237));
    plan.roof({0.36f, 0.13f}, {0.53f, 0.37f}, tile);
    break;
  }
  case LocalSite::Garrison: {
    constexpr sf::Color palisade(110, 81, 57, 245);
    plan.rect(ground, {-0.70f, -0.60f}, {0.70f, 0.65f}, sf::Color(145, 131, 98, 210));
    plan.rect(buildings, {-0.70f, -0.61f}, {0.70f, -0.56f}, palisade);
    for (float x : {-0.70f, 0.65f}) plan.rect(buildings, {x, -0.59f}, {x + 0.05f, 0.61f}, palisade);
    plan.rect(buildings, {-0.70f, 0.59f}, {-0.15f, 0.64f}, palisade);
    plan.rect(buildings, {0.15f, 0.59f}, {0.70f, 0.64f}, palisade);
    plan.roof({-0.53f, -0.46f}, {-0.18f, 0.36f}, tile);
    plan.roof({0.18f, -0.46f}, {0.53f, 0.23f}, tile);
    plan.roof({0.39f, 0.31f}, {0.57f, 0.49f}, slate);
    plan.disc({0.03f, -0.36f}, 0.075f, stone);
    break;
  }
  case LocalSite::BanditCamp: {
    const std::array clearing{Point{-0.57f, -0.35f}, Point{-0.19f, -0.64f}, Point{0.56f, -0.44f},
                              Point{0.67f, 0.25f}, Point{0.16f, 0.58f}, Point{-0.60f, 0.34f}};
    plan.polygon(ground, clearing, sf::Color(101, 90, 62, 157));
    for (std::size_t i = 0; i < 3; ++i) {
      constexpr std::array origins{Point{-0.33f, -0.12f}, Point{0.02f, -0.34f}, Point{0.39f, 0.13f}};
      const auto p = origins[i];
      const Plan tent{plan.mesh, plan.at(p), plan.along.rotatedBy(sf::degrees(-35.f + 31.f * i)), plan.scale};
      const std::array cover{Point{-0.17f, 0.12f}, Point{0.015f, -0.22f}, Point{0.19f, 0.13f}};
      tent.polygon(buildings, cover, (i + seed) % 2 ? sf::Color(142, 128, 98) : sf::Color(107, 120, 83));
      tent.polygon(buildings, std::array{cover[0], cover[1], Point{0.015f, 0.125f}}, sf::Color(99, 91, 67));
    }
    plan.disc({0.f, 0.19f}, 0.104f, stone);
    plan.disc({0.f, 0.19f}, 0.052f, sf::Color(217, 113, 56));
    plan.rect(buildings, {-0.41f, 0.29f}, {-0.21f, 0.41f}, wood);
    break;
  }
  case LocalSite::Farm:
    for (float x : {-0.73f, -0.47f, -0.21f}) {
      plan.rect(ground, {x, -0.62f}, {x + 0.21f, 0.63f}, sf::Color(179, 146, 70, 207));
      for (float y = -0.53f; y < 0.63f; y += 0.18f) {
        plan.rect(ground, {x + 0.01f, y}, {x + 0.20f, y + 0.04f}, grass);
      }
    }
    plan.rect(ground, {0.065f, -0.56f}, {0.63f, 0.56f}, yard);
    plan.roof({0.12f, -0.49f}, {0.56f, -0.17f}, tile);
    plan.roof({0.24f, 0.12f}, {0.60f, 0.39f}, wood);
    plan.roof({0.13f, 0.43f}, {0.35f, 0.58f}, tile);
    break;
  case LocalSite::Inn:
    plan.rect(ground, {-0.74f, -0.53f}, {0.74f, 0.53f}, paving);
    plan.roof({-0.66f, -0.46f}, {0.67f, -0.07f}, tile);
    plan.roof({-0.66f, -0.07f}, {-0.33f, 0.44f}, tile);
    plan.roof({0.39f, 0.10f}, {0.67f, 0.45f}, wood);
    plan.roof({-0.18f, 0.24f}, {0.18f, 0.46f}, slate);
    break;
  case LocalSite::Mine: {
    constexpr sf::Color spoil(110, 108, 94, 238);
    constexpr sf::Color timber(109, 78, 53, 255);
    plan.rect(ground, {-0.77f, -0.61f}, {0.72f, 0.61f}, sf::Color(145, 130, 106, 215));
    const std::array outcrop{Point{-0.70f, -0.22f}, Point{-0.50f, -0.59f}, Point{0.20f, -0.54f},
                             Point{0.41f, -0.28f}, Point{0.29f, -0.06f}, Point{-0.56f, -0.06f}};
    plan.polygon(buildings, outcrop, spoil);
    plan.disc({-0.18f, -0.28f}, 0.23f, sf::Color(58, 52, 44));
    plan.rect(buildings, {-0.32f, -0.28f}, {-0.04f, -0.07f}, sf::Color(34, 30, 26));
    for (float x : {-0.37f, -0.03f}) plan.rect(buildings, {x, -0.26f}, {x + 0.055f, -0.05f}, timber);
    plan.rect(buildings, {-0.38f, -0.31f}, {0.03f, -0.25f}, wood);
    plan.rect(ground, {-0.31f, -0.08f}, {-0.03f, 0.56f}, sf::Color(174, 150, 117, 230));
    plan.roof({0.18f, 0.04f}, {0.66f, 0.37f}, slate);
    for (const Point pile : {Point{-0.53f, 0.16f}, Point{-0.47f, 0.41f}, Point{0.41f, 0.48f}}) {
      plan.disc(pile, 0.13f, spoil);
      plan.disc(pile + Point{-0.035f, -0.026f}, 0.078f, stone);
    }
    break;
  }
  case LocalSite::Pasture: {
    constexpr sf::Color posts(105, 78, 48, 246);
    plan.rect(ground, {-0.74f, -0.57f}, {0.74f, 0.57f}, sf::Color(137, 155, 81, 144));
    plan.rect(buildings, {-0.75f, 0.54f}, {0.74f, 0.568f}, posts);
    plan.rect(buildings, {-0.75f, -0.57f}, {-0.15f, -0.542f}, posts);
    plan.rect(buildings, {0.15f, -0.57f}, {0.74f, -0.542f}, posts);
    for (float x : {-0.72f, -0.40f, -0.16f, 0.16f, 0.42f, 0.72f}) {
      for (float y : {-0.57f, 0.54f}) {
        plan.rect(buildings, {x - 0.024f, y - 0.030f}, {x + 0.024f, y + 0.055f}, wood);
      }
    }
    plan.rect(buildings, {0.71f, -0.57f}, {0.74f, 0.57f}, posts);
    plan.rect(buildings, {-0.75f, -0.57f}, {-0.72f, 0.57f}, posts);
    plan.roof({-0.67f, -0.48f}, {-0.22f, -0.15f}, tile);
    plan.rect(buildings, {-0.65f, 0.24f}, {-0.46f, 0.34f}, wood);
    plan.rect(buildings, {-0.62f, 0.26f}, {-0.49f, 0.32f}, sf::Color(73, 123, 130));
    const bool cattle = (seed / 7) % 2 == 0;
    const auto coat = cattle ? sf::Color(163, 109, 66) : sf::Color(227, 219, 183);
    const auto head = cattle ? sf::Color(97, 63, 43) : sf::Color(123, 116, 100);
    const float radius = cattle ? 0.067f : 0.049f;
    for (const Point animal : {Point{-0.14f, 0.14f}, Point{0.11f, -0.26f}, Point{0.14f, 0.31f},
                               Point{0.36f, 0.06f}, Point{0.50f, -0.23f}, Point{0.49f, 0.35f}}) {
      plan.disc(animal + Point{0.025f, 0.021f}, radius * 1.07f, sf::Color(41, 38, 27, 105));
      plan.disc(animal, radius, coat);
      plan.disc(animal + Point{animal.y < 0.f ? radius * 0.85f : -radius * 0.85f, 0.018f}, radius * 0.52f, head);
    }
    break;
  }
  case LocalSite::HuntingCamp: {
    const std::array clearing{Point{-0.62f, -0.23f}, Point{-0.31f, -0.63f}, Point{0.56f, -0.46f},
                              Point{0.69f, 0.13f}, Point{0.24f, 0.64f}, Point{-0.52f, 0.48f}};
    plan.polygon(ground, clearing, sf::Color(123, 118, 79, 163));
    plan.roof({-0.52f, -0.38f}, {-0.07f, -0.09f}, wood);
    const std::array shelter{Point{0.14f, -0.33f}, Point{0.56f, -0.29f}, Point{0.41f, -0.01f}};
    plan.polygon(buildings, shelter, sf::Color(169, 151, 110));
    plan.disc({-0.07f, 0.23f}, 0.14f, stone);
    plan.disc({-0.07f, 0.23f}, 0.089f, sf::Color(66, 52, 37));
    plan.disc({-0.07f, 0.225f}, 0.043f, sf::Color(224, 124, 48));
    plan.rect(buildings, {0.26f, 0.21f}, {0.52f, 0.25f}, wood);
    plan.rect(buildings, {0.30f, 0.26f}, {0.47f, 0.37f}, sf::Color(123, 80, 55));
    break;
  }
  case LocalSite::Lighthouse:
    plan.disc({}, 0.42f, stone);
    plan.disc({}, 0.26f, sf::Color(229, 218, 183));
    plan.disc({}, 0.16f, tile);
    plan.disc({}, 0.075f, sf::Color(248, 208, 112));
    plan.roof({0.36f, -0.14f}, {0.68f, 0.18f}, slate);
    break;
  case LocalSite::Cave:
    plan.disc({-0.19f, -0.05f}, 0.50f, stone);
    plan.disc({0.22f, -0.10f}, 0.33f, slate);
    plan.disc({0.f, 0.15f}, 0.24f, sf::Color(36, 36, 34));
    plan.disc({0.52f, 0.29f}, 0.10f, stone);
    break;
  case LocalSite::Well:
    plan.rect(ground, {-0.53f, -0.51f}, {0.53f, 0.51f}, yard);
    plan.disc({0.07f, 0.10f}, 0.43f, sf::Color(42, 37, 30, 125));
    plan.disc({}, 0.41f, stone);
    plan.disc({}, 0.27f, sf::Color(41, 82, 91));
    plan.rect(buildings, {-0.39f, -0.075f}, {0.39f, 0.075f}, wood);
    plan.rect(buildings, {-0.044f, 0.06f}, {0.044f, 0.24f}, sf::Color(219, 180, 119));
    break;
  case LocalSite::Mill:
    plan.rect(ground, {-0.65f, -0.76f}, {0.62f, 0.29f}, sf::Color(153, 138, 109, 169));
    plan.rect(buildings, {-0.59f, -0.42f}, {0.57f, 0.34f}, stone);
    plan.roof({-0.55f, -0.46f}, {0.53f, 0.27f}, sf::Color(115, 77, 59, 255));
    plan.rect(buildings, {-0.50f, -0.10f}, {0.49f, -0.067f}, sf::Color(168, 115, 80, 255));
    plan.rect(buildings, {-0.37f, -0.40f}, {-0.24f, -0.24f}, stone);
    plan.rect(buildings, {0.32f, -0.66f}, {0.48f, -0.55f}, wood);
    break;
  case LocalSite::Windmill:
    plan.rect(ground, {-0.60f, -0.57f}, {0.60f, 0.57f}, yard);
    plan.disc({0.08f, 0.10f}, 0.38f, sf::Color(42, 37, 30, 125));
    plan.disc({}, 0.35f, stone);
    plan.disc({}, 0.25f, tile);
    for (unsigned blade = 0; blade < 4; ++blade) {
      const Plan sail{plan.mesh, plan.origin, plan.along.rotatedBy(sf::degrees(25.f + blade * 90.f)), plan.scale};
      sail.rect(buildings, {0.f, -0.035f}, {0.77f, 0.035f}, wood);
      const std::array canvas{Point{0.25f, 0.024f}, Point{0.72f, 0.024f},
                              Point{0.76f, 0.19f}, Point{0.34f, 0.15f}};
      sail.polygon(buildings, canvas, sf::Color(233, 215, 170));
    }
    plan.disc({}, 0.09f, slate);
    break;
  case LocalSite::Bridge:
  case LocalSite::Ford:
  case LocalSite::CityWall:
  case LocalSite::CityGate: break;
  }
}

bool waterfront(LocalSite site) {
  return site == LocalSite::Port || site == LocalSite::Fishing || site == LocalSite::Lighthouse;
}

bool crossesWater(Point from, Point to, const std::vector<LocalSegment>& waterways) {
  const auto along = to - from;
  for (const auto& [first, second] : waterways) {
    const auto water = second - first;
    const float denominator = along.cross(water);
    if (std::abs(denominator) < 0.0001f) continue;
    const float t = (first - from).cross(water) / denominator;
    const float u = (first - from).cross(along) / denominator;
    if (t >= 0.f && t <= 1.f && u >= 0.f && u <= 1.f) return true;
  }
  return false;
}

void drawTrack(LocalDetailMesh& mesh, Point from, Point to, unsigned traffic,
               const std::vector<LocalSegment>& waterways) {
  if ((from - to).lengthSquared() < 0.01f || crossesWater(from, to, waterways)) return;
  const auto path = buildRoadMesh({{from, true}, {to, true}}, {{0, 1, traffic, RoadKind::Track}});
  mesh.streets.insert(mesh.streets.end(), path.vertices.begin(), path.vertices.end());
}

std::optional<SitePlot> appendWatermill(LocalDetailMesh& mesh, const LocalCellInput& cell,
                                        const std::vector<LocalSegment>& streets,
                                        const std::vector<LocalSegment>& waterways,
                                        const std::vector<SitePlot>& occupied, const RiverGeometry* rivers) {
  if (!rivers || cell.roadCrossings.empty()) return std::nullopt;

  struct BankCandidate {
    const LocalSegment* segment;
    Point point;
    float distance;
  };
  std::vector<BankCandidate> candidates;
  for (const auto& segment : waterways) {
    if ((segment.second - segment.first).lengthSquared() < 0.02f) continue;
    const auto point = project(cell.center, segment);
    const auto distance = (point - cell.center).lengthSquared();
    if (distance < 19.f * 19.f) candidates.push_back({&segment, point, distance});
  }
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const auto& a, const auto& b) { return a.distance < b.distance; });

  for (float factor : {1.f, 0.80f, 0.64f, 0.52f}) {
    const float scale = preferredSize(LocalSite::Mill) * factor;
    const float radius = scale * 0.90f;
    std::vector<Point> sampled;
    for (const auto& candidate : candidates) {
      if (sampled.size() >= 12) break;
      const auto water = candidate.point;
      if (std::any_of(sampled.begin(), sampled.end(), [&](Point point) {
            return (point - water).lengthSquared() < 0.65f;
          })) continue;
      sampled.push_back(water);
      auto axis = unit(candidate.segment->second - candidate.segment->first);
      Point towardWater{-axis.y, axis.x};
      if ((cell.center - water).dot(towardWater) > 0.f) {
        axis = -axis;
        towardWater = -towardWater;
      }
      const auto bank = riverBank(*rivers, water - towardWater * 8.f, water);
      if (!bank || (*bank - water).lengthSquared() > 5.f * 5.f) continue;
      const auto position = *bank - towardWater * (0.41f * scale + 0.11f);
      const Plan mill{mesh, position, axis, scale};
      const std::array footprint{mill.at({-0.67f, -0.78f}), mill.at({0.64f, -0.78f}),
                                  mill.at({0.64f, 0.37f}), mill.at({-0.67f, 0.37f})};
      if (std::any_of(footprint.begin(), footprint.end(), [&](auto point) { return !fits(cell, point, 0.09f); }) ||
          !rivers->dryFootprint(footprint)) continue;
      if (std::any_of(streets.begin(), streets.end(), [&](const auto& road) {
            const auto separation = radius + 0.67f;
            return distanceSquared(position, road) < separation * separation;
          })) continue;
      if (std::any_of(occupied.begin(), occupied.end(), [&](const auto& plot) {
            const auto separation = radius + plot.radius + 0.1f;
            return (plot.center - position).lengthSquared() < separation * separation;
          })) continue;

      const auto entrance = mill.at({-0.12f, -0.74f});
      const RoadCrossing* feeder = nullptr;
      Point access;
      float shortest = std::numeric_limits<float>::max();
      for (const auto& road : cell.roadCrossings) {
        const auto join = project(entrance, {cell.center, road.position});
        const auto travel = (entrance - join).lengthSquared();
        if (travel >= shortest) continue;
        const auto direction = unit(entrance - join);
        const auto margin = Point{-direction.y, direction.x} * 0.12f;
        if (!rivers->dryFootprint({join - margin, entrance - margin, entrance + margin, join + margin})) continue;
        feeder = &road;
        access = join;
        shortest = travel;
      }
      if (!feeder) continue;

      const float channelRoom = (water - *bank).length() / scale;
      const float inset = std::min(0.13f, channelRoom * 0.57f);
      const float halfWheel = std::min(0.12f, channelRoom * 0.43f);
      const Plan wheel{mesh, *bank, axis, scale};
      if (!rivers->contains(wheel.at({0.f, inset}))) continue;
      drawSite(mill, LocalSite::Mill, cell.seed);
      wheel.rect(mesh.buildings, {-0.33f, inset - halfWheel}, {0.33f, inset + halfWheel},
                 sf::Color(81, 56, 38));
      wheel.rect(mesh.buildings, {-0.30f, inset - halfWheel * 0.60f}, {0.30f, inset + halfWheel * 0.60f}, wood);
      for (float x : {-0.27f, -0.16f, -0.05f, 0.06f, 0.17f, 0.28f}) {
        wheel.rect(mesh.buildings, {x - 0.023f, inset - halfWheel * 0.88f},
                   {x + 0.023f, inset + halfWheel * 0.88f}, sf::Color(183, 142, 93));
      }
      wheel.rect(mesh.buildings, {-0.037f, -0.20f}, {0.037f, inset + halfWheel * 0.24f}, sf::Color(92, 63, 41));
      wheel.disc({0.f, inset}, 0.058f, stone);
      drawTrack(mesh, access, entrance, feeder->traffic, waterways);
      mesh.features.push_back({cell.parent, LocalSite::Mill, 0, position, radius,
                               cell.site == LocalSite::Mill ? cell.siteName : std::string{}});
      return SitePlot{position, radius};
    }
  }
  return std::nullopt;
}

void drawDocks(LocalDetailMesh& mesh, const LocalCellInput& cell, LocalSite site,
               const LocalSegment& shore, Point landing, float scale) {
  if (site == LocalSite::Lighthouse) return;
  const auto edge = shore.second - shore.first;
  const auto length = edge.length();
  if (length < 1.f) return;
  auto axis = edge / length;
  if (axis.cross(cell.center - landing) > 0.f) axis = -axis;
  const float span = std::min(scale, 0.40f * length);
  const Plan dock{mesh, landing, axis, span};
  dock.rect(mesh.buildings, {-0.83f, -0.17f}, {0.83f, 0.23f}, wood);
  const int count = site == LocalSite::Port && length > 4.f ? 3 : 1;
  for (int i = 0; i < count; ++i) {
    const float x = (static_cast<float>(i) - (count - 1) / 2.f) * 0.52f;
    const float end = site == LocalSite::Port ? 1.37f - std::abs(x) * 0.24f : 0.91f;
    dock.rect(mesh.buildings, {x - 0.09f, 0.17f}, {x + 0.09f, end}, wood);
    dock.rect(mesh.buildings, {x - 0.12f, end - 0.14f}, {x + 0.12f, end}, stone);
  }
}
}

std::optional<SitePlot> appendSiteLayout(LocalDetailMesh& mesh, const LocalCellInput& cell,
                                         LocalSite site, const std::vector<LocalSegment>& streets,
                                         const std::vector<LocalSegment>& waterways,
                                         const std::vector<SitePlot>& occupied,
                                         const RiverGeometry* rivers) {
  if (cell.boundary.size() < 3 || isRiverCrossing(site) ||
      site == LocalSite::CityWall || site == LocalSite::CityGate) return std::nullopt;
  if (site == LocalSite::Mill) return appendWatermill(mesh, cell, streets, waterways, occupied, rivers);
  Point axis{1.f, 0.f};
  if (!cell.roadCrossings.empty()) {
    const auto leading = std::max_element(cell.roadCrossings.begin(), cell.roadCrossings.end(),
                                         [](const auto& a, const auto& b) { return a.traffic < b.traffic; });
    axis = unit(leading->position - cell.center);
  } else if (!streets.empty()) {
    axis = unit(streets.front().second - streets.front().first);
  }
  const LocalSegment* shore = nullptr;
  if (waterfront(site) && !cell.shore.empty()) {
    float best = std::numeric_limits<float>::max();
    for (const auto& edge : cell.shore) {
      if ((edge.second - edge.first).lengthSquared() < 4.f) continue;
      const auto focus = cell.landing.value_or(cell.center);
      const float score = distanceSquared(focus, edge);
      if (score < best) {
        shore = &edge;
        best = score;
      }
    }
    if (shore) axis = unit(shore->second - shore->first);
  }

  const Point across{-axis.y, axis.x};
  Point coast = cell.center;
  if (shore) {
    const auto middle = (shore->first + shore->second) / 2.f;
    coast = cell.landing ? (project(*cell.landing, *shore) + middle) / 2.f : middle;
  }
  const Point inland = unit(cell.center - coast);
  const float side = cell.seed % 2 ? 1.f : -1.f;
  for (float factor : {1.f, 0.76f, 0.54f, 0.36f}) {
    const float scale = preferredSize(site) * factor;
    const float radius = scale * 1.06f;
    const auto candidate = shore ? coast + inland * (radius * 1.25f + 0.30f) : cell.center;
    const float offset = radius + 1.25f;
    const std::array positions{candidate, candidate + (across * side + axis * 0.3f) * offset,
      candidate - (across * side + axis * 0.3f) * offset, candidate + axis * offset,
      candidate - axis * offset, candidate + (axis + across * side) * offset,
      candidate - (axis - across * side) * offset, candidate + (axis - across * side) * offset,
      candidate - (axis + across * side) * offset, cell.center};
    for (const auto position : positions) {
      if (!fits(cell, position, radius)) continue;
      const bool fortified = site == LocalSite::Castle || site == LocalSite::Garrison;
      Point access = cell.center;
      if (fortified && !streets.empty()) {
        const auto street = std::min_element(streets.begin(), streets.end(), [&](const auto& a, const auto& b) {
          return distanceSquared(position, a) < distanceSquared(position, b);
        });
        access = project(position, *street);
      }
      const auto towardAccess = unit(access - position);
      Point plotAxis = axis;
      if (site == LocalSite::Pasture) plotAxis = {-towardAccess.y, towardAccess.x};
      if (site == LocalSite::Mine || fortified) plotAxis = {towardAccess.y, -towardAccess.x};
      if (rivers) {
        const auto frontage = plotAxis * (scale * 0.81f);
        const auto depth = Point{-plotAxis.y, plotAxis.x} * (scale * 0.76f);
        if (!rivers->dryFootprint({position - frontage - depth, position + frontage - depth,
                                   position + frontage + depth, position - frontage + depth})) continue;
      }
      const auto clear = [&](const std::vector<LocalSegment>& segments, float margin) {
        const auto clearance = radius + margin;
        return std::none_of(segments.begin(), segments.end(), [&](const auto& segment) {
          return distanceSquared(position, segment) < clearance * clearance;
        });
      };
      if (!clear(streets, 0.67f) || !clear(waterways, 1.3f)) continue;
      if (std::any_of(occupied.begin(), occupied.end(), [&](const SitePlot& plot) {
            const auto separation = radius + plot.radius + 0.1f;
            return (plot.center - position).lengthSquared() < separation * separation;
          })) continue;
      const RoadCrossing* feeder = nullptr;
      float distance = std::numeric_limits<float>::max();
      for (const auto& road : cell.roadCrossings) {
        const auto join = project(position, {cell.center, road.position});
        const auto candidateDistance = (position - join).lengthSquared();
        if (candidateDistance < distance) {
          feeder = &road;
          distance = candidateDistance;
        }
      }
      const bool ruralAccess = site == LocalSite::Farm || site == LocalSite::Inn || site == LocalSite::Windmill ||
                               site == LocalSite::Mine || site == LocalSite::Pasture || site == LocalSite::HuntingCamp;
      if (((feeder && ruralAccess) || fortified) && crossesWater(access, position, waterways)) continue;
      const Plan plot{mesh, position, plotAxis, scale};
      drawSite(plot, site, cell.seed);
      if (site != LocalSite::Well && site != LocalSite::BanditCamp &&
          ((feeder && !cell.townPlan) || (fortified && !streets.empty()) || (shore && (feeder || cell.landing)))) {
        auto entrance = position + towardAccess * (radius * 0.48f);
        if (fortified) entrance = plot.at({0.f, 0.64f});
        if (site == LocalSite::Pasture) entrance = plot.at({0.f, -0.58f});
        if (site == LocalSite::Mine) entrance = plot.at({-0.17f, 0.54f});
        const unsigned traffic = feeder ? feeder->traffic : 0;
        drawTrack(mesh, access, entrance, traffic, waterways);
        if (shore && site != LocalSite::Lighthouse) {
          drawTrack(mesh, position + unit(coast - position) * (radius * 0.48f), coast, traffic, waterways);
        }
      }
      if (shore && (feeder || cell.landing)) {
        drawDocks(mesh, cell, site, *shore, coast, scale);
        if (site != LocalSite::Lighthouse && (position - coast).lengthSquared() > 0.01f) {
          mesh.features.push_back({cell.parent, site, 1, coast, scale * 0.85f, cell.siteName});
        }
      }
      mesh.features.push_back({cell.parent, site, 0, position, radius,
                               cell.site == site ? cell.siteName : std::string{}});
      return SitePlot{position, radius};
    }
  }
  return std::nullopt;
}
