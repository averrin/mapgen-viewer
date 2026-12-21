#include "mapgen/Vegetation.hpp"
#include "mapgen/SiteLayout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

namespace {
using Point = sf::Vector2f;
using Bucket = std::pair<int, int>;
constexpr float bucketSize = 4.f;
constexpr int canopyDensity = 200;
constexpr float maximumPlantRadius = 1.36f;

struct Bounds {
  Point low, high;
};

Bucket bucketFor(Point point) {
  return {static_cast<int>(std::floor(point.x / bucketSize)),
          static_cast<int>(std::floor(point.y / bucketSize))};
}

template<typename Visit>
void nearbyBuckets(Bounds bounds, Visit visit) {
  const auto [left, top] = bucketFor(bounds.low);
  const auto [right, bottom] = bucketFor(bounds.high);
  for (int x = left; x <= right; ++x) {
    for (int y = top; y <= bottom; ++y) visit(Bucket{x, y});
  }
}

float distanceSquared(Point point, const LocalSegment& segment) {
  const auto delta = segment.second - segment.first;
  const auto length = delta.lengthSquared();
  const auto t = length > 0.0001f ? std::clamp((point - segment.first).dot(delta) / length, 0.f, 1.f) : 0.f;
  return (point - segment.first - delta * t).lengthSquared();
}

struct Obstructions {
  std::map<Bucket, std::vector<Bounds>> shapes;
  std::map<Bucket, std::vector<const RoadClearance*>> roads;

  void add(const std::vector<sf::Vertex>& vertices) {
    for (std::size_t i = 0; i + 2 < vertices.size(); i += 3) {
      const auto a = vertices[i].position;
      const auto b = vertices[i + 1].position;
      const auto c = vertices[i + 2].position;
      if (std::abs((b - a).cross(c - a)) < 0.0001f) continue;
      const Bounds bounds{{std::min({a.x, b.x, c.x}), std::min({a.y, b.y, c.y})},
                          {std::max({a.x, b.x, c.x}), std::max({a.y, b.y, c.y})}};
      nearbyBuckets(bounds, [&](Bucket bucket) { shapes[bucket].push_back(bounds); });
    }
  }

  bool clear(Point point, float radius) const {
    const Point margin{radius, radius};
    const Bounds footprint{point - margin, point + margin};
    bool free = true;
    nearbyBuckets(footprint, [&](Bucket bucket) {
      if (!free) return;
      const auto meshes = shapes.find(bucket);
      if (meshes != shapes.end()) {
        free = std::none_of(meshes->second.begin(), meshes->second.end(), [&](const Bounds& shape) {
          return shape.low.x < footprint.high.x && shape.high.x > footprint.low.x &&
                 shape.low.y < footprint.high.y && shape.high.y > footprint.low.y;
        });
      }
      const auto paths = roads.find(bucket);
      if (free && paths != roads.end()) {
        free = std::none_of(paths->second.begin(), paths->second.end(), [&](const auto* road) {
          const auto clearance = road->radius + radius;
          return distanceSquared(point, road->segment) < clearance * clearance;
        });
      }
    });
    return free;
  }
};

bool fits(const LocalCellInput& cell, Point point, float radius) {
  bool inside = false;
  for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
    const auto a = cell.boundary[i];
    const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
    if (distanceSquared(point, {a, b}) < radius * radius) return false;
    if ((a.y > point.y) != (b.y > point.y) &&
        point.x < a.x + (b.x - a.x) * (point.y - a.y) / (b.y - a.y)) inside = !inside;
  }
  return inside;
}

void crown(std::vector<sf::Vertex>& out, Point point, float radius, float angle,
           sf::Color light, sf::Color shade, bool conifer) {
  const unsigned segments = conifer ? 5 : 6;
  const auto shadow = Point(radius * 0.29f, radius * 0.24f);
  const sf::Color dark(25, 37, 24, 117);
  const auto at = [&](unsigned i) {
    const float variation = i % segments % 2 == 0 ? 1.f : 0.80f;
    return point + Point(radius * variation, sf::degrees(angle + i * 360.f / segments));
  };
  for (unsigned i = 0; i < segments; ++i) {
    const auto a = at(i);
    const auto b = at(i + 1);
    out.insert(out.end(), {{point + shadow, dark}, {a + shadow, dark}, {b + shadow, dark},
                          {point, light}, {a, shade}, {b, shade}});
  }
}

void tuft(std::vector<sf::Vertex>& out, Point point, float radius, sf::Color color) {
  for (float offset : {-0.33f, 0.f, 0.37f}) {
    const Point root = point + Point{offset * radius, 0.f};
    out.insert(out.end(), {{root - Point{0.12f, 0.f} * radius, color},
                          {root + Point{0.12f, 0.f} * radius, color},
                          {root + Point{offset * 0.55f, -0.75f + std::abs(offset)} * radius, color}});
  }
}
}

void appendVegetation(LocalDetailMesh& mesh, const std::vector<LocalCellInput>& cells,
                      const std::vector<RoadClearance>& roads, const RiverGeometry* rivers, int percent) {
  percent = std::clamp(percent, 0, MapDensity::maximum);
  if (!percent || std::none_of(cells.begin(), cells.end(), [](const auto& cell) {
        return cell.cover != VegetationCover::None;
      })) return;

  Obstructions occupied;
  occupied.add(mesh.buildings);
  occupied.add(mesh.streets);
  for (const auto& road : roads) {
    const auto& [a, b] = road.segment;
    const Point margin{road.radius, road.radius};
    nearbyBuckets({Point{std::min(a.x, b.x), std::min(a.y, b.y)} - margin,
                   Point{std::max(a.x, b.x), std::max(a.y, b.y)} + margin},
                  [&](Bucket bucket) { occupied.roads[bucket].push_back(&road); });
  }

  for (const auto& cell : cells) {
    if (cell.cover == VegetationCover::None || cell.boundary.size() < 3) continue;
    Bounds bounds{cell.boundary.front(), cell.boundary.front()};
    float area = 0.f;
    for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
      const auto a = cell.boundary[i];
      const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
      bounds.low = {std::min(bounds.low.x, a.x), std::min(bounds.low.y, a.y)};
      bounds.high = {std::max(bounds.high.x, a.x), std::max(bounds.high.y, a.y)};
      area += (a - cell.center).cross(b - cell.center) / 2.f;
    }
    const bool rainforest = cell.cover == VegetationCover::Rainforest;
    const bool forest = cell.cover == VegetationCover::Woodland || rainforest;
    const bool sparse = cell.cover == VegetationCover::Sparse;
    const bool town = cell.use == LocalLandUse::Town;
    const float density = (forest ? 0.11f : sparse ? 0.013f : 0.039f) *
                          (town ? 0.42f : 1.f) * (0.78f + 0.28f * std::clamp(cell.moisture, 0.f, 1.f));
    const auto countAt = [&](int amount) {
      return std::min(static_cast<unsigned>(std::abs(area) * density * amount / MapDensity::normal),
                      densityCount(96, amount));
    };
    if (!countAt(percent)) continue;
    std::mt19937 random(cell.seed ^ 0x7d340d3bu);
    const auto unit = [&] { return std::generate_canonical<float, 24>(random); };
    const auto size = bounds.high - bounds.low;
    const auto pointInBox = [&] { return bounds.low + Point{unit() * size.x, unit() * size.y}; };
    const std::array groves{pointInBox(), pointInBox(), pointInBox()};
    std::map<Bucket, std::vector<SitePlot>> plants;
    unsigned count = 0;
    const auto populate = [&](unsigned target, unsigned attempts, float spacing) {
      for (unsigned i = 0; i < attempts && count < target; ++i) {
        const auto grove = groves[random() % groves.size()];
        const auto point = forest && unit() < 0.53f
            ? grove + Point{(unit() - 0.5f) * size.x * 0.48f, (unit() - 0.5f) * size.y * 0.48f}
            : pointInBox();
        const bool tree = forest ? unit() < 0.89f : !sparse && unit() < 0.17f;
        const bool shrub = !tree && (sparse || unit() < 0.36f);
        const float radius = tree ? (rainforest ? 0.88f : 0.68f) + unit() * 0.48f :
                             shrub ? 0.36f + unit() * 0.31f : 0.35f + unit() * 0.16f;
        const float footprint = (tree || shrub) ? radius * 1.33f : radius;
        if (!fits(cell, point, footprint) || !occupied.clear(point, footprint + 0.12f)) continue;
        if (roads.empty() && std::any_of(cell.roadCrossings.begin(), cell.roadCrossings.end(), [&](const auto& road) {
              const auto clearance = footprint + 0.98f;
              return distanceSquared(point, {cell.center, road.position}) < clearance * clearance;
            })) continue;
        bool free = true;
        const auto reach = spacing * (radius + maximumPlantRadius);
        const Point margin{reach, reach};
        nearbyBuckets({point - margin, point + margin}, [&](Bucket bucket) {
          if (!free) return;
          const auto found = plants.find(bucket);
          if (found != plants.end()) {
            free = std::none_of(found->second.begin(), found->second.end(), [&](const SitePlot& plant) {
              const auto gap = spacing * (radius + plant.radius);
              return (point - plant.center).lengthSquared() < gap * gap;
            });
          }
        });
        if (!free) continue;
        if (std::any_of(mesh.features.begin(), mesh.features.end(), [&](const LocalFeature& feature) {
              const auto gap = footprint + feature.radius;
              return (point - feature.position).lengthSquared() < gap * gap;
            })) continue;
        const Point right{footprint, 0.f};
        const Point down{0.f, footprint};
        if (rivers && !rivers->dryFootprint({point - right - down, point + right - down,
                                            point + right + down, point - right + down})) continue;
        plants[bucketFor(point)].push_back({point, radius});
        ++count;
        if (tree || shrub) {
          const sf::Color lit = rainforest ? sf::Color(78, 133, 87) :
                                tree ? sf::Color(95, 133, 70) : sf::Color(126, 137, 76);
          const sf::Color dark = rainforest ? sf::Color(37, 89, 61) :
                                 tree ? sf::Color(48, 83, 49) : sf::Color(88, 106, 57);
          crown(mesh.vegetation, point, radius, unit() * 360.f, lit, dark, tree && !rainforest);
        } else {
          tuft(mesh.vegetation, point, radius, {114, 132, 62, 187});
        }
      }
    };
    const auto initial = countAt(std::min(percent, canopyDensity));
    populate(initial, initial * 5, 1.f);
    if (percent > canopyDensity) {
      const auto target = count ? (count * percent + canopyDensity / 2) / canopyDensity : countAt(percent);
      populate(target, (target - count) * 14, 0.61f);
    }
  }
}
