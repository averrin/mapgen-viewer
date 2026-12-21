#include "mapgen/Shoreline.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace {
using Point = sf::Vector2f;
using Key = std::pair<float, float>;
using Edge = std::pair<Key, Key>;
using Bucket = std::pair<int, int>;
constexpr float gridSize = 24.f;
constexpr float depthRange = 14.f;
constexpr float mouthBlend = 4.5f;
constexpr sf::Color lakeShallows(77, 116, 121);

Key key(Point point) { return {point.x, point.y}; }

Edge edgeKey(Point a, Point b) {
  const auto first = key(a);
  const auto second = key(b);
  return std::minmax(first, second);
}

template<typename Visit>
void bucketsNear(Point low, Point high, Visit visit) {
  const auto bucket = [](float x) { return static_cast<int>(std::floor(x / gridSize)); };
  for (int x = bucket(low.x); x <= bucket(high.x); ++x) {
    for (int y = bucket(low.y); y <= bucket(high.y); ++y) visit(Bucket{x, y});
  }
}

float lineDistance(Point point, Point a, Point b) {
  const auto line = b - a;
  if (line.lengthSquared() < 0.0001f) return (point - a).length();
  const auto t = std::clamp((point - a).dot(line) / line.lengthSquared(), 0.f, 1.f);
  return (point - a - line * t).length();
}

float smooth(float value) {
  const float t = std::clamp(value, 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

sf::Color mix(sf::Color a, sf::Color b, float t) {
  const auto channel = [t](float x, float y) { return static_cast<std::uint8_t>(std::round(x + (y - x) * t)); };
  return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), channel(a.a, b.a)};
}

template<typename ColorAt>
void shadeFace(std::vector<sf::Vertex>& out, const ShoreCell& cell, ColorAt color) {
  constexpr std::array radii{0.42f, 0.70f, 0.84f, 0.93f, 1.f};
  const sf::Vertex center{cell.center, color(cell.center)};
  for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
    const auto a = cell.boundary[i];
    const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
    const auto delta = b - a;
    if (delta.lengthSquared() < 0.0001f) continue;
    const auto subdivisions = std::max(1u, static_cast<unsigned>(std::ceil(delta.length() / 5.f)));
    for (unsigned j = 0; j < subdivisions; ++j) {
      const auto from = a + delta * (static_cast<float>(j) / subdivisions);
      const auto to = a + delta * (static_cast<float>(j + 1) / subdivisions);
      auto lastA = center;
      auto lastB = center;
      for (float radius : radii) {
        const auto nextA = cell.center + (from - cell.center) * radius;
        const auto nextB = cell.center + (to - cell.center) * radius;
        const sf::Vertex p{nextA, color(nextA)};
        const sf::Vertex q{nextB, color(nextB)};
        if (lastA.color.a || lastB.color.a || p.color.a || q.color.a) {
          out.insert(out.end(), {lastA, p, q});
          if (lastA.position != lastB.position) out.insert(out.end(), {lastA, q, lastB});
        }
        lastA = p;
        lastB = q;
      }
    }
  }
}
}

Shoreline::Shoreline(std::vector<ShoreCell> source)
    : cells(std::move(source)), shoreEdges(cells.size()), footprint(std::make_shared<WaterFootprint>()) {
  std::map<Edge, std::size_t> owners;
  std::map<Edge, std::vector<Point>> curves;
  std::set<Edge> lakeCurves;
  for (std::size_t cell = 0; cell < cells.size(); ++cell) {
    const auto& boundary = cells[cell].boundary;
    for (std::size_t i = 0; i < boundary.size(); ++i) {
      const auto a = boundary[i];
      const auto b = boundary[(i + 1) % boundary.size()];
      if ((b - a).lengthSquared() < 0.0001f) continue;
      const auto edge = edgeKey(a, b);
      const auto [owner, inserted] = owners.try_emplace(edge, cell);
      if (inserted) continue;
      const auto& other = cells[owner->second];
      if ((other.surface == Surface::Land) == (cells[cell].surface == Surface::Land)) continue;
      if (other.surface == Surface::Lake || cells[cell].surface == Surface::Lake) lakeCurves.insert(edge);
      const Point first{edge.first.first, edge.first.second};
      const Point last{edge.second.first, edge.second.second};
      const auto along = last - first;
      const float length = along.length();
      const auto normal = Point{-along.y, along.x} / length;
      const float space = std::min(std::abs(normal.dot(other.center - first)),
                                   std::abs(normal.dot(cells[cell].center - first)));
      const float amplitude = std::min({1.45f, length * 0.12f, space * 0.18f});
      const float phase = (first.x * 0.17f + first.y * 0.29f);
      const auto count = std::clamp(static_cast<unsigned>(std::ceil(length / 4.f)), 2u, 12u);
      auto& curve = curves[edge];
      curve = {first};
      for (unsigned j = 1; j < count; ++j) {
        const float t = static_cast<float>(j) / count;
        const float offset = amplitude * 4.f * t * (1.f - t) * std::sin(phase + t * 5.2f);
        curve.push_back(first + along * t + normal * offset);
      }
      curve.push_back(last);
    }
  }

  std::vector<LocalSegment> segments;
  std::map<Bucket, std::vector<std::size_t>> index;
  for (const auto& entry : curves) {
    const auto& curve = entry.second;
    for (std::size_t i = 1; i < curve.size(); ++i) {
      const auto a = curve[i - 1];
      const auto b = curve[i];
      const Point low{std::min(a.x, b.x) - depthRange, std::min(a.y, b.y) - depthRange};
      const Point high{std::max(a.x, b.x) + depthRange, std::max(a.y, b.y) + depthRange};
      bucketsNear(low, high, [&](Bucket bucket) { index[bucket].push_back(segments.size()); });
      segments.emplace_back(a, b);
      if (lakeCurves.count(entry.first)) {
        const Point lakeLow{std::min(a.x, b.x) - mouthBlend, std::min(a.y, b.y) - mouthBlend};
        const Point lakeHigh{std::max(a.x, b.x) + mouthBlend, std::max(a.y, b.y) + mouthBlend};
        bucketsNear(lakeLow, lakeHigh, [&](Bucket bucket) { lakeIndex[bucket].push_back(lakeEdges.size()); });
        lakeEdges.emplace_back(a, b);
      }
    }
  }
  const auto distance = [&](Point point) {
    const Bucket bucket{static_cast<int>(std::floor(point.x / gridSize)),
                        static_cast<int>(std::floor(point.y / gridSize))};
    float best = depthRange;
    const auto found = index.find(bucket);
    if (found != index.end()) {
      for (const auto i : found->second) {
        const auto& [a, b] = segments[i];
        best = std::min(best, lineDistance(point, a, b));
      }
    }
    return best;
  };

  for (std::size_t cellIndex = 0; cellIndex < cells.size(); ++cellIndex) {
    auto& cell = cells[cellIndex];
    std::vector<Point> boundary;
    for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
      const auto a = cell.boundary[i];
      const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
      boundary.push_back(a);
      const auto curve = curves.find(edgeKey(a, b));
      if (curve == curves.end()) continue;
      const auto& points = curve->second;
      const bool forward = a == points.front();
      if (forward) boundary.insert(boundary.end(), points.begin() + 1, points.end() - 1);
      else boundary.insert(boundary.end(), points.rbegin() + 1, points.rend() - 1);
      for (std::size_t j = 1; j < points.size(); ++j) shoreEdges[cellIndex].emplace_back(points[j - 1], points[j]);
    }
    cell.boundary = std::move(boundary);
    if (cell.surface != Surface::Land) footprint->addFace(cell.center, cell.boundary);
    const bool nearShore = std::any_of(cell.boundary.begin(), cell.boundary.end(), [&](Point point) {
      return distance(point) < 9.f;
    });
    if (cell.surface == Surface::Lake) {
      shadeFace(lakeMesh, cell, [&](Point point) {
        const float ripple = 0.12f * std::sin(point.x * 0.19f + point.y * 0.11f);
        const float depth = smooth(distance(point) / depthRange);
        return mix(lakeShallows, {43, 73, 94}, std::clamp(depth + ripple * depth, 0.f, 1.f));
      });
    } else if (nearShore && cell.surface == Surface::Sea) {
      shadeFace(shelfMesh, cell, [&](Point point) {
        const float shelf = 1.f - smooth(distance(point) / 8.5f);
        return sf::Color(73, 116, 123, static_cast<std::uint8_t>(191.f * shelf));
      });
    } else if (nearShore) {
      shadeFace(bankMesh, cell, [&](Point point) {
        const float bank = 1.f - smooth(distance(point) / 4.1f);
        return sf::Color(126, 128, 93, static_cast<std::uint8_t>(92.f * bank));
      });
    }
  }
}

void Shoreline::blendLakeMouths(std::vector<sf::Vertex>& rivers) const {
  for (auto& vertex : rivers) {
    const Bucket bucket{static_cast<int>(std::floor(vertex.position.x / gridSize)),
                        static_cast<int>(std::floor(vertex.position.y / gridSize))};
    const auto found = lakeIndex.find(bucket);
    if (found == lakeIndex.end()) continue;
    float distance = mouthBlend;
    for (const auto i : found->second) {
      const auto& [a, b] = lakeEdges[i];
      distance = std::min(distance, lineDistance(vertex.position, a, b));
    }
    vertex.color = mix(vertex.color, lakeShallows, 1.f - smooth(distance / mouthBlend));
  }
}
