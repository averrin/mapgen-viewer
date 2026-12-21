#include "mapgen/RiverGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <queue>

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
  const auto river = riverCount++;
  for (std::size_t i = 2; i + 1 < strip.size(); i += 2) {
    riverVertices.insert(riverVertices.end(), {strip[i - 2], strip[i - 1], strip[i],
                                               strip[i - 1], strip[i + 1], strip[i]});
    const std::array corners{strip[i - 2].position, strip[i - 1].position, strip[i].position, strip[i + 1].position};
    const auto bounds = boundsOf(corners.begin(), corners.end());
    const auto index = reaches.size();
    reaches.push_back({corners, bounds, river});
    visitBuckets(bounds, [&](const auto& bucket) { buckets[bucket].push_back(index); });
  }
}

void WaterFootprint::addFace(Point center, const std::vector<Point>& boundary) {
  if (boundary.size() < 3) return;
  const auto bounds = boundsOf(boundary.begin(), boundary.end());
  const auto index = faces.size();
  faces.push_back({boundary, center, bounds});
  visitBuckets(bounds, [&](const auto& bucket) { buckets[bucket].push_back(index); });
}

std::vector<std::size_t> WaterFootprint::nearby(sf::FloatRect bounds) const {
  std::vector<std::size_t> result;
  visitBuckets(bounds, [&](const auto& bucket) {
    const auto found = buckets.find(bucket);
    if (found != buckets.end()) result.insert(result.end(), found->second.begin(), found->second.end());
  });
  std::sort(result.begin(), result.end());
  result.erase(std::unique(result.begin(), result.end()), result.end());
  result.erase(std::remove_if(result.begin(), result.end(), [&](std::size_t i) {
    return !bounds.findIntersection(faces[i].bounds);
  }), result.end());
  return result;
}

bool WaterFootprint::contains(Point point) const {
  return intersects(point, point);
}

bool WaterFootprint::intersects(Point a, Point b) const {
  const std::array points{a, b};
  for (const auto i : nearby(boundsOf(points.begin(), points.end()))) {
    const auto& face = faces[i];
    for (std::size_t j = 0; j < face.boundary.size(); ++j) {
      const auto k = (j + 1) % face.boundary.size();
      const auto hit = clipSegment(a, b, {face.center, face.boundary[j], face.boundary[k]});
      if (hit && hit->second - hit->first > epsilon) return true;
    }
  }
  return false;
}

bool WaterFootprint::covers(Point a, Point b) const {
  const std::array points{a, b};
  std::vector<std::pair<float, float>> intervals;
  for (const auto i : nearby(boundsOf(points.begin(), points.end()))) {
    const auto& face = faces[i];
    for (std::size_t j = 0; j < face.boundary.size(); ++j) {
      const auto k = (j + 1) % face.boundary.size();
      if (auto hit = clipSegment(a, b, {face.center, face.boundary[j], face.boundary[k]})) {
        intervals.push_back(*hit);
      }
    }
  }
  std::sort(intervals.begin(), intervals.end());
  float reached = 0.f;
  const float gap = 0.001f / std::max((b - a).length(), 1.f);
  for (const auto& [first, last] : intervals) {
    if (first > reached + gap) break;
    reached = std::max(last, reached);
    if (reached >= 1.f - gap) return true;
  }
  return false;
}

void WaterFootprint::clip(std::vector<sf::Vertex>& vertices) const {
  std::vector<sf::Vertex> clipped;
  clipped.reserve(vertices.size());
  for (std::size_t i = 0; i + 2 < vertices.size(); i += 3) {
    const std::array points{vertices[i].position, vertices[i + 1].position, vertices[i + 2].position};
    const auto bounds = boundsOf(points.begin(), points.end());
    const auto near = nearby(bounds);
    if (near.empty()) {
      clipped.insert(clipped.end(), vertices.begin() + i, vertices.begin() + i + 3);
      continue;
    }
    std::vector<Polygon> pieces{{vertices[i], vertices[i + 1], vertices[i + 2]}};
    for (const auto faceIndex : near) {
      const auto& face = faces[faceIndex];
      for (std::size_t j = 0; j < face.boundary.size() && !pieces.empty(); ++j) {
        const Triangle water{face.center, face.boundary[j], face.boundary[(j + 1) % face.boundary.size()]};
        if (!bounds.findIntersection(boundsOf(water.begin(), water.end()))) continue;
        std::vector<Polygon> next;
        for (const auto& piece : pieces) subtractTriangle(piece, water, next);
        pieces = std::move(next);
      }
      if (pieces.empty()) break;
    }
    for (const auto& piece : pieces) {
      for (std::size_t j = 1; j + 1 < piece.size(); ++j) {
        clipped.insert(clipped.end(), {piece.front(), piece[j], piece[j + 1]});
      }
    }
  }
  vertices.swap(clipped);
}

void RiverGeometry::setWaterFootprint(std::shared_ptr<const WaterFootprint> footprint) {
  lakesAndSea = std::move(footprint);
}

std::vector<sf::Vertex> RiverGeometry::drawableVertices() const {
  auto visible = riverVertices;
  if (lakesAndSea) lakesAndSea->clip(visible);
  return visible;
}

void RiverGeometry::sampleFordTerrain(const float* heights, sf::Vector2i size, std::size_t stride) {
  if (!heights || size.x < 1 || size.y < 1) return;
  const auto elevation = [&](Point point) {
    const auto x = std::clamp(static_cast<int>(std::lround(point.x)), 0, size.x - 1);
    const auto y = std::clamp(static_cast<int>(std::lround(point.y)), 0, size.y - 1);
    return heights[y * stride + x];
  };
  for (auto& reach : reaches) {
    const auto& c = reach.corners;
    const auto a = (c[0] + c[2]) / 2.f;
    const auto b = (c[1] + c[3]) / 2.f;
    const auto across = a - b;
    const auto start = (c[0] + c[1]) / 2.f;
    const auto end = (c[2] + c[3]) / 2.f;
    if (across.lengthSquared() < epsilon) continue;
    const auto step = across.normalized() * 3.f;
    reach.gentleBanks = std::abs(elevation(a + step) - elevation(a)) <= 0.07f &&
                        std::abs(elevation(b - step) - elevation(b)) <= 0.07f &&
                        std::abs(elevation(start) - elevation(end)) <= 0.027f * std::max(2.f, (end - start).length());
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

float bridgeConstructionCost(float waterWidth, unsigned traffic) {
  // Price construction in equivalent road distance and amortize it over traffic.
  const float construction = 205.f + waterWidth * (20.f + 3.2f * waterWidth);
  return construction / (1.f + 0.22f * std::log1p(static_cast<float>(traffic) / 10.f));
}

float fordWidthLimit(unsigned traffic) {
  return 2.7f - std::min(static_cast<float>(traffic) / 130.f, 0.85f);
}

float fordTravelCost(float width, unsigned traffic) {
  return 2.2f + width * (1.2f + 0.025f * std::min(traffic, 180u));
}
}

std::optional<RiverCrossing> RiverGeometry::transverseCrossing(Point target, std::size_t section,
    int firstBank, std::size_t parent, float halfWidth) const {
  const auto& c = reaches[section].corners;
  const auto start = (c[0] + c[1]) / 2.f;
  const auto along = (c[2] + c[3]) / 2.f - start;
  if (along.lengthSquared() < epsilon) return std::nullopt;
  const auto center = start + along * std::clamp((target - start).dot(along) / along.lengthSquared(), 0.02f, 0.98f);
  auto across = Point(-along.y, along.x).normalized();
  if (across.dot(c[firstBank] - c[1 - firstBank]) < 0.f) across = -across;
  const float width = std::max((c[0] - c[1]).length(), (c[2] - c[3]).length());
  const float extent = width * 1.75f + halfWidth + 2.f;
  const RoadCenterline axis{center + across * extent, center - across * extent};
  const std::vector<float> distances{0.f, extent * 2.f};
  const auto side = along.normalized() * halfWidth;
  const auto abutment = [&](float bank, float direction) -> std::optional<Point> {
    for (float inset = 0.42f; inset <= halfWidth * 1.8f + 0.72f; inset += 0.22f) {
      const auto point = pointAlong(axis, distances, std::clamp(bank + direction * inset, 0.f, distances.back()));
      if (!contains(point) && !contains(point + side) && !contains(point - side) &&
          (!lakesAndSea || (!lakesAndSea->contains(point) && !lakesAndSea->contains(point + side) &&
                           !lakesAndSea->contains(point - side)))) return point;
    }
    return std::nullopt;
  };
  for (const auto& run : wetRuns(axis, distances)) {
    if (run.first.distance > extent || run.last.distance < extent || !oppositeBanks(run) ||
        run.first.bank != firstBank || reaches[run.first.section].river != reaches[section].river ||
        run.last.distance - run.first.distance < 0.24f || run.last.distance - run.first.distance > width * 1.8f) continue;
    const auto a = abutment(run.first.distance, -1.f);
    const auto b = abutment(run.last.distance, 1.f);
    if (!a || !b || (lakesAndSea && (lakesAndSea->intersects(*a, *b) ||
                    lakesAndSea->intersects(*a + side, *b + side) ||
                    lakesAndSea->intersects(*a - side, *b - side)))) continue;
    return RiverCrossing{{{*a, *b}, center, (*a - *b).length()}, parent, halfWidth,
                        {run.first.section, run.last.section}, firstBank, run.last.distance - run.first.distance};
  }
  return std::nullopt;
}

bool RiverGeometry::oppositeBanks(const WaterRun& run) const {
  return run.first.bank >= 0 && run.last.bank >= 0 && run.first.bank != run.last.bank &&
         reaches[run.first.section].river == reaches[run.last.section].river;
}

std::vector<BridgeSpan> RiverGeometry::crossings(const RoadCenterline& road, float halfWidth) const {
  if (road.size() < 2) return {};
  const auto distances = pathDistances(road);
  std::vector<BridgeSpan> bridges;
  for (const auto& run : wetRuns(road, distances)) {
    if (!oppositeBanks(run)) continue;
    const auto center = pointAlong(road, distances, (run.first.distance + run.last.distance) / 2.f);
    const auto low = std::min(run.first.section, run.last.section);
    const auto high = std::max(run.first.section, run.last.section);
    auto section = low;
    float nearest = std::numeric_limits<float>::max();
    for (auto i = low; i <= high; ++i) {
      const auto& c = reaches[i].corners;
      const auto distance = distanceSquared(center, (c[0] + c[1]) / 2.f, (c[2] + c[3]) / 2.f);
      if (distance < nearest) {
        nearest = distance;
        section = i;
      }
    }
    if (auto bridge = transverseCrossing(center, section, run.first.bank, 0, halfWidth)) {
      bridges.push_back(std::move(bridge->span));
    }
  }
  return bridges;
}

bool RiverGeometry::drySegment(Point a, Point b) const {
  if (lakesAndSea && lakesAndSea->intersects(a, b)) return false;
  const std::array points{a, b};
  for (const auto i : nearby(boundsOf(points.begin(), points.end()))) {
    for (const auto& triangle : triangles(reaches[i].corners)) {
      if (const auto hit = clipSegment(a, b, triangle); hit && hit->second - hit->first > epsilon) return false;
    }
  }
  return true;
}

bool RiverGeometry::dryPath(const RoadCenterline& path) const {
  for (std::size_t i = 1; i < path.size(); ++i) {
    if (!drySegment(path[i - 1], path[i])) return false;
  }
  return true;
}

RoadCenterline RiverGeometry::dryDetour(Point start, Point end, float budget) const {
  if ((end - start).length() > budget) return {};
  if (drySegment(start, end)) return {start, end};
  constexpr float step = 1.25f;
  constexpr std::array<sf::Vector2i, 8> directions{{{1, 0}, {-1, 0}, {0, 1}, {0, -1},
                                                    {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};
  const auto delta = (end - start) / step;
  const auto margin = std::clamp(static_cast<int>((budget - (end - start).length()) / (2.f * step)), 3, 12);
  const sf::Vector2i low{static_cast<int>(std::floor(std::min(0.f, delta.x))) - margin,
                         static_cast<int>(std::floor(std::min(0.f, delta.y))) - margin};
  const sf::Vector2i high{static_cast<int>(std::ceil(std::max(0.f, delta.x))) + margin,
                          static_cast<int>(std::ceil(std::max(0.f, delta.y))) + margin};
  const auto width = high.x - low.x + 1;
  const auto size = static_cast<std::size_t>(width) * (high.y - low.y + 1);
  const auto index = [&](sf::Vector2i point) { return static_cast<std::size_t>((point.y - low.y) * width + point.x - low.x); };
  const auto point = [width, low](std::size_t i) {
    return low + sf::Vector2i(static_cast<int>(i % width), static_cast<int>(i / width));
  };

  const auto origin = index({});
  std::vector<std::size_t> previous(size, size);
  std::vector<float> traveled(size, std::numeric_limits<float>::max());
  using Step = std::pair<float, std::size_t>;
  std::priority_queue<Step, std::vector<Step>, std::greater<Step>> open;
  traveled[origin] = 0.f;
  open.emplace((end - start).length(), origin);
  for (unsigned visited = 0; !open.empty() && visited < 500;) {
    const auto [estimated, i] = open.top();
    open.pop();
    const auto here = point(i);
    const auto position = start + Point(here) * step;
    const auto remaining = (end - position).length();
    if (estimated > traveled[i] + remaining + epsilon) continue;
    ++visited;
    if (remaining <= step * 2.5f && drySegment(position, end)) {
      RoadCenterline path{end};
      for (auto current = i; current != origin; current = previous[current]) {
        path.push_back(start + Point(point(current)) * step);
      }
      path.push_back(start);
      std::reverse(path.begin(), path.end());
      RoadCenterline simplified{start};
      for (std::size_t from = 0; from + 1 < path.size();) {
        auto to = path.size() - 1;
        while (to > from + 1 && !drySegment(path[from], path[to])) --to;
        simplified.push_back(path[to]);
        from = to;
      }
      return simplified;
    }
    for (const auto direction : directions) {
      const auto next = here + direction;
      if (next.x < low.x || next.x > high.x || next.y < low.y || next.y > high.y) continue;
      const auto j = index(next);
      const auto nextPosition = start + Point(next) * step;
      const auto distance = traveled[i] + Point(direction).length() * step;
      const auto estimate = distance + (end - nextPosition).length();
      if (distance + epsilon >= traveled[j] || estimate > budget || !drySegment(position, nextPosition)) continue;
      traveled[j] = distance;
      previous[j] = i;
      open.emplace(estimate, j);
    }
  }
  return {};
}

bool RiverGeometry::dryFootprint(const std::array<Point, 4>& corners) const {
  for (std::size_t i = 0; i < corners.size(); ++i) {
    if (!drySegment(corners[i], corners[(i + 1) % corners.size()])) return false;
  }
  const auto middle = (corners[0] + corners[1] + corners[2] + corners[3]) / 4.f;
  return !contains(middle) && (!lakesAndSea || !lakesAndSea->contains(middle));
}

namespace {
void joinPath(RoadCenterline& path, Point point) {
  if (path.empty() || (path.back() - point).lengthSquared() > epsilon) path.push_back(point);
}
}

RoadCenterline RiverGeometry::bankPath(Point start, std::size_t first, Point end, std::size_t last,
                                        int bank, float clearance) const {
  RoadCenterline path{start};
  const bool forward = first <= last;
  const auto fraction = [bank](Point point, const auto& c) {
    const auto along = c[bank + 2] - c[bank];
    return along.lengthSquared() > epsilon
        ? std::clamp((point - c[bank]).dot(along) / along.lengthSquared(), 0.f, 1.f) : 0.f;
  };
  const auto append = [&](const auto& c, float t) {
    const auto a = c[bank] + (c[bank + 2] - c[bank]) * t;
    const auto b = c[1 - bank] + (c[3 - bank] - c[1 - bank]) * t;
    if ((a - b).lengthSquared() > epsilon) joinPath(path, a + (a - b).normalized() * clearance);
  };
  append(reaches[first].corners, fraction(start, reaches[first].corners));
  for (auto i = first; i != last; i = forward ? i + 1 : i - 1) {
    append(reaches[i].corners, forward ? 1.f : 0.f);
  }
  append(reaches[last].corners, fraction(end, reaches[last].corners));
  joinPath(path, end);
  return path;
}

std::optional<RoadCenterline> RiverGeometry::followBank(const RoadCenterline& road, float halfWidth) const {
  if (road.size() < 4) return std::nullopt;
  const float search = halfWidth + 3.2f;
  const Point margin{search, search};
  auto area = boundsOf(road.begin(), road.end());
  area.position -= margin;
  area.size += margin * 2.f;
  if (nearby(area).empty()) return std::nullopt;

  std::vector<std::optional<BankHit>> sides(road.size());
  for (std::size_t i = 1; i + 1 < road.size(); ++i) {
    const auto heading = road[i + 1] - road[i - 1];
    if (heading.lengthSquared() < epsilon) continue;
    float best = search * search;
    for (const auto j : nearby({road[i] - margin, margin * 2.f})) {
      const auto& c = reaches[j].corners;
      const auto along = (c[2] + c[3]) - (c[0] + c[1]);
      if (along.lengthSquared() < epsilon || std::abs(along.normalized().dot(heading.normalized())) < 0.85f) continue;
      for (int side : {0, 1}) {
        const auto across = c[side] + c[side + 2] - c[1 - side] - c[3 - side];
        if ((road[i] - (c[side] + c[side + 2]) / 2.f).dot(across) < 0.f) continue;
        const float distance = distanceSquared(road[i], c[side], c[side + 2]);
        if (distance >= best) continue;
        best = distance;
        sides[i] = BankHit{0.f, j, side};
      }
    }
  }
  for (std::size_t first = 1; first + 2 < road.size(); ++first) {
    if (!sides[first]) continue;
    const auto& entry = *sides[first];
    auto last = first;
    while (sides[last + 1] && sides[last + 1]->bank == entry.bank &&
           reaches[sides[last + 1]->section].river == reaches[entry.section].river) ++last;
    if (last == first) continue;
    auto path = bankPath(road[first - 1], entry.section, road[last + 1], sides[last]->section,
                         entry.bank, halfWidth + 0.70f);
    if (!dryPath(path) || pathDistances(path).back() >
        (road[last + 1] - road[first - 1]).length() * 1.65f + 2.f) continue;
    path.insert(path.begin(), road.begin(), road.begin() + first - 1);
    path.insert(path.end(), road.begin() + last + 2, road.end());
    return path;
  }
  return std::nullopt;
}

std::optional<RoadCenterline> RiverGeometry::stayOnBank(const RoadCenterline& road, float halfWidth) const {
  if (road.size() < 2) return std::nullopt;
  const auto distances = pathDistances(road);
  RoadCenterline result;
  std::size_t past = 0;
  float used = 0.f;
  auto runs = wetRuns(road, distances);
  for (std::size_t i = 1; i < runs.size();) {
    auto& previous = runs[i - 1];
    const auto& next = runs[i];
    if (oppositeBanks(previous) && oppositeBanks(next) &&
        reaches[previous.first.section].river == reaches[next.first.section].river &&
        previous.first.bank == next.last.bank &&
        next.first.distance - previous.last.distance < 12.f) {
      previous.last = next.last;
      runs.erase(runs.begin() + i);
    } else {
      ++i;
    }
  }
  for (const auto& run : runs) {
    const auto start = run.first.distance;
    const auto first = run.first.section;
    const auto bank = run.first.bank;
    const auto [end, last, lastBank] = run.last;
    if (bank < 0 || bank != lastBank || reaches[first].river != reaches[last].river ||
        start < 0.6f || end > distances.back() - 0.6f) continue;
    const float from = std::max(used, start - halfWidth - 0.82f);
    const float to = std::min(distances.back(), end + halfWidth + 0.82f);
    if (to <= from + epsilon) continue;
    auto detour = bankPath(pointAlong(road, distances, from), first,
                           pointAlong(road, distances, to), last, bank, halfWidth + 0.30f);
    const auto length = pathDistances(detour).back();
    if (length > (to - from) * 2.4f + 2.f) continue;
    if (!dryPath(detour)) continue;
    while (past < road.size() && distances[past] < from - epsilon) result.push_back(road[past++]);
    result.insert(result.end(), detour.begin(), detour.end());
    while (past < road.size() && distances[past] <= to + epsilon) ++past;
    used = to;
  }
  if (result.empty()) return std::nullopt;
  result.insert(result.end(), road.begin() + past, road.end());
  return result;
}

RiverRoadPlan RiverGeometry::planRoads(const std::vector<RiverRoad>& roads,
                                       const std::vector<RiverCrossing>& existing) const {
  struct Crossing {
    std::size_t road;
    WaterRun run;
    float before, after;
  };
  struct Diversion {
    float from, to;
    RoadCenterline path;
  };
  RiverRoadPlan plan{std::vector<std::optional<RoadCenterline>>(roads.size()), {}};
  std::vector<Crossing> crossings;
  std::vector<std::vector<float>> distances(roads.size());
  std::vector<std::vector<Diversion>> diversions(roads.size());
  std::vector<bool> blocked(roads.size());
  std::vector<std::array<std::size_t, 2>> riverEnds(riverCount);
  for (std::size_t i = 0; i < reaches.size(); ++i) {
    auto& ends = riverEnds[reaches[i].river];
    if (i == 0 || reaches[i - 1].river != reaches[i].river) ends.front() = i;
    ends.back() = i;
  }
  const auto pathFor = [&](std::size_t i) -> const RoadCenterline& {
    return plan.paths[i] ? *plan.paths[i] : roads[i].path;
  };
  for (std::size_t i = 0; i < roads.size(); ++i) {
    const auto width = roads[i].halfWidth;
    if (roads[i].path.size() < 2) continue;
    plan.paths[i] = stayOnBank(roads[i].path, width);
    if (auto parallel = followBank(pathFor(i), width)) plan.paths[i] = std::move(parallel);
    auto clean = pathFor(i);
    if (eraseRoadLoops(clean)) plan.paths[i] = std::move(clean);
    const auto& path = pathFor(i);
    distances[i] = pathDistances(path);
    const auto runs = wetRuns(path, distances[i]);
    for (std::size_t j = 0; j < runs.size(); ++j) {
      const auto& run = runs[j];
      const float before = j == 0 ? 0.f : (runs[j - 1].last.distance + run.first.distance) / 2.f;
      const float after = j + 1 == runs.size() ? distances[i].back() :
                          (run.last.distance + runs[j + 1].first.distance) / 2.f;
      crossings.push_back({i, run, before, after});
    }
  }
  std::sort(crossings.begin(), crossings.end(), [&](const auto& a, const auto& b) {
    const auto order = [&](const Crossing& crossing) {
      const auto& road = roads[crossing.road];
      const auto point = pointAlong(pathFor(crossing.road), distances[crossing.road], crossing.run.first.distance);
      return std::make_tuple(-static_cast<double>(road.traffic),
                             crossing.run.last.distance - crossing.run.first.distance, point.x, point.y,
                             road.parent, crossing.road);
    };
    return order(a) < order(b);
  });

  for (auto& crossing : crossings) {
    const auto i = crossing.road;
    if (blocked[i]) continue;
    const auto& road = roads[i];
    const auto& run = crossing.run;
    const auto& path = pathFor(i);
    const auto& measures = distances[i];
    const auto start = pointAlong(path, measures, run.first.distance);
    const auto finish = pointAlong(path, measures, run.last.distance);
    auto& edits = diversions[i];
    const auto from = std::max(crossing.before, run.first.distance - road.halfWidth - 2.45f);
    const auto to = std::min(crossing.after, run.last.distance + road.halfWidth + 2.45f);
    const auto approachStart = pointAlong(path, measures, from);
    const auto approachEnd = pointAlong(path, measures, to);
    const auto target = (start + finish) / 2.f;
    const bool across = oppositeBanks(run);
    if (!across) {
      auto bypass = dryDetour(approachStart, approachEnd, std::min(45.f, to - from + 22.f));
      if (!bypass.empty()) {
        edits.push_back({from, to, std::move(bypass)});
        continue;
      }
    }

    const float construction = bridgeConstructionCost(run.width, road.traffic);
    const float reuseRadius = std::clamp(construction * 0.65f, 120.f, 230.f);
    const float travelLimit = to - from + std::clamp(construction * 1.4f, 160.f, 470.f);
    float lowestCost = std::numeric_limits<float>::max();
    RoadCenterline replacement;
    RiverCrossing* shared = nullptr;
    std::optional<RiverCrossing> newCrossing;
    const auto consider = [&](const RiverCrossing& bridge, RiverCrossing* owned, float constructionCost, bool search) {
      const auto river = reaches[bridge.sections[0]].river;
      const bool sameRiver = reaches[run.first.section].river == river && reaches[run.last.section].river == river;
      if ((!search && !sameRiver) || (target - bridge.span.center).lengthSquared() > reuseRadius * reuseRadius) return;
      if (bridge.kind == CrossingKind::Ford && bridge.waterWidth > fordWidthLimit(road.traffic)) return;
      const float delay = bridge.kind == CrossingKind::Ford ? fordTravelCost(bridge.waterWidth, road.traffic) : 0.f;
      const float crossingCost = bridge.span.length + constructionCost + delay;
      const float previousCost = lowestCost;
      const auto& span = bridge.span.path;
      const std::array ends{span.front(), span.back()};
      const auto approach = [&](Point a, const BankHit& side, int entrance, float budget) {
        const auto b = ends[entrance];
        if (drySegment(a, b)) return RoadCenterline{a, b};
        if (side.bank >= 0 && reaches[side.section].river == river) {
          auto path = bankPath(a, side.section, b, bridge.sections[entrance], side.bank,
                               std::max(1.9f, road.halfWidth + 0.65f));
          if (dryPath(path)) return path;
        }
        return search ? dryDetour(a, b, std::min(budget, 100.f)) : RoadCenterline{};
      };
      for (int entrance : {0, 1}) {
        if (sameRiver && across && entrance != (run.first.bank == bridge.firstBank ? 0 : 1)) continue;
        const auto minHead = (approachStart - ends[entrance]).length();
        const auto minTail = (approachEnd - ends[1 - entrance]).length();
        const auto approachBudget = std::min(lowestCost - crossingCost, travelLimit - bridge.span.length);
        if (minHead + minTail >= approachBudget) continue;
        auto head = approach(approachStart, run.first, entrance, approachBudget - minTail);
        if (head.empty()) continue;
        const auto headLength = pathDistances(head).back();
        if (headLength + minTail >= approachBudget) continue;
        auto tail = approach(approachEnd, run.last, 1 - entrance, approachBudget - headLength);
        if (tail.empty()) continue;
        const auto tailLength = pathDistances(tail).back();
        const auto cost = headLength + crossingCost + tailLength;
        if (cost >= lowestCost || headLength + bridge.span.length + tailLength > travelLimit) continue;
        lowestCost = cost;
        replacement = std::move(head);
        if (entrance == 0) {
          for (auto point : span) joinPath(replacement, point);
        } else {
          for (auto point = span.rbegin(); point != span.rend(); ++point) joinPath(replacement, *point);
        }
        for (auto point = tail.rbegin(); point != tail.rend(); ++point) joinPath(replacement, *point);
        shared = owned;
      }
      if (lowestCost < previousCost && constructionCost == 0.f) newCrossing.reset();
    };
    const auto reuse = [&](bool search) {
      for (const auto& bridge : existing) consider(bridge, nullptr, 0.f, search);
      for (auto& bridge : plan.crossings) consider(bridge, &bridge, 0.f, search);
    };
    reuse(false);

    if (run.width <= fordWidthLimit(road.traffic) + 0.55f) {
      constexpr Point margin{7.f, 7.f};
      const auto river = reaches[run.first.section].river;
      for (const auto section : nearby({target - margin, margin * 2.f})) {
        if (!reaches[section].gentleBanks || (across && reaches[section].river != river)) continue;
        const auto& c = reaches[section].corners;
        const auto a = (c[0] + c[1]) / 2.f;
        const auto b = (c[2] + c[3]) / 2.f;
        if (distanceSquared(target, a, b) > margin.x * margin.x) continue;
        const int bank = run.first.bank >= 0 && reaches[section].river == river ? run.first.bank : 0;
        auto ford = transverseCrossing(target, section, bank, road.parent, road.halfWidth + 0.13f);
        if (!ford || !reaches[ford->sections[0]].gentleBanks || !reaches[ford->sections[1]].gentleBanks ||
            ford->waterWidth > fordWidthLimit(road.traffic)) continue;
        ford->kind = CrossingKind::Ford;
        const auto before = lowestCost;
        // Even a natural ford needs accessible tracks down to both banks.
        consider(*ford, nullptr, 13.f, false);
        if (lowestCost < before) newCrossing = std::move(*ford);
      }
    }

    if (across) {
      // A river end can be cheaper than either crossing. Evaluate both banks of the same cap.
      const auto& ends = riverEnds[reaches[run.first.section].river];
      for (int end : {0, 1}) {
        const auto section = ends[end];
        const auto& corners = reaches[section].corners;
        const auto bank = run.first.bank;
        const auto a = corners[2 * end + bank];
        const auto b = corners[2 * end + 1 - bank];
        const auto c = corners[2 * (1 - end) + bank];
        const auto d = corners[2 * (1 - end) + 1 - bank];
        const auto cap = (a + b) / 2.f;
        const auto outward = cap - (c + d) / 2.f;
        const auto acrossCap = (a - b).lengthSquared() > epsilon ? a - b : c - d;
        const float budget = std::min(lowestCost, to - from + 19.f);
        if ((cap - target).lengthSquared() > 11.f * 11.f ||
            (cap - approachStart).length() + (cap - approachEnd).length() >= budget ||
            outward.lengthSquared() <= epsilon || acrossCap.lengthSquared() <= epsilon) continue;

        const auto extension = outward.normalized() * (road.halfWidth + 0.8f);
        const auto clearance = road.halfWidth + 0.65f;
        const auto shoulder = acrossCap.normalized() * clearance;
        const auto first = a + extension + shoulder;
        const auto last = b + extension - shoulder;
        if (!drySegment(first, last)) continue;
        const auto join = [&](Point start, const BankHit& side, Point target, float available) {
          if (drySegment(start, target)) return RoadCenterline{start, target};
          auto path = bankPath(start, side.section, target, section, side.bank, clearance);
          if (dryPath(path)) return path;
          return dryDetour(start, target, available);
        };
        const auto capWidth = (last - first).length();
        auto head = join(approachStart, run.first, first, budget - capWidth - (approachEnd - last).length());
        if (head.empty()) continue;
        const auto headLength = pathDistances(head).back();
        if (headLength + capWidth + (approachEnd - last).length() >= budget) continue;
        auto tail = join(approachEnd, run.last, last, budget - capWidth - headLength);
        if (tail.empty()) continue;
        const auto cost = headLength + capWidth + pathDistances(tail).back();
        if (cost >= budget) continue;
        lowestCost = cost;
        replacement = std::move(head);
        for (auto point = tail.rbegin(); point != tail.rend(); ++point) joinPath(replacement, *point);
        shared = nullptr;
        newCrossing.reset();
      }
    }

    const auto build = [&](std::size_t section, bool search) {
      const auto river = reaches[section].river;
      const int bank = run.first.bank >= 0 && river == reaches[run.first.section].river ? run.first.bank : 0;
      auto bridge = transverseCrossing(target, section, bank, road.parent, road.halfWidth + 0.13f);
      if (!bridge) return;
      const auto before = lowestCost;
      consider(*bridge, nullptr, bridgeConstructionCost(bridge->waterWidth, road.traffic), search);
      if (lowestCost < before) newCrossing = std::move(*bridge);
    };
    const auto cheapestConstruction = bridgeConstructionCost(0.f, road.traffic) +
                                      (approachEnd - approachStart).length();
    if (lowestCost > cheapestConstruction) {
      constexpr Point margin{32.f, 32.f};
      auto candidates = nearby({target - margin, margin * 2.f});
      const auto river = reaches[run.first.section].river;
      if (across) {
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                          [&](auto i) { return reaches[i].river != river; }), candidates.end());
      }
      const auto estimate = [&](std::size_t i) {
        const auto& c = reaches[i].corners;
        const auto a = (c[0] + c[1]) / 2.f;
        const auto b = (c[2] + c[3]) / 2.f;
        const auto width = ((c[0] - c[1]).length() + (c[2] - c[3]).length()) / 2.f;
        return 2.f * std::sqrt(distanceSquared(target, a, b)) + bridgeConstructionCost(width, road.traffic);
      };
      std::vector<std::pair<float, std::size_t>> ranked;
      ranked.reserve(candidates.size());
      for (const auto section : candidates) ranked.emplace_back(estimate(section), section);
      const auto count = std::min<std::size_t>(ranked.size(), 16);
      std::partial_sort(ranked.begin(), ranked.begin() + count, ranked.end());
      ranked.resize(count);

      if (across) {
        const auto low = std::min(run.first.section, run.last.section);
        const auto high = std::max(run.first.section, run.last.section);
        for (auto section = low; section <= high; ++section) build(section, false);
      }
      for (const auto& entry : ranked) build(entry.second, false);
      if (newCrossing || replacement.empty()) reuse(true);
      if (replacement.empty()) {
        for (const auto& entry : ranked) build(entry.second, true);
      }
    }
    if (!replacement.empty()) {
      if (shared) shared->halfWidth = std::max(shared->halfWidth, road.halfWidth + 0.13f);
      if (newCrossing) plan.crossings.push_back(std::move(*newCrossing));
      edits.push_back({from, to, std::move(replacement)});
    } else {
      blocked[i] = true;
    }
  }

  for (std::size_t i = 0; i < roads.size(); ++i) {
    if (blocked[i]) {
      const auto& original = roads[i].path;
      plan.paths[i] = dryDetour(original.front(), original.back(), std::min(70.f, distances[i].back() + 22.f));
      continue;
    }
    auto& edits = diversions[i];
    if (edits.empty()) continue;
    std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.from < b.from; });
    const auto& source = pathFor(i);
    const auto& measures = distances[i];
    RoadCenterline path;
    std::size_t past = 0;
    for (const auto& edit : edits) {
      while (past < source.size() && measures[past] < edit.from) joinPath(path, source[past++]);
      for (auto point : edit.path) joinPath(path, point);
      while (past < source.size() && measures[past] <= edit.to) ++past;
    }
    while (past < source.size()) joinPath(path, source[past++]);
    plan.paths[i] = std::move(path);
  }
  for (auto& result : plan.paths) {
    if (!result || result->size() < 3) continue;
    auto& path = *result;
    eraseRoadLoops(path);
    // Trim short reversals where an approach rejoins the old road on dry ground.
    for (std::size_t i = 1; i + 1 < path.size();) {
      const auto into = path[i] - path[i - 1];
      const auto out = path[i + 1] - path[i];
      if (into.dot(out) < -0.5f * into.length() * out.length() &&
          std::min(into.lengthSquared(), out.lengthSquared()) < 36.f &&
          drySegment(path[i - 1], path[i]) && drySegment(path[i], path[i + 1]) &&
          drySegment(path[i - 1], path[i + 1])) {
        path.erase(path.begin() + i);
        i = std::max<std::size_t>(1, i - 1);
      } else {
        ++i;
      }
    }
  }
  if (!plan.crossings.empty()) {
    const auto used = [&](const RiverCrossing& bridge) {
      const auto& span = bridge.span.path;
      return std::any_of(plan.paths.begin(), plan.paths.end(), [&](const auto& road) {
        return road && std::adjacent_find(road->begin(), road->end(), [&](auto a, auto b) {
          const auto samePoint = [](Point x, Point y) { return (x - y).lengthSquared() <= epsilon; };
          return (samePoint(a, span.front()) && samePoint(b, span.back())) ||
                 (samePoint(a, span.back()) && samePoint(b, span.front()));
        }) != road->end();
      });
    };
    plan.crossings.erase(std::remove_if(plan.crossings.begin(), plan.crossings.end(), [&](const auto& bridge) {
      return !used(bridge);
    }), plan.crossings.end());
  }
  return plan;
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
  if (lakesAndSea && lakesAndSea->contains(point)) return false;
  const Point margin{epsilon, epsilon};
  for (const auto i : nearby({point - margin, margin * 2.f})) {
    for (const auto& triangle : triangles(reaches[i].corners)) {
      if (clipSegment(point, point, triangle)) return true;
    }
  }
  return false;
}

Point RiverGeometry::roadAnchor(Point point, Point toward) const {
  if (!contains(point)) return point;
  const Point margin{3.f, 3.f};
  const auto preference = toward - point;
  auto selected = point;
  float score = std::numeric_limits<float>::max();
  for (const auto index : nearby({point - margin, margin * 2.f})) {
    const auto& c = reaches[index].corners;
    const auto first = (c[0] + c[1]) / 2.f;
    const auto along = (c[2] + c[3]) / 2.f - first;
    if (along.lengthSquared() < epsilon) continue;
    const float t = std::clamp((point - first).dot(along) / along.lengthSquared(), 0.f, 1.f);
    const auto a = c[0] + (c[2] - c[0]) * t;
    const auto b = c[1] + (c[3] - c[1]) * t;
    if ((a - b).lengthSquared() < epsilon) continue;
    const auto side = (a - b).normalized();
    const std::array banks{a, b};
    for (std::size_t bank = 0; bank < banks.size(); ++bank) {
      const auto outward = bank == 0 ? side : -side;
      for (const float inset : {1.42f, 2.8f, 4.5f, 6.5f}) {
        const auto candidate = banks[bank] + outward * inset;
        if (!drySegment(candidate, candidate)) continue;
        const auto offset = candidate - point;
        const float direction = preference.lengthSquared() > epsilon && offset.lengthSquared() > epsilon
            ? offset.normalized().dot(preference.normalized()) : 0.f;
        const float cost = offset.length() - 2.2f * direction;
        if (cost < score) {
          score = cost;
          selected = candidate;
        }
        break;
      }
    }
  }
  return selected;
}
