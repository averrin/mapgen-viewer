#include "mapgen/TownLayout.hpp"
#include "mapgen/SiteLayout.hpp"
#include "mapgen/TownWalls.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <random>

namespace {
using Point = sf::Vector2f;
constexpr auto noLink = std::numeric_limits<std::size_t>::max();

struct Frontage {
  Point start;
  Point end;
  unsigned traffic;
  bool mainRoad;
};

Point perpendicular(Point direction) {
  return {-direction.y, direction.x};
}

Point unit(Point direction) {
  const float length = direction.length();
  return length > 0.001f ? direction / length : Point{1.f, 0.f};
}

std::optional<float> intersection(Point start, Point end, Point a, Point b) {
  const auto along = end - start;
  const auto edge = b - a;
  const auto denominator = along.cross(edge);
  if (std::abs(denominator) < 0.0001f) return std::nullopt;
  const auto t = (a - start).cross(edge) / denominator;
  const auto u = (a - start).cross(along) / denominator;
  return t > 0.f && t <= 1.f && u >= 0.f && u <= 1.f ? std::optional<float>(t) : std::nullopt;
}

float waterLimit(Point start, Point end, const std::vector<LocalSegment>& waterways) {
  float limit = 1.f;
  for (const auto& [first, second] : waterways) {
    if (const auto hit = intersection(start, end, first, second)) limit = std::min(limit, *hit);
  }
  return limit;
}

float distanceToSegment(Point point, Point first, Point second) {
  const auto direction = second - first;
  const float lengthSquared = direction.lengthSquared();
  if (lengthSquared < 0.0001f) return (point - first).lengthSquared();
  const auto t = std::clamp((point - first).dot(direction) / lengthSquared, 0.f, 1.f);
  return (point - (first + direction * t)).lengthSquared();
}

bool inside(const LocalCellInput& cell, Point point) {
  bool positive = false;
  bool negative = false;
  for (std::size_t i = 0; i < cell.boundary.size(); ++i) {
    const auto a = cell.boundary[i];
    const auto b = cell.boundary[(i + 1) % cell.boundary.size()];
    const auto area = (b - a).cross(point - a);
    positive = positive || area > 0.001f;
    negative = negative || area < -0.001f;
    if (positive && negative) return false;
  }
  return true;
}

template <std::size_t N>
bool fits(const LocalCellInput& cell, const std::array<Point, N>& corners) {
  return std::all_of(corners.begin(), corners.end(), [&](Point point) { return inside(cell, point); });
}

void drawQuad(std::vector<sf::Vertex>& out, const std::array<Point, 4>& points, sf::Color fill) {
  const auto& [a,b,c,d] = points;
  out.insert(out.end(), {{a, fill}, {b, fill}, {c, fill}, {a, fill}, {c, fill}, {d, fill}});
}

using TownFrontages = std::vector<std::vector<Frontage>>;

struct StreetTree {
  std::vector<std::size_t> incoming;
  std::vector<std::size_t> order;
};

StreetTree streetTree(const LocalTownInput& town) {
  const auto count = town.cells.size();
  std::vector<std::vector<std::size_t>> links(count);
  for (std::size_t i = 0; i < town.connections.size(); ++i) {
    const auto& edge = town.connections[i];
    links[edge.first].push_back(i);
    links[edge.second].push_back(i);
  }

  std::vector<float> costs(count, std::numeric_limits<float>::max());
  StreetTree tree{std::vector<std::size_t>(count, noLink), {}};
  using Step = std::pair<float, std::size_t>;
  std::priority_queue<Step, std::vector<Step>, std::greater<Step>> queue;
  costs[town.center] = 0.f;
  queue.emplace(0.f, town.center);
  while (!queue.empty()) {
    const auto [cost, from] = queue.top();
    queue.pop();
    if (cost > costs[from]) continue;
    tree.order.push_back(from);

    const auto start = town.cells[from].center;
    for (const auto index : links[from]) {
      const auto& link = town.connections[index];
      const auto to = link.first == from ? link.second : link.first;
      const auto finish = town.cells[to].center;
      const auto distance = (start - link.crossing).length() + (finish - link.crossing).length();
      const bool crossesWater = waterLimit(start, link.crossing, town.waterways) < 1.f ||
                                waterLimit(finish, link.crossing, town.waterways) < 1.f;
      const float weight = link.arterialTraffic ? 0.45f : 1.f + 5.f * link.grade + (crossesWater ? 2.f : 0.f);
      const auto next = cost + distance * weight;
      if (next >= costs[to]) continue;
      costs[to] = next;
      tree.incoming[to] = index;
      queue.emplace(next, to);
    }
  }
  return tree;
}

unsigned feederTraffic(Point toward, const std::vector<Frontage>& roads, unsigned fallback) {
  if (roads.empty()) return fallback;
  const auto feeder = std::min_element(roads.begin(), roads.end(), [&](const auto& a, const auto& b) {
    return (a.end - toward).lengthSquared() < (b.end - toward).lengthSquared();
  });
  return feeder->traffic;
}

std::vector<std::size_t> connectTown(RoadGraph& graph, TownFrontages& fronts,
                                     const LocalTownInput& town, unsigned fallback,
                                     std::vector<std::pair<std::size_t, std::size_t>>& seams) {
  std::vector<std::size_t> anchors;
  anchors.reserve(town.cells.size());
  for (const auto& cell : town.cells) {
    anchors.push_back(graph.addNode({RoadPointKind::Anchor, cell.parent}, {cell.center, true}));
  }
  const auto tree = streetTree(town);
  for (const auto i : tree.order) {
    const auto index = tree.incoming[i];
    if (index == noLink) continue;
    const auto& link = town.connections[index];
    if (link.arterialTraffic) continue;
    const auto from = i == link.first ? link.second : link.first;
    const unsigned traffic = feederTraffic(link.crossing, fronts[from], fallback);
    // Shared town streets use one crossing and one traffic value on both sides.
    const auto first = town.cells[link.first].parent;
    const auto second = town.cells[link.second].parent;
    const auto seam = graph.addNode({RoadPointKind::Crossing, std::min(first, second),
                                     std::max(first, second)}, {link.crossing, true});
    const auto incoming = graph.addEdge(anchors[link.first], seam, traffic, RoadKind::Street);
    const auto outgoing = graph.addEdge(seam, anchors[link.second], traffic, RoadKind::Street);
    seams.emplace_back(incoming, outgoing);
    fronts[link.first].push_back({town.cells[link.first].center, link.crossing, traffic, false});
    fronts[link.second].push_back({town.cells[link.second].center, link.crossing, traffic, false});
  }
  return anchors;
}

void addCrossStreets(RoadGraph& graph, TownFrontages& fronts, const std::vector<std::size_t>& anchors,
                     const LocalTownInput& town, Point axis, unsigned fallback, bool large,
                     const std::vector<std::vector<SitePlot>>& occupied) {
  const auto cross = perpendicular(axis);
  const std::array directions{cross, -cross, axis, -axis, unit(axis + cross),
                              unit(-axis + cross), unit(-axis - cross), unit(axis - cross)};
  for (std::size_t i = 0; i < town.cells.size(); ++i) {
    const auto& cell = town.cells[i];
    const auto clear = [&](Point a, Point b) {
      return std::none_of(occupied[i].begin(), occupied[i].end(), [&](const auto& plot) {
        const auto margin = plot.radius + 0.62f;
        return distanceToSegment(plot.center, a, b) < margin * margin;
      });
    };
    std::vector<std::size_t> ends;
    const unsigned maxStreets = large ? 5 : 3;
    for (std::size_t j = 0; j < (large ? directions.size() : 4) && ends.size() < maxStreets; ++j) {
      const auto direction = directions[j];
      if (std::any_of(fronts[i].begin(), fronts[i].end(), [&](const Frontage& road) {
            return unit(road.end - road.start).dot(direction) > (large ? 0.91f : 0.82f);
          })) continue;
      float radius = 0.f;
      for (const auto point : cell.boundary) radius = std::max(radius, (point - cell.center).length());
      const auto ray = cell.center + direction * (radius + 1.f);
      const auto limit = waterLimit(cell.center, ray, town.waterways);

      float edge = 1.f;
      for (std::size_t e = 0; e < cell.boundary.size(); ++e) {
        const auto a = cell.boundary[e];
        const auto b = cell.boundary[(e + 1) % cell.boundary.size()];
        if (const auto hit = intersection(cell.center, ray, a, b)) edge = std::min(edge, *hit);
      }
      const auto endpoint = cell.center + (ray - cell.center) * std::min(edge * 0.75f, limit * 0.80f);
      if ((endpoint - cell.center).lengthSquared() < 3.24f || !inside(cell, endpoint) ||
          !clear(cell.center, endpoint)) continue;
      const auto traffic = feederTraffic(endpoint, fronts[i], fallback);
      const auto end = graph.addNode({RoadPointKind::Parcel, cell.parent, j}, {endpoint, true});
      graph.addEdge(anchors[i], end, traffic, RoadKind::Street);
      fronts[i].push_back({cell.center, endpoint, traffic, false});
      ends.push_back(end);
    }

    if (!large || ends.size() < 2) continue;
    const auto angle = [&](std::size_t node) {
      const auto delta = graph.nodes()[node].position - cell.center;
      return std::atan2(delta.y, delta.x);
    };
    std::sort(ends.begin(), ends.end(), [&](auto a, auto b) { return angle(a) < angle(b); });
    for (std::size_t j = 0; j < ends.size(); ++j) {
      const auto from = ends[j];
      const auto to = ends[(j + 1) % ends.size()];
      if (ends.size() == 2 && j == 1) break;
      const auto a = graph.nodes()[from].position;
      const auto b = graph.nodes()[to].position;
      if (unit(a - cell.center).dot(unit(b - cell.center)) < -0.15f ||
          (b - a).lengthSquared() < 7.f ||
          waterLimit(a, b, town.waterways) < 1.f || !clear(a, b)) continue;
      if (std::any_of(fronts[i].begin(), fronts[i].end(), [&](const Frontage& road) {
            const auto hit = intersection(a, b, road.start, road.end);
            return hit && *hit > 0.01f && *hit < 0.99f;
          })) continue;
      const auto traffic = feederTraffic(a, fronts[i], fallback);
      graph.addEdge(from, to, traffic, RoadKind::Street);
      fronts[i].push_back({a, b, traffic, false});
    }
  }
}

using TownPlots = std::vector<std::vector<SitePlot>>;

bool reserveSite(LocalDetailMesh& mesh, const LocalTownInput& town, const TownFrontages& streets,
                 TownPlots& plots, std::size_t index, LocalSite site) {
  const auto& cell = town.cells[index];
  std::vector<LocalSegment> segments;
  for (const auto& road : streets[index]) segments.emplace_back(road.start, road.end);
  if ((site == LocalSite::Castle || site == LocalSite::Garrison) && segments.empty()) {
    segments.emplace_back(cell.center, cell.center);
  }
  const auto plot = appendSiteLayout(mesh, cell, site, segments, town.waterways, plots[index], town.rivers.get());
  if (!plot) return false;
  plots[index].push_back(*plot);
  const auto& name = town.cells[town.center].siteName;
  if (site == LocalSite::Castle && !name.empty()) mesh.features.back().name = name + " Castle";
  return true;
}

bool reserveFortifiedSite(LocalDetailMesh& mesh, const LocalTownInput& town, const TownFrontages& streets,
                          TownPlots& plots, LocalSite site) {
  if (reserveSite(mesh, town, streets, plots, town.center, site)) return true;
  std::vector<std::size_t> candidates;
  for (std::size_t i = 0; i < town.cells.size(); ++i) {
    if (i != town.center && !town.cells[i].site) candidates.push_back(i);
  }
  std::stable_sort(candidates.begin(), candidates.end(), [&](std::size_t a, std::size_t b) {
    return town.cells[a].elevation > town.cells[b].elevation;
  });
  return std::any_of(candidates.begin(), candidates.end(),
                     [&](auto i) { return reserveSite(mesh, town, streets, plots, i, site); });
}

TownPlots addCitySites(LocalDetailMesh& mesh, const LocalTownInput& town, const TownFrontages& streets,
                       bool large, TownPlots plots, bool hasCastle, bool hasGarrison) {
  const auto place = [&](std::size_t index, LocalSite site) {
    return reserveSite(mesh, town, streets, plots, index, site);
  };
  const auto anchorSite = town.cells[town.center].site;
  const bool fortified = town.capital || anchorSite == LocalSite::Fort;
  if (anchorSite && *anchorSite != LocalSite::Civic && !(hasCastle && *anchorSite == LocalSite::Fort)) {
    const bool waterfront = *anchorSite == LocalSite::Port || *anchorSite == LocalSite::Fishing;
    auto dockCell = town.center;
    if (waterfront && town.cells[dockCell].shore.empty()) {
      for (std::size_t i = 0; i < town.cells.size(); ++i) {
        if (!town.cells[i].shore.empty() && !town.cells[i].site) {
          dockCell = i;
          break;
        }
      }
    }
    place(dockCell, *anchorSite);
  }
  if (town.capital || large || anchorSite == LocalSite::Civic) {
    if (!place(town.center, LocalSite::Civic)) {
      for (std::size_t i = 0; i < town.cells.size(); ++i) {
        if (i != town.center && !town.cells[i].site && plots[i].empty() && place(i, LocalSite::Civic)) break;
      }
    }
  }
  for (std::size_t i = 0; i < town.cells.size(); ++i) {
    if (i != town.center && town.cells[i].site) place(i, *town.cells[i].site);
  }
  if (large && anchorSite != LocalSite::Market) {
    for (std::size_t i = 0; i < town.cells.size(); ++i) {
      if (!town.cells[i].site && plots[i].empty() && place(i, LocalSite::Market)) break;
    }
  }
  if (!hasGarrison && (fortified || large)) reserveFortifiedSite(mesh, town, streets, plots, LocalSite::Garrison);
  if (!place(town.center, LocalSite::Well)) {
    for (std::size_t i = 0; i < town.cells.size(); ++i) {
      if (i != town.center && place(i, LocalSite::Well)) break;
    }
  }
  if (large) {
    for (std::size_t i = 0; i < town.cells.size(); ++i) {
      if (i != town.center && town.cells[i].residents >= 8500 && town.cells[i].seed % 2 == 0) {
        const auto parent = town.cells[i].parent;
        const bool hasWell = std::any_of(mesh.features.begin(), mesh.features.end(), [&](const auto& feature) {
          return feature.parent == parent && feature.kind == LocalSite::Well;
        });
        if (!hasWell) place(i, LocalSite::Well);
      }
    }
  }
  return plots;
}

void addBlocks(LocalDetailMesh& mesh, const LocalTownInput& town, const TownFrontages& streets, bool large,
               std::vector<std::vector<SitePlot>> occupied, const std::vector<std::vector<LocalSegment>>& walls) {
  const auto center = town.cells[town.center].center;
  float townRadius = 0.f;
  for (const auto& cell : town.cells) {
    for (const auto point : cell.boundary) townRadius = std::max(townRadius, (point - center).length());
  }
  const float populationDensity = std::clamp(static_cast<float>(town.population) / 65000.f, 0.f, 1.f);
  for (std::size_t i = 0; i < town.cells.size(); ++i) {
    const auto& cell = town.cells[i];
    std::mt19937 random(cell.seed);
    const auto unitFloat = [&] { return std::generate_canonical<float, 24>(random); };
    for (const auto& road : streets[i]) {
      const auto delta = road.end - road.start;
      const float length = delta.length();
      if (length < 0.001f) continue;
      const auto direction = delta / length;
      const auto across = perpendicular(direction);
      const float core = 1.f - std::clamp(((road.start + road.end) / 2.f - center).length() /
                                        std::max(1.f, townRadius), 0.f, 1.f);
      const float pitch = 2.08f - core * (large ? 0.76f : 0.50f) - populationDensity * 0.24f;
      const float setback = road.mainRoad ? 1.65f : 0.83f;
      const float depth = 0.68f + core * 0.40f;
      for (float side : {-1.f, 1.f}) {
        for (float along = pitch * 1.04f; along + pitch * 0.48f < length; along += pitch) {
          if (unitFloat() > 0.43f + core * 0.48f + populationDensity * 0.08f) continue;
          const auto streetPoint = road.start + direction * (along + (unitFloat() - 0.5f) * pitch * 0.18f);
          const auto acrossFront = across * side;
          const auto position = streetPoint + acrossFront * (setback + depth * 0.55f);
          const float halfLength = pitch * (0.25f + unitFloat() * (large ? 0.17f : 0.10f));
          const auto lengthVector = direction * halfLength;
          const auto depthVector = acrossFront * (depth * 0.42f);
          const std::array roof{position - lengthVector - depthVector, position + lengthVector - depthVector,
                                position + lengthVector + depthVector, position - lengthVector + depthVector};
          if (!fits(cell, roof) || (town.rivers && !town.rivers->dryFootprint(roof))) continue;

          const float radius = std::hypot(halfLength, depth * 0.42f);
          if (std::any_of(occupied[i].begin(), occupied[i].end(), [&](const SitePlot& building) {
                const float separation = radius + building.radius + 0.12f;
                return (building.center - position).lengthSquared() < separation * separation;
              })) continue;
          if (std::any_of(walls[i].begin(), walls[i].end(), [&](const LocalSegment& wall) {
                const float clearance = radius + 0.62f;
                return distanceToSegment(position, wall.first, wall.second) < clearance * clearance;
              })) continue;
          if (std::any_of(town.waterways.begin(), town.waterways.end(), [&](const LocalSegment& water) {
                const float clearance = radius + 1.30f;
                return distanceToSegment(position, water.first, water.second) < clearance * clearance;
              })) continue;
          if (std::any_of(streets[i].begin(), streets[i].end(), [&](const Frontage& other) {
                const float clearance = radius + (other.mainRoad ? 1.20f : 0.40f);
                return &road != &other && distanceToSegment(position, other.start, other.end) < clearance * clearance;
              })) continue;

          occupied[i].push_back({position, radius});
          const auto front = streetPoint + acrossFront * (setback - 0.22f);
          const auto back = front + acrossFront * (depth + (1.f - core) * 0.8f);
          const auto lot = direction * (pitch * 0.46f);
          const std::array plot{front - lot, front + lot, back + lot, back - lot};
          if (fits(cell, plot)) {
            drawQuad(mesh.ground, plot, core > 0.60f ? sf::Color(185, 140, 94, 77)
                                                    : sf::Color(104, 119, 62, 66));
          }
          const float material = unitFloat();
          const auto color = material > 0.85f && large ? sf::Color(95, 98, 102, 248)
                           : material > 0.42f ? sf::Color(161, 85, 55, 246)
                                              : sf::Color(193, 128, 82, 244);
          const auto left = position - lengthVector;
          const auto right = position + lengthVector;
          drawQuad(mesh.buildings, {roof[0], roof[1], right, left}, color + sf::Color(20, 19, 16, 0));
          drawQuad(mesh.buildings, {left, right, roof[2], roof[3]}, color);
        }
      }
    }
  }
}

void appendTownWalks(LocalDetailMesh& mesh, const RoadGraph& graph,
                     const RoadMesh& strokes, std::size_t center, std::size_t limit) {
  std::vector<std::vector<std::size_t>> connections(graph.nodes().size());
  for (std::size_t i = 0; i < graph.edges().size(); ++i) {
    const auto& edge = graph.edges()[i];
    if (strokes.centerlines[i].size() < 2) continue;
    connections[edge.first].push_back(i);
    connections[edge.second].push_back(i);
  }
  std::vector<std::size_t> previous(connections.size(), noLink);
  std::vector<bool> hasChild(connections.size());
  std::vector<std::size_t> queue{center};
  previous[center] = 0;
  for (std::size_t i = 0; i < queue.size(); ++i) {
    const auto from = queue[i];
    for (const auto index : connections[from]) {
      const auto& edge = graph.edges()[index];
      const auto next = edge.first == from ? edge.second : edge.first;
      if (previous[next] != noLink) continue;
      previous[next] = index;
      hasChild[from] = true;
      queue.push_back(next);
    }
  }
  std::vector<Point> destinations;
  for (auto node = queue.rbegin(); node != queue.rend() && destinations.size() < limit; ++node) {
    if (*node == center || hasChild[*node]) continue;
    const auto destination = graph.nodes()[*node].position;
    if (std::any_of(destinations.begin(), destinations.end(), [&](Point point) {
          return (point - destination).lengthSquared() < 49.f;
        })) continue;
    auto next = *node;
    auto& walk = mesh.walks.emplace_back(1, destination);
    while (next != center) {
      const auto index = previous[next];
      const auto& edge = graph.edges()[index];
      const auto& path = strokes.centerlines[index];
      if (edge.first == next) {
        walk.insert(walk.end(), path.begin() + 1, path.end());
        next = edge.second;
      } else {
        walk.insert(walk.end(), path.rbegin() + 1, path.rend());
        next = edge.first;
      }
    }
    destinations.push_back(destination);
  }
}
}

void appendTownLayout(LocalDetailMesh& mesh, const LocalTownInput& town,
                      const std::vector<RoadClearance>& arterialRoads) {
  if (town.cells.empty() || town.center >= town.cells.size()) return;

  TownFrontages fronts(town.cells.size());
  Point axis{1.f, 0.f};
  unsigned traffic = 0;
  for (std::size_t i = 0; i < town.cells.size(); ++i) {
    const auto& cell = town.cells[i];
    for (const auto& road : cell.roadCrossings) {
      fronts[i].push_back({cell.center, road.position, road.traffic, true});
      if (road.traffic > traffic) {
        axis = unit(road.position - cell.center);
        traffic = road.traffic;
      }
    }
  }

  RoadGraph graph;
  const bool large = town.population >= 20000 || town.cells.size() >= 3;
  std::vector<std::pair<std::size_t, std::size_t>> seams;
  const auto anchors = connectTown(graph, fronts, town, traffic, seams);
  TownPlots plots(town.cells.size());
  const auto& center = town.cells[town.center];
  const bool fortified = town.capital || center.site == LocalSite::Fort;
  const bool hasCastle = (fortified || (town.population >= 32000 && center.seed % 3 == 0)) &&
                         reserveFortifiedSite(mesh, town, fronts, plots, LocalSite::Castle);
  const bool hasGarrison = fortified && reserveFortifiedSite(mesh, town, fronts, plots, LocalSite::Garrison);
  addCrossStreets(graph, fronts, anchors, town, axis, traffic, large, plots);
  auto strokes = buildRoadMesh(graph.nodes(), graph.edges(), town.rivers.get());
  if (town.rivers) {
    std::vector<RiverRoad> riverRoads;
    const auto parent = town.cells[town.center].parent;
    for (const auto& [first, second] : seams) {
      const auto& incoming = strokes.centerlines[first];
      const auto& outgoing = strokes.centerlines[second];
      std::vector<Point> path(incoming.begin(), incoming.end());
      path.insert(path.end(), outgoing.begin() + 1, outgoing.end());
      riverRoads.push_back({std::move(path), graph.edges()[first].traffic,
                            landRoadRadius(graph.edges()[first]), parent});
    }
    const std::vector<RiverCrossing> noCrossings;
    auto plan = town.rivers->planRoads(riverRoads, town.arterialCrossings ? *town.arterialCrossings : noCrossings);
    std::vector<RoadPathEdit> edits;
    for (std::size_t i = 0; i < seams.size(); ++i) {
      if (plan.paths[i]) edits.push_back({seams[i].first, seams[i].second, std::move(*plan.paths[i])});
    }
    replaceRoadPaths(strokes, graph.edges(), std::move(edits));
    town.rivers->clipRoads(strokes.vertices);
    std::size_t ordinal = 0;
    for (const auto& crossing : plan.crossings) {
      appendCrossing(strokes.vertices, mesh.features, crossing, ordinal++);
    }
  }
  mesh.streets.insert(mesh.streets.end(), strokes.vertices.begin(), strokes.vertices.end());
  appendTownWalks(mesh, graph, strokes, anchors[town.center], large ? 4 : 2);
  std::vector<std::vector<LocalSegment>> walls(town.cells.size());
  if (large || town.capital || town.cells[town.center].site == LocalSite::Fort) {
    auto roads = arterialRoads;
    if (roads.empty()) {
      for (const auto& cell : town.cells) {
        for (const auto& road : cell.roadCrossings) {
          roads.push_back({{cell.center, road.position}, landRoadRadius({0, 0, road.traffic})});
        }
      }
    }
    for (std::size_t i = 0; i < strokes.centerlines.size(); ++i) {
      const auto& path = strokes.centerlines[i];
      const auto radius = landRoadRadius(graph.edges()[i]);
      for (std::size_t j = 1; j < path.size(); ++j) roads.push_back({{path[j - 1], path[j]}, radius});
    }
    walls = appendTownWalls(mesh, town, roads);
  }
  plots = addCitySites(mesh, town, fronts, large, std::move(plots), hasCastle, hasGarrison);
  addBlocks(mesh, town, fronts, large, std::move(plots), walls);
}
