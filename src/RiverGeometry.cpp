#include "mapgen/RiverGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace {
using Point = sf::Vector2f;
using Triangle = std::array<Point, 3>;
using Polygon = std::vector<sf::Vertex>;
constexpr float bucketSize = 24.f;
constexpr float epsilon = 0.0001f;

template<typename Iterator>
sf::FloatRect boundsOf(Iterator first, Iterator last) {
  auto low = *first;
  auto high = *first;
  for (auto item = first; item != last; ++item) {
    low = {std::min(low.x, item->x), std::min(low.y, item->y)};
    high = {std::max(high.x, item->x), std::max(high.y, item->y)};
  }
  const Point margin{epsilon, epsilon};
  return {low - margin, high - low + margin * 2.f};
}

template<typename Visit>
void visitBuckets(sf::FloatRect bounds, Visit visit) {
  const auto last = bounds.position + bounds.size;
  const auto bucket = [](float value) { return static_cast<int>(std::floor(value / bucketSize)); };
  for (int x = bucket(bounds.position.x); x <= bucket(last.x); ++x) {
    for (int y = bucket(bounds.position.y); y <= bucket(last.y); ++y) visit(std::make_pair(x, y));
  }
}

std::array<Triangle, 2> triangles(const std::array<Point, 4>& c) {
  return {{{c[0], c[1], c[2]}, {c[1], c[3], c[2]}}};
}

float winding(const Triangle& triangle) {
  return (triangle[1] - triangle[0]).cross(triangle[2] - triangle[0]);
}

std::optional<std::pair<float, float>> clipSegment(Point a, Point b, const Triangle& triangle) {
  const auto orientation = winding(triangle);
  if (std::abs(orientation) < epsilon) return std::nullopt;
  const float sign = orientation > 0.f ? 1.f : -1.f;
  float first = 0.f;
  float last = 1.f;
  for (std::size_t i = 0; i < triangle.size(); ++i) {
    const auto corner = triangle[i];
    const auto edge = (triangle[(i + 1) % triangle.size()] - corner) * sign;
    const auto start = edge.cross(a - corner);
    const auto finish = edge.cross(b - corner);
    if (start < 0.f && finish < 0.f) return std::nullopt;
    if (start < 0.f) first = std::max(first, start / (start - finish));
    if (finish < 0.f) last = std::min(last, start / (start - finish));
    if (last < first) return std::nullopt;
  }
  return std::pair{first, last};
}

float distanceSquared(Point point, Point a, Point b) {
  const auto delta = b - a;
  if (delta.lengthSquared() < epsilon) return (point - a).lengthSquared();
  const auto t = std::clamp((point - a).dot(delta) / delta.lengthSquared(), 0.f, 1.f);
  return (point - a - delta * t).lengthSquared();
}

int bankAt(Point point, const std::array<Point, 4>& corners) {
  const auto left = distanceSquared(point, corners[0], corners[2]);
  const auto right = distanceSquared(point, corners[1], corners[3]);
  if (std::min(left, right) > 0.0025f || std::abs(left - right) < epsilon) return -1;
  return left < right ? 0 : 1;
}

sf::Vertex interpolate(const sf::Vertex& a, const sf::Vertex& b, float t) {
  const auto mix = [t](float x, float y) { return static_cast<std::uint8_t>(std::round(x + (y - x) * t)); };
  return {a.position + (b.position - a.position) * t,
          sf::Color(mix(a.color.r, b.color.r), mix(a.color.g, b.color.g),
                    mix(a.color.b, b.color.b), mix(a.color.a, b.color.a))};
}

void subtractTriangle(const Polygon& polygon, const Triangle& water, std::vector<Polygon>& dry) {
  const auto orientation = winding(water);
  if (std::abs(orientation) < epsilon) {
    dry.push_back(polygon);
    return;
  }
  const float sign = orientation > 0.f ? 1.f : -1.f;
  auto wet = polygon;
  std::vector<Polygon> outsidePieces;
  for (std::size_t i = 0; i < water.size() && wet.size() >= 3; ++i) {
    const auto corner = water[i];
    const auto edge = (water[(i + 1) % water.size()] - corner) * sign;
    Polygon inside, outside;
    auto previous = wet.back();
    auto last = edge.cross(previous.position - corner);
    for (const auto& vertex : wet) {
      const auto current = edge.cross(vertex.position - corner);
      if ((last < 0.f) != (current < 0.f)) {
        const auto boundary = interpolate(previous, vertex, last / (last - current));
        inside.push_back(boundary);
        outside.push_back(boundary);
      }
      (current < 0.f ? outside : inside).push_back(vertex);
      previous = vertex;
      last = current;
    }
    if (outside.size() >= 3) outsidePieces.push_back(std::move(outside));
    wet = std::move(inside);
  }
  float area = 0.f;
  for (std::size_t i = 1; i + 1 < wet.size(); ++i) {
    area += (wet[i].position - wet.front().position).cross(wet[i + 1].position - wet.front().position);
  }
  if (std::abs(area) < epsilon) {
    dry.push_back(polygon);
  } else {
    for (auto& piece : outsidePieces) dry.push_back(std::move(piece));
  }
}
}

void RiverGeometry::addStrip(const std::vector<sf::Vertex>& strip) {
  if (strip.size() < 4) return;
  if (!stripVertices.empty()) {
    stripVertices.push_back(stripVertices.back());
    stripVertices.push_back(strip.front());
  }
  stripVertices.insert(stripVertices.end(), strip.begin(), strip.end());
  const auto river = riverCount++;
  for (std::size_t i = 2; i + 1 < strip.size(); i += 2) {
    const std::array corners{strip[i - 2].position, strip[i - 1].position, strip[i].position, strip[i + 1].position};
    const auto bounds = boundsOf(corners.begin(), corners.end());
    const auto index = reaches.size();
    reaches.push_back({corners, bounds, river});
    visitBuckets(bounds, [&](const auto& bucket) { buckets[bucket].push_back(index); });
  }
}

std::vector<std::size_t> RiverGeometry::nearby(sf::FloatRect bounds) const {
  std::vector<std::size_t> nearby;
  visitBuckets(bounds, [&](const auto& bucket) {
    const auto found = buckets.find(bucket);
    if (found != buckets.end()) nearby.insert(nearby.end(), found->second.begin(), found->second.end());
  });
  std::sort(nearby.begin(), nearby.end());
  nearby.erase(std::unique(nearby.begin(), nearby.end()), nearby.end());
  nearby.erase(std::remove_if(nearby.begin(), nearby.end(), [&](auto i) {
    return !bounds.findIntersection(reaches[i].bounds);
  }), nearby.end());
  return nearby;
}

std::vector<LocalSegment> RiverGeometry::centerlines(sf::FloatRect bounds) const {
  std::vector<LocalSegment> lines;
  for (const auto index : nearby(bounds)) {
    const auto& c = reaches[index].corners;
    lines.emplace_back((c[0] + c[1]) / 2.f, (c[2] + c[3]) / 2.f);
  }
  return lines;
}

std::vector<RiverGeometry::WaterRun> RiverGeometry::wetRuns(
    const RoadCenterline& road, const std::vector<float>& distances) const {
  std::vector<WaterRun> wet;
  if (nearby(boundsOf(road.begin(), road.end())).empty()) return wet;
  for (std::size_t i = 1; i < road.size(); ++i) {
    const auto a = road[i - 1];
    const auto b = road[i];
    const auto delta = b - a;
    const float length = delta.length();
    if (length < epsilon) continue;
    const std::array points{a, b};
    for (const auto j : nearby(boundsOf(points.begin(), points.end()))) {
      const auto& reach = reaches[j];
      const auto& corners = reach.corners;
      const float width = std::max((corners[1] - corners[0]).length(), (corners[3] - corners[2]).length());
      for (const auto& triangle : triangles(corners)) {
        const auto hit = clipSegment(a, b, triangle);
        if (!hit || hit->second - hit->first < epsilon) continue;
        const auto endpoint = [&](float t) {
          return BankHit{distances[i - 1] + length * t, j, bankAt(a + delta * t, corners)};
        };
        wet.push_back({endpoint(hit->first), endpoint(hit->second), width});
      }
    }
  }

  std::sort(wet.begin(), wet.end(), [](const auto& a, const auto& b) { return a.first.distance < b.first.distance; });
  std::vector<WaterRun> merged;
  for (const auto& run : wet) {
    if (merged.empty() || run.first.distance > merged.back().last.distance + 0.025f) {
      merged.push_back(run);
      continue;
    }
    auto& current = merged.back();
    if (std::abs(current.first.distance - run.first.distance) < epsilon && current.first.bank < 0 &&
        run.first.bank >= 0) current.first = run.first;
    if (run.last.distance > current.last.distance ||
        (std::abs(run.last.distance - current.last.distance) < epsilon && current.last.bank < 0)) {
      current.last = run.last;
    }
    current.width = std::max(current.width, run.width);
  }

  return merged;
}

namespace {
std::vector<float> pathDistances(const RoadCenterline& road) {
  std::vector<float> distances(road.size());
  for (std::size_t i = 1; i < road.size(); ++i) {
    distances[i] = distances[i - 1] + (road[i] - road[i - 1]).length();
  }
  return distances;
}

Point pointAlong(const RoadCenterline& road, const std::vector<float>& distances, float distance) {
  const auto end = std::upper_bound(distances.begin(), distances.end(), distance);
  if (end == distances.end()) return road.back();
  const auto i = static_cast<std::size_t>(end - distances.begin());
  return road[i - 1] + (road[i] - road[i - 1]) * ((distance - distances[i - 1]) / (distances[i] - distances[i - 1]));
}
}

std::vector<BridgeSpan> RiverGeometry::crossings(const RoadCenterline& road, float halfWidth) const {
  if (road.size() < 2) return {};
  const auto distances = pathDistances(road);
  const auto merged = wetRuns(road, distances);
  const auto at = [&](float distance) { return pointAlong(road, distances, distance); };
  const auto dryAbutment = [&](float bank, float sign) -> std::optional<float> {
    const float limit = 0.7f + halfWidth * 1.8f;
    for (float inset = 0.42f; inset <= limit; inset += 0.22f) {
      const auto distance = std::clamp(bank + sign * inset, 0.f, distances.back());
      const auto point = at(distance);
      const auto heading = at(std::min(distances.back(), distance + 0.18f)) -
                           at(std::max(0.f, distance - 0.18f));
      if (heading.lengthSquared() < epsilon) continue;
      const auto side = Point(-heading.y, heading.x).normalized() * halfWidth;
      if (!contains(point) && !contains(point + side) && !contains(point - side)) return distance;
    }
    return std::nullopt;
  };
  std::vector<BridgeSpan> bridges;
  for (const auto& run : merged) {
    const auto [start, river, bank] = run.first;
    const auto [end, otherRiver, otherBank] = run.last;
    if (start < 0.12f || end > distances.back() - 0.12f ||
        bank < 0 || otherBank < 0 || bank == otherBank || reaches[river].river != reaches[otherRiver].river ||
        end - start < 0.24f || end - start > run.width * 2.3f) continue;
    const auto from = dryAbutment(start, -1.f);
    const auto to = dryAbutment(end, 1.f);
    if (!from || !to) continue;
    BridgeSpan span{{at(*from)}, at((start + end) / 2.f), *to - *from};
    for (std::size_t i = 1; i < distances.size() && distances[i] < *to; ++i) {
      if (distances[i] > *from + epsilon) span.path.push_back(road[i]);
    }
    span.path.push_back(at(*to));
    bridges.push_back(std::move(span));
  }
  return bridges;
}

bool RiverGeometry::drySegment(Point a, Point b) const {
  const std::array points{a, b};
  for (const auto i : nearby(boundsOf(points.begin(), points.end()))) {
    for (const auto& triangle : triangles(reaches[i].corners)) {
      if (const auto hit = clipSegment(a, b, triangle); hit && hit->second - hit->first > epsilon) return false;
    }
  }
  return true;
}

std::optional<RoadCenterline> RiverGeometry::stayOnBank(const RoadCenterline& road, float halfWidth) const {
  if (road.size() < 2) return std::nullopt;
  const auto distances = pathDistances(road);
  RoadCenterline result;
  std::size_t past = 0;
  float used = 0.f;
  for (const auto& run : wetRuns(road, distances)) {
    const auto start = run.first.distance;
    const auto first = run.first.section;
    const auto bank = run.first.bank;
    const auto [end, last, lastBank] = run.last;
    if (bank < 0 || bank != lastBank || reaches[first].river != reaches[last].river ||
        start < 0.6f || end > distances.back() - 0.6f) continue;
    const float from = std::max(used, start - halfWidth - 0.82f);
    const float to = std::min(distances.back(), end + halfWidth + 0.82f);
    if (to <= from + epsilon) continue;
    RoadCenterline detour{pointAlong(road, distances, from)};
    const bool forward = first <= last;
    const auto bankFraction = [bank](Point point, const auto& corners) {
      const auto channel = corners[bank + 2] - corners[bank];
      return channel.lengthSquared() > epsilon
          ? std::clamp((point - corners[bank]).dot(channel) / channel.lengthSquared(), 0.f, 1.f) : 0.f;
    };
    const auto putBankPoint = [&](const auto& corners, float t) {
      const auto a = corners[bank] + (corners[bank + 2] - corners[bank]) * t;
      const auto b = corners[1 - bank] + (corners[3 - bank] - corners[1 - bank]) * t;
      const auto outward = a - b;
      if (outward.lengthSquared() < epsilon) return;
      const auto point = a + outward.normalized() * (halfWidth + 0.30f);
      if ((point - detour.back()).lengthSquared() > epsilon) detour.push_back(point);
    };
    const auto& startCorners = reaches[first].corners;
    const auto& endCorners = reaches[last].corners;
    putBankPoint(startCorners, bankFraction(pointAlong(road, distances, start), startCorners));
    for (auto i = first; i != last; i = forward ? i + 1 : i - 1) {
      putBankPoint(reaches[i].corners, forward ? 1.f : 0.f);
    }
    putBankPoint(endCorners, bankFraction(pointAlong(road, distances, end), endCorners));
    detour.push_back(pointAlong(road, distances, to));
    const auto length = pathDistances(detour).back();
    if (length > (to - from) * 2.4f + 2.f) continue;
    bool dry = true;
    for (std::size_t i = 1; i < detour.size() && dry; ++i) dry = drySegment(detour[i - 1], detour[i]);
    if (!dry) continue;
    while (past < road.size() && distances[past] < from - epsilon) result.push_back(road[past++]);
    result.insert(result.end(), detour.begin(), detour.end());
    while (past < road.size() && distances[past] <= to + epsilon) ++past;
    used = to;
  }
  if (result.empty()) return std::nullopt;
  result.insert(result.end(), road.begin() + past, road.end());
  return result;
}

void RiverGeometry::clipRoads(std::vector<sf::Vertex>& roads) const {
  if (reaches.empty()) return;
  std::vector<sf::Vertex> dry;
  dry.reserve(roads.size());
  for (std::size_t i = 0; i + 2 < roads.size(); i += 3) {
    const std::array points{roads[i].position, roads[i + 1].position, roads[i + 2].position};
    const auto near = nearby(boundsOf(points.begin(), points.end()));
    if (near.empty()) {
      dry.insert(dry.end(), roads.begin() + i, roads.begin() + i + 3);
      continue;
    }
    std::vector<Polygon> pieces{{roads[i], roads[i + 1], roads[i + 2]}};
    for (const auto j : near) {
      for (const auto& water : triangles(reaches[j].corners)) {
        std::vector<Polygon> next;
        for (const auto& polygon : pieces) subtractTriangle(polygon, water, next);
        pieces = std::move(next);
      }
      if (pieces.empty()) break;
    }
    for (const auto& polygon : pieces) {
      for (std::size_t j = 1; j + 1 < polygon.size(); ++j) {
        dry.insert(dry.end(), {polygon.front(), polygon[j], polygon[j + 1]});
      }
    }
  }
  roads.swap(dry);
}

bool RiverGeometry::contains(Point point) const {
  const Point margin{epsilon, epsilon};
  for (const auto i : nearby({point - margin, margin * 2.f})) {
    for (const auto& triangle : triangles(reaches[i].corners)) {
      if (clipSegment(point, point, triangle)) return true;
    }
  }
  return false;
}
