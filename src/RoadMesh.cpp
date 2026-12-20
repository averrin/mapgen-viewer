#include "mapgen/RoadMesh.hpp"
#include "mapgen/RiverGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {
struct Stroke {
  sf::Color color;
  float radius;
};

struct End {
  sf::Vector2f direction;
  sf::Vector2f tangent;
  sf::Vector2f left;
  sf::Vector2f right;
  float length;
  Stroke stroke;
};

struct Connection {
  std::size_t edge;
  std::size_t end;
};

struct Curve {
  sf::Vector2f a, b, c, d;

  sf::Vector2f position(float t) const {
    const float u = 1.f - t;
    return a * (u*u*u) + b * (3.f*u*u*t) + c * (3.f*u*t*t) + d * (t*t*t);
  }

  sf::Vector2f tangent(float t) const {
    const float u = 1.f - t;
    return (b-a)*(u*u) + (c-b)*(2.f*u*t) + (d-c)*(t*t);
  }
};

sf::Vector2f normal(sf::Vector2f direction) {
  return {-direction.y, direction.x};
}

sf::Vector2f normalized(sf::Vector2f vector, sf::Vector2f fallback) {
  const float length = vector.length();
  return length > 0.0001f ? vector / length : fallback;
}

Curve makeCurve(sf::Vector2f start, sf::Vector2f finish,
                sf::Vector2f out, sf::Vector2f in) {
  const float handle = (finish - start).length() / 3.f;
  return {start, start + out * handle, finish - in * handle, finish};
}

Stroke roadStyle(const RoadEdge& edge, bool land) {
  const auto traffic = edge.traffic;
  const float strength = std::clamp(std::log2(1.f + (std::max(traffic, 1u) - 1) / 6.f) / 6.f,
                                    0.f, 1.f);
  const auto alpha = [strength](float low, float high) {
    return static_cast<std::uint8_t>(std::round(low + (high - low) * strength));
  };
  if (edge.kind == RoadKind::Street) return {sf::Color(96, 65, 36, alpha(40, 211)), 0.25f};
  if (edge.kind == RoadKind::Track) return {sf::Color(142, 113, 72, alpha(40, 211)), 0.15f};
  if (land) return {sf::Color(70, 31, 9, alpha(40, 211)), 0.5f + 0.75f * strength};
  return {sf::Color(105, 92, 207, alpha(60, 184)), 0.65f + 0.25f * strength};
}

Stroke mix(Stroke a, Stroke b, float t) {
  const auto blend = [t](float first, float second) { return first + (second - first) * t; };
  const auto channel = [&](float first, float second) {
    return static_cast<std::uint8_t>(std::round(blend(first, second)));
  };
  return {sf::Color(channel(a.color.r, b.color.r), channel(a.color.g, b.color.g),
                    channel(a.color.b, b.color.b), channel(a.color.a, b.color.a)),
          blend(a.radius, b.radius)};
}

sf::Vector2f junctionCorner(const End& left, const End& right) {
  const auto a = normal(left.direction) * left.stroke.radius;
  const auto b = -normal(right.direction) * right.stroke.radius;
  const float cross = left.direction.cross(right.direction);
  auto corner = (a + b) / 2.f;
  if (std::abs(cross) > 0.001f) {
    corner = a + left.direction * ((b - a).cross(right.direction) / cross);
  }
  // Limit acute miters so they stay inside the neighboring edge geometry.
  const float limit = std::min({3.f * std::max(left.stroke.radius, right.stroke.radius),
                                left.length / 4.f, right.length / 4.f});
  const float length = corner.length();
  return length > limit ? corner * (limit / length) : corner;
}
}

std::size_t RoadGraph::addNode(RoadPointId id, RoadNode node) {
  const auto [entry, added] = index.try_emplace(id, points.size());
  if (added) points.push_back(node);
  return entry->second;
}

std::size_t RoadGraph::addEdge(std::size_t first, std::size_t second, unsigned traffic, RoadKind kind) {
  links.push_back({first, second, traffic, kind});
  return links.size() - 1;
}

float landRoadRadius(const RoadEdge& edge) {
  return roadStyle(edge, true).radius;
}

RoadMesh buildRoadMesh(const std::vector<RoadNode>& nodes, const std::vector<RoadEdge>& edges,
                       const RiverGeometry* rivers) {
  constexpr std::size_t sampleCount = 9;
  RoadMesh mesh;
  mesh.vertices.reserve(edges.size() * (sampleCount - 1) * 6);
  mesh.centerlines.resize(edges.size());

  std::vector<std::array<End, 2>> ends(edges.size());
  std::vector<std::vector<Connection>> connections(nodes.size());
  for (std::size_t i = 0; i < edges.size(); ++i) {
    const auto& edge = edges[i];
    const auto& first = nodes[edge.first];
    const auto& second = nodes[edge.second];
    const auto delta = second.position - first.position;
    const auto length = delta.length();
    if (length <= 0.0001f) {
      mesh.centerlines[i].assign(2, first.position);
      continue;
    }

    const auto direction = delta / length;
    ends[i][0] = {direction, direction, {}, {}, length, roadStyle(edge, first.land)};
    ends[i][1] = {-direction, -direction, {}, {}, length, roadStyle(edge, second.land)};
    connections[edge.first].push_back({i, 0});
    connections[edge.second].push_back({i, 1});
  }

  const auto end = [&](Connection link) -> End& { return ends[link.edge][link.end]; };
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& links = connections[i];
    if (links.empty()) continue;
    const auto position = nodes[i].position;

    if (links.size() == 1) {
      auto& tip = end(links.front());
      const auto offset = normal(tip.tangent) * tip.stroke.radius;
      tip.left = position + offset;
      tip.right = position - offset;
      continue;
    }
    if (links.size() == 2) {
      auto& first = end(links[0]);
      auto& second = end(links[1]);
      first.tangent = normalized(first.direction - second.direction, first.direction);
      second.tangent = -first.tangent;
      first.stroke = second.stroke = mix(first.stroke, second.stroke, 0.5f);
      const auto offset = normal(first.tangent) * first.stroke.radius;
      first.left = second.right = position + offset;
      first.right = second.left = position - offset;
      continue;
    }

    std::sort(links.begin(), links.end(), [&](Connection a, Connection b) {
      const auto first = end(a).direction;
      const auto second = end(b).direction;
      return std::atan2(first.y, first.x) < std::atan2(second.y, second.x);
    });
    for (std::size_t j = 0; j < links.size(); ++j) {
      auto& first = end(links[j]);
      auto& second = end(links[(j + 1) % links.size()]);
      first.left = second.right = position + junctionCorner(first, second);
    }
    for (const auto link : links) {
      const auto& branch = end(link);
      const auto color = branch.stroke.color;
      mesh.vertices.insert(mesh.vertices.end(), {{position, color}, {branch.right, color},
                                                 {branch.left, color}});
    }
  }

  for (std::size_t i = 0; i < edges.size(); ++i) {
    const auto& [first, second] = ends[i];
    if (first.length == 0.f) continue;
    const auto& edge = edges[i];
    const auto& start = nodes[edge.first];
    const auto& finish = nodes[edge.second];
    const auto a = start.position;
    const auto d = finish.position;
    const auto curve = makeCurve(a, d, first.tangent, -second.tangent);
    const auto startStyle = roadStyle(edge, start.land);
    const auto finishStyle = roadStyle(edge, finish.land);
    auto& path = mesh.centerlines[i];
    path.reserve(sampleCount);
    for (std::size_t j = 0; j < sampleCount; ++j) {
      path.push_back(curve.position(static_cast<float>(j) / (sampleCount - 1)));
    }
    float length = 0.f;
    bool adjusted = false;
    if (rivers && start.land && finish.land) {
      if (auto dry = rivers->stayOnBank(path, startStyle.radius)) {
        path = std::move(*dry);
        adjusted = true;
        for (std::size_t j = 1; j < path.size(); ++j) length += (path[j] - path[j - 1]).length();
      }
    }

    float traveled = 0.f;
    sf::Vertex previousLeft{first.left, first.stroke.color};
    sf::Vertex previousRight{first.right, first.stroke.color};
    for (std::size_t j = 1; j < path.size(); ++j) {
      if (adjusted) traveled += (path[j] - path[j - 1]).length();
      const float t = adjusted ? traveled / length : static_cast<float>(j) / (path.size() - 1);
      const float u = 1.f - t;
      const auto position = path[j];

      const auto base = mix(startStyle, finishStyle, t);
      const auto style = t < 0.5f ? mix(first.stroke, base, std::min(4.f * t, 1.f))
                                 : mix(second.stroke, base, std::min(4.f * u, 1.f));
      const auto tangent = adjusted ? path[std::min(j + 1, path.size() - 1)] - path[j - 1] : curve.tangent(t);
      const auto offset = normal(normalized(tangent, first.direction)) * style.radius;
      const sf::Vertex left{j + 1 == path.size() ? second.right : position + offset, style.color};
      const sf::Vertex right{j + 1 == path.size() ? second.left : position - offset, style.color};
      mesh.vertices.insert(mesh.vertices.end(), {previousLeft, previousRight, right,
                                                 previousLeft, right, left});
      previousLeft = left;
      previousRight = right;
    }
  }
  return mesh;
}
