#include "mapgen/TownWalls.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace {
using Point = sf::Vector2f;
using PointKey = std::pair<float, float>;

PointKey key(Point point) { return {point.x, point.y}; }

Point perpendicular(Point point) { return {-point.y, point.x}; }

struct Opening {
  float from;
  float to;
  std::optional<float> gate;
};

std::optional<Opening> clearanceOnWall(Point start, Point delta, const RoadClearance& road) {
  const auto along = road.segment.second - road.segment.first;
  const auto alongLength = along.length();
  if (alongLength <= 0.001f) return std::nullopt;
  const auto direction = along / alongLength;
  const auto across = perpendicular(direction);
  const auto offset = start - road.segment.first;
  float first = 0.f;
  float last = 1.f;
  const auto clip = [&](float origin, float slope, float low, float high) {
    if (std::abs(slope) < 0.0001f) return origin >= low && origin <= high;
    const auto a = (low - origin) / slope;
    const auto b = (high - origin) / slope;
    first = std::max(first, std::min(a, b));
    last = std::min(last, std::max(a, b));
    return first < last;
  };
  const auto side = offset.dot(across);
  const auto sideStep = delta.dot(across);
  if (!clip(offset.dot(direction), delta.dot(direction), -road.radius, alongLength + road.radius) ||
      !clip(side, sideStep, -road.radius, road.radius)) return std::nullopt;
  std::optional<float> crossing;
  if (std::abs(sideStep) > 0.001f) {
    const auto t = -side / sideStep;
    const auto alongRoad = (offset + delta * t).dot(direction);
    if (t >= first && t <= last && alongRoad >= -0.02f && alongRoad <= alongLength + 0.02f) crossing = t;
  }
  return Opening{first, last, crossing};
}

void quad(std::vector<sf::Vertex>& out, const std::array<Point, 4>& points, sf::Color fill) {
  const auto& [a, b, c, d] = points;
  out.insert(out.end(), {{a, fill}, {b, fill}, {c, fill}, {a, fill}, {c, fill}, {d, fill}});
}

std::array<Point, 4> footprint(Point start, Point end, Point side) {
  return {start - side, end - side, end + side, start + side};
}

bool dry(const LocalTownInput& town, const std::array<Point, 4>& shape) {
  return !town.rivers || town.rivers->dryFootprint(shape);
}

void drawWall(std::vector<sf::Vertex>& out, std::vector<LocalSegment>& built, const LocalTownInput& town,
              Point start, Point end, Point forward, float width) {
  const float length = (end - start).dot(forward);
  if (length < 0.22f) return;
  const auto side = perpendicular(forward) * width;
  const auto base = footprint(start, end, side);
  if (!dry(town, base)) {
    if (length > 0.8f) {
      const auto middle = (start + end) / 2.f;
      drawWall(out, built, town, start, middle, forward, width);
      drawWall(out, built, town, middle, end, forward, width);
    }
    return;
  }
  built.emplace_back(start, end);
  quad(out, base, sf::Color(87, 81, 69));
  quad(out, footprint(start, end, side * 0.62f), sf::Color(170, 161, 140));
  if (length < 1.f) return;
  for (float i = 0.50f; i < length - 0.28f; i += 0.98f) {
    quad(out, footprint(start + forward * (i - 0.13f), start + forward * (i + 0.13f), side * 0.91f),
         sf::Color(208, 199, 175));
  }
}

bool drawTower(std::vector<sf::Vertex>& out, const LocalTownInput& town, Point point,
               Point forward, float size) {
  const auto along = forward * size;
  const auto side = perpendicular(along);
  const auto base = footprint(point - along, point + along, side);
  if (!dry(town, base)) return false;
  quad(out, base, sf::Color(95, 87, 73));
  quad(out, footprint(point - along * 0.76f, point + along * 0.76f, side * 0.76f), sf::Color(199, 188, 162));
  quad(out, footprint(point - along * 0.48f, point + along * 0.48f, side * 0.48f), sf::Color(92, 102, 106));
  return true;
}
}

std::vector<std::vector<LocalSegment>> appendTownWalls(LocalDetailMesh& mesh, const LocalTownInput& town,
                                                       const std::vector<RoadClearance>& roads) {
  std::vector<std::vector<LocalSegment>> built(town.cells.size());
  using EdgeKey = std::pair<PointKey, PointKey>;
  struct Owner {
    std::size_t cell;
    bool shared = false;
  };
  std::map<EdgeKey, Owner> edges;
  for (std::size_t i = 0; i < town.cells.size(); ++i) {
    const auto& boundary = town.cells[i].boundary;
    for (std::size_t j = 0; j < boundary.size(); ++j) {
      const auto a = key(boundary[j]);
      const auto b = key(boundary[(j + 1) % boundary.size()]);
      if (a == b) continue;
      const auto [it, inserted] = edges.try_emplace(std::minmax(a, b), Owner{i});
      if (!inserted) it->second.shared = true;
    }
  }

  const float width = town.capital ? 0.34f : 0.27f;
  const float tower = width * 1.65f;
  std::set<PointKey> cornerTowers;
  std::vector<std::size_t> ordinals(town.cells.size());
  for (const auto& [ends, owner] : edges) {
    if (owner.shared) continue;
    const Point a{ends.first.first, ends.first.second};
    const Point b{ends.second.first, ends.second.second};
    const Point delta = b - a;
    const float length = delta.length();
    if (length < 0.22f) continue;
    const auto forward = delta / length;
    std::vector<Opening> cuts;
    const auto addCut = [&](const RoadClearance& road, bool gate) {
      if (const auto overlap = clearanceOnWall(a, delta, road)) {
        auto cut = *overlap;
        if (!gate) cut.gate.reset();
        cuts.push_back(cut);
      }
    };
    for (const auto& road : roads) addCut({road.segment, road.radius + width + 0.21f}, true);
    if (!town.rivers) {
      for (const auto& channel : town.waterways) addCut({channel, 1.35f + width}, false);
    }
    std::sort(cuts.begin(), cuts.end(), [](const auto& x, const auto& y) { return x.from < y.from; });
    std::vector<Opening> openings;
    for (const auto& cut : cuts) {
      if (openings.empty() || openings.back().to < cut.from) {
        openings.push_back(cut);
      } else {
        auto& current = openings.back();
        current.to = std::max(current.to, cut.to);
        if (!current.gate) current.gate = cut.gate;
      }
    }

    auto& walls = built[owner.cell];
    const auto parent = town.cells[owner.cell].parent;
    float previous = 0.f;
    const auto appendWall = [&](float from, float to) {
      const auto start = a + delta * from;
      const auto end = a + delta * to;
      const auto firstPiece = walls.size();
      drawWall(mesh.buildings, walls, town, start, end, forward, width);
      if (walls.size() > firstPiece && (end - start).lengthSquared() > 2.25f) {
        const auto& [left, right] = walls[firstPiece];
        mesh.features.push_back({parent, LocalSite::CityWall, ordinals[owner.cell]++, (left + right) / 2.f, 0.8f, {}});
      }
    };
    for (std::size_t i = 0; i < openings.size(); ++i) {
      const auto& opening = openings[i];
      appendWall(previous, opening.from);
      const auto next = i + 1 == openings.size() ? 1.f : openings[i + 1].from;
      if (opening.gate) {
        bool towers = false;
        if ((opening.from - previous) * length > 2.f * tower) {
          towers |= drawTower(mesh.buildings, town, a + delta * opening.from - forward * tower, forward, tower);
        }
        if ((next - opening.to) * length > 2.f * tower) {
          towers |= drawTower(mesh.buildings, town, a + delta * opening.to + forward * tower, forward, tower);
        }
        if (towers) {
          mesh.features.push_back({parent, LocalSite::CityGate, ordinals[owner.cell]++,
                                   a + delta * *opening.gate, 1.2f, {}});
        }
      }
      previous = opening.to;
    }
    appendWall(previous, 1.f);
    if (length < 3.f) continue;
    for (const auto endpoint : {a, b}) {
      const auto clear = [&](const RoadClearance& road) {
        const auto step = road.segment.second - road.segment.first;
        const auto squared = step.lengthSquared();
        const auto offset = endpoint - road.segment.first;
        const auto t = squared > 0.0001f ? std::clamp(offset.dot(step) / squared, 0.f, 1.f) : 0.f;
        const auto margin = road.radius + tower * 1.42f;
        return (offset - step * t).lengthSquared() >= margin * margin;
      };
      if (!cornerTowers.count(key(endpoint)) && std::all_of(roads.begin(), roads.end(), clear) &&
          drawTower(mesh.buildings, town, endpoint, forward, tower)) cornerTowers.insert(key(endpoint));
    }
  }
  return built;
}
