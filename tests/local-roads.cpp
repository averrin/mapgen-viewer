#include "mapgen/LocalDetail.hpp"
#include "mapgen/LocalMap.hpp"
#include "mapgen/Map.hpp"
#include "mapgen/SiteLayout.hpp"
#include "mapgen/TownLayout.hpp"

#include <Edge.h>
#include <SFML/Graphics/Image.hpp>
#include <SFML/Graphics/RenderTexture.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>

namespace {
void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

bool sameVertices(const std::vector<sf::Vertex>& a, const std::vector<sf::Vertex>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].position != b[i].position || a[i].color != b[i].color) return false;
  }
  return true;
}

bool sameLayout(const LocalDetailMesh& a, const LocalDetailMesh& b) {
  return sameVertices(a.ground, b.ground) && sameVertices(a.edges, b.edges) &&
         sameVertices(a.streets, b.streets) && sameVertices(a.buildings, b.buildings) &&
         a.walks == b.walks;
}

bool sameFeature(const LocalFeature& a, const LocalFeature& b) {
  return std::tie(a.parent, a.kind, a.ordinal, a.position, a.name) ==
         std::tie(b.parent, b.kind, b.ordinal, b.position, b.name);
}

float area(const std::vector<sf::Vertex>& vertices) {
  float result = 0.f;
  for (std::size_t i = 0; i < vertices.size(); i += 3) {
    const auto a = vertices[i].position;
    const auto b = vertices[i + 1].position;
    const auto c = vertices[i + 2].position;
    result += std::abs((b - a).cross(c - a)) / 2.f;
  }
  return result;
}

bool coveredByStreet(sf::Vector2f point, const std::vector<sf::Vertex>& streets) {
  for (std::size_t i = 0; i < streets.size(); i += 3) {
    const auto a = streets[i].position;
    const auto b = streets[i + 1].position;
    const auto c = streets[i + 2].position;
    if (std::abs((b - a).cross(c - a)) < 0.0001f) continue;
    const auto ab = (b - a).cross(point - a);
    const auto bc = (c - b).cross(point - b);
    const auto ca = (a - c).cross(point - c);
    if ((ab >= -0.001f && bc >= -0.001f && ca >= -0.001f) ||
        (ab <= 0.001f && bc <= 0.001f && ca <= 0.001f)) return true;
  }
  return false;
}

void testRoadOpacity() {
  const std::vector<RoadNode> nodes{{{0.f, 0.f}, true}, {{40.f, 0.f}, true}};
  for (const auto traffic : {0u, 3u, 18u, 90u, 300u}) {
    const auto main = buildRoadMesh(nodes, {{0, 1, traffic, RoadKind::Main}});
    const auto local = buildRoadMesh(nodes, {{0, 1, traffic, RoadKind::Street}});
    require(!main.vertices.empty() && main.vertices.size() == local.vertices.size(),
            "Main road and street did not produce comparable geometry");
    for (std::size_t i = 0; i < main.vertices.size(); ++i) {
      require(main.vertices[i].color.a == local.vertices[i].color.a, "Street opacity differs from its feeder");
    }
  }
}

void testWholeTown() {
  LocalTownInput town;
  town.center = 0;
  town.population = 80000;
  for (std::size_t i = 0; i < 3; ++i) {
    const float x = 20.f * i;
    LocalCellInput cell{{{x,0},{x+20,0},{x+20,20},{x,20}}, {x+10,10}, {}, i,
                        static_cast<std::uint32_t>(401 + i), LocalLandUse::Town, 0.8f, 26000};
    town.cells.push_back(std::move(cell));
  }
  town.connections = {{0, 1, {20,10}, 0.12f, std::nullopt}, {1, 2, {40,10}, 0.05f, std::nullopt}};
  town.waterways = {{{33,0},{33,20}}};
  LocalDetailMesh first, repeated;
  appendTownLayout(first, town);
  appendTownLayout(repeated, town);
  require(sameLayout(first, repeated), "The town layout changes when regenerated");
  require(first.walks.size() == 1 && first.walks.front().back() == town.cells[0].center,
          "The town walk does not reach its original settlement center");
  for (float crossing : {20.f, 40.f}) {
    require(std::find(first.walks.front().begin(), first.walks.front().end(), sf::Vector2f(crossing, 10.f)) !=
                first.walks.front().end(), "Town streets do not cross both cell edges");
  }
  require(!first.ground.empty() && !first.buildings.empty(), "Town frontages or buildings are missing");
  bool central = false;
  bool outskirts = false;
  for (const auto& building : first.buildings) {
    require(std::abs(building.position.x - 33.f) > 1.15f, "A building intrudes on the waterway");
    central = central || building.position.x < 20.f;
    outskirts = outskirts || building.position.x > 40.f;
  }
  require(central && outskirts, "Buildings do not span the town footprint");
}

void testCityScale() {
  LocalTownInput town;
  town.cells.push_back({{{0,0},{48,0},{48,48},{0,48}}, {24,24}, {}, 0, 187,
                        LocalLandUse::Town, 0.62f});
  LocalDetailMesh village, city;
  town.population = 2500;
  appendTownLayout(village, town);
  town.population = 35000;
  appendTownLayout(city, town);
  require(city.streets.size() > village.streets.size() * 2,
          "A large city has no secondary street network");
  require(city.buildings.size() > village.buildings.size() * 2,
          "A large city lacks dense frontages");
  require(std::any_of(city.ground.begin(), city.ground.end(), [](const auto& vertex) {
            return vertex.color == sf::Color(201, 181, 146, 242);
          }), "A large city has no civic plaza");
}

void testSites() {
  LocalCellInput cell{{{0,0},{40,0},{40,40},{0,40}}, {20,20}, {}, 0, 107,
                      LocalLandUse::Countryside, 0.8f};
  const std::vector<LocalSegment> river{{{25.f, 0.f}, {25.f, 40.f}}};
  std::vector<LocalDetailMesh> sites;
  for (const auto site : {LocalSite::Civic, LocalSite::Market, LocalSite::Port, LocalSite::Fishing,
                          LocalSite::Fort, LocalSite::Mine, LocalSite::Farm, LocalSite::Inn,
                          LocalSite::Lighthouse, LocalSite::Cave}) {
    LocalDetailMesh layout;
    require(appendSiteLayout(layout, cell, site, {}, river).has_value(), "Site failed to find a plot");
    require(!layout.buildings.empty(), "Site produced no structures");
    for (const auto& vertex : layout.buildings) {
      require(vertex.position.x > 0.f && vertex.position.x < 40.f &&
              vertex.position.y > 0.f && vertex.position.y < 40.f &&
              std::abs(vertex.position.x - 25.f) > 1.2f,
              "An inland site crosses the cell boundary or a river");
    }
    require(std::none_of(sites.begin(), sites.end(), [&](const auto& previous) {
              return sameLayout(previous, layout);
            }), "Two site types look identical");
    sites.push_back(std::move(layout));
  }

  cell.shore = {{{0.f, 0.f}, {40.f, 0.f}}};
  LocalDetailMesh dryPort;
  appendSiteLayout(dryPort, cell, LocalSite::Port, {}, river);
  require(std::none_of(dryPort.buildings.begin(), dryPort.buildings.end(), [](const auto& vertex) {
            return vertex.position.y < 0.f;
          }), "An unconnected shore gained a pier");
  cell.landing = sf::Vector2f{20.f, 0.f};
  LocalDetailMesh port, village, lighthouse;
  require(appendSiteLayout(port, cell, LocalSite::Port, {}, river).has_value(), "Port failed to fit the coast");
  require(appendSiteLayout(village, cell, LocalSite::Fishing, {}, river).has_value(), "Fishery failed to fit the coast");
  require(appendSiteLayout(lighthouse, cell, LocalSite::Lighthouse, {}, river).has_value(),
          "Lighthouse failed to fit the coast");
  const auto wetVertices = [](const LocalDetailMesh& mesh) {
    return std::count_if(mesh.buildings.begin(), mesh.buildings.end(), [](const auto& vertex) {
      return vertex.position.y < 0.f;
    });
  };
  require(wetVertices(port) > wetVertices(village) && wetVertices(village) > 0 &&
          wetVertices(lighthouse) == 0, "Coastal sites have incorrect pier geometry");
}

void testFeatureAccess() {
  LocalCellInput cell{{{0,0},{40,0},{40,40},{0,40}}, {20,20}, {}, 12, 14,
                      LocalLandUse::Countryside, 0.8f};
  cell.site = LocalSite::Inn;
  cell.siteName = "Crossfield Inn";
  LocalDetailMesh offRoute;
  appendLocalDetail(offRoute, cell);
  require(offRoute.features.empty(), "An inn appeared away from a travel route");
  cell.roadCrossings = {{{RoadPointKind::Crossing, 12, 13}, {40.f, 20.f}, 7}};
  LocalDetailMesh onRoute;
  appendLocalDetail(onRoute, cell);
  require(onRoute.features.size() == 1 && onRoute.features[0].name == "Crossfield Inn" &&
          !onRoute.streets.empty() && coveredByStreet(cell.center, onRoute.streets),
          "A named inn lost its road access or identity");

  cell.site.reset();
  const std::vector<LocalSegment> bank{{{0.f, 30.f}, {40.f, 30.f}}};
  LocalDetailMesh mill;
  appendLocalDetail(mill, cell, bank);
  require(std::any_of(mill.features.begin(), mill.features.end(), [](const auto& feature) {
            return feature.kind == LocalSite::Mill;
          }), "A river and feeder road did not produce a mill");

}

void testBridgeGeometry() {
  RiverGeometry river;
  river.addStrip({{{13.f, 5.f}}, {{15.f, 5.f}}, {{15.f, 20.f}}, {{22.f, 20.f}},
                  {{24.f, 35.f}}, {{30.f, 35.f}}});
  const std::vector<sf::Vector2f> road{{2.f, 20.f}, {19.f, 20.f}, {38.f, 20.f}};
  LocalDetailMesh crossing;
  std::size_t ordinal = 0;
  appendBridges(crossing.streets, crossing.features, road, river, 12, ordinal, 1.1f);
  require(crossing.features.size() == 1 && crossing.features.front().kind == LocalSite::Bridge &&
          (crossing.features.front().position - sf::Vector2f(18.5f, 20.f)).length() < 0.001f &&
          coveredByStreet({14.8f, 20.f}, crossing.streets) && coveredByStreet({22.2f, 20.f}, crossing.streets),
          "Bridge did not reach both rendered banks across a cell seam");

  auto main = buildRoadMesh({{{2, 20}, true}, {{38, 20}, true}}, {{0, 1, 25}});
  const float before = area(main.vertices);
  river.clipRoads(main.vertices);
  require(area(main.vertices) < before &&
          coveredByStreet({14.f, 20.f}, main.vertices) && coveredByStreet({23.f, 20.f}, main.vertices) &&
          !coveredByStreet({18.5f, 20.f}, main.vertices), "Submerged road surface was not clipped");

  const RoadCenterline bankRoad{{3.f, 16.f}, {17.f, 20.f}, {3.f, 24.f}};
  require(river.crossings(bankRoad, 1.f).empty(),
          "A same-bank detour produced a bridge");
  const auto alongBank = river.stayOnBank(bankRoad, 1.f);
  require(alongBank && alongBank->front() == bankRoad.front() && alongBank->back() == bankRoad.back() &&
          std::none_of(alongBank->begin(), alongBank->end(), [&](auto point) { return river.contains(point); }),
          "A same-bank road was not redirected along dry ground");
  require(river.crossings({{11.f, 3.f}, {16.f, 10.f}, {23.f, 21.f}}, 1.f).empty(),
          "Following the water from its source produced a bridge");
  require(river.crossings({{10.f, 2.f}, {29.f, 2.f}}, 1.f).empty(),
          "A road outside the visible river geometry produced a floating bridge");
}

void testLayout(const RoadCrossing& boundary) {
  LocalCellInput west{{{0,0},{20,0},{20,20},{0,20}}, {10,10}, {boundary}, 0, 43,
                      LocalLandUse::Town, 0.8f, 60000, true};
  LocalCellInput east{{{20,0},{40,0},{40,20},{20,20}}, {30,10}, {boundary}, 1, 51,
                      LocalLandUse::Countryside, 0.9f};
  east.site = LocalSite::Farm;
  LocalDetailMesh firstWest, firstEast, secondWest, secondEast;
  appendLocalDetail(firstWest, west);
  appendLocalDetail(firstEast, east);
  appendLocalDetail(secondEast, east);
  appendLocalDetail(secondWest, west);
  require(sameLayout(firstWest, secondWest) && sameLayout(firstEast, secondEast),
          "Tile generation depends on load order");
  require(firstWest.walks.size() == 1 && firstWest.walks.front().front() == west.center,
          "The town walk does not start at the actual settlement");
  require(!firstWest.buildings.empty(), "The town has no buildings");
  for (auto point : firstWest.walks.front()) {
    require(coveredByStreet(point, firstWest.streets), "A route marker would leave the street mesh");
  }

  std::set<std::size_t> faceCounts;
  for (std::uint32_t seed = 0; seed < 100; ++seed) {
    west.seed = seed;
    LocalDetailMesh result;
    appendLocalDetail(result, west);
    require(std::abs(area(result.ground) - 400.f) < 0.02f, "Parcels do not cover the parent");
    for (const auto& vertex : result.ground) {
      const auto point = vertex.position;
      require(point.x >= -0.001f && point.x <= 20.001f &&
              point.y >= -0.001f && point.y <= 20.001f, "Parcel leaves the parent");
    }
    faceCounts.insert(result.edges.size());
  }
  require(faceCounts.size() > 5, "Subdivisions lack variation");
}

void testCrossing() {
  Cluster land;
  land.isLand = true;
  Region first, second;
  first.megaCluster = second.megaCluster = &land;
  first.biom = second.biom = biom::GRASS;
  Cell a({10.0, 10.0}), b({30.0, 10.0});
  first.cell = &a;
  second.cell = &b;
  first.site = &a.site.p;
  second.site = &b.site.p;
  sf::Vector2<double> top{20.0, 0.0}, bottom{20.0, 20.0};
  Edge border(&a.site, &b.site, &top, &bottom);
  HalfEdge left, right;
  left.site = &a.site;
  right.site = &b.site;
  left.edge = right.edge = &border;
  a.halfEdges = {&left};
  b.halfEdges = {&right};
  Map map;
  map.worldSize = {40,20};
  map.regions = {&first, &second};
  Road road;
  road.regions = {&first, &second};
  map.roads = {&road};
  map.roadMap.emplace(std::make_pair(nullptr, nullptr), &road);

  LocalMap local;
  local.prepare(map);
  const auto* crossing = local.crossing(first, second);
  require(crossing && crossing == local.crossing(second, first), "Crossing does not have a shared identity");
  require(crossing->position == sf::Vector2f(20,10), "Road crosses the wrong point on the edge");
  require(crossing->traffic == 1, "Crossing did not inherit simulated traffic");
  const auto saved = *crossing;

  RoadGraph graph;
  const auto start = graph.addNode(local.anchor(first), {{10,10}, true});
  const auto via = graph.addNode(crossing->id, {crossing->position, true});
  const auto end = graph.addNode(local.anchor(second), {{30,10}, true});
  require(graph.addNode(local.crossing(second, first)->id, {crossing->position, true}) == via,
          "Two road halves use different graph nodes");
  graph.addEdge(start, via, 18);
  graph.addEdge(via, end, 18);
  const auto mesh = buildRoadMesh(graph.nodes(), graph.edges());
  require(mesh.centerlines[0].back() == mesh.centerlines[1].front(),
          "The rendered road and marker path are discontinuous");

  local.reset();
  local.prepare(map);
  const auto* afterReset = local.crossing(first, second);
  require(afterReset && !(afterReset->id < saved.id) && !(saved.id < afterReset->id) &&
          afterReset->position == saved.position, "Crossing changed after rebuilding the index");
  testLayout(saved);
}

struct TileFixture {
  Map map;
  Cluster land;
  std::array<std::array<sf::Vector2<double>, 5>, 100> geometry;
  std::vector<std::unique_ptr<Region>> cells;
  std::unique_ptr<Location> cave;

  explicit TileFixture(double siteOffset) {
    land.isLand = true;
    map.worldSize = {160, 160};
    for (std::size_t i = 0; i < geometry.size(); ++i) {
      const auto x = static_cast<double>(i % 10) * 10.0;
      const auto y = static_cast<double>(i / 10) * 10.0;
      auto& points = geometry[i];
      points = {{{x+1, y+1}, {x+9, y+1}, {x+9, y+9}, {x+1, y+9}, {x+5+siteOffset, y+5}}};
      auto cell = std::make_unique<Region>(biom::GRASS,
          PointList{&points[0], &points[1], &points[2], &points[3]}, HeightMap{}, &points[4]);
      cell->megaCluster = &land;
      map.regions.push_back(cell.get());
      cells.push_back(std::move(cell));
    }
    cave = std::make_unique<Location>(cells.front().get(), "West Cave", CAVE);
    cells.front()->location = cave.get();
  }
};

std::vector<std::uint8_t> capture(LocalMap& local, sf::RenderTexture& target, std::size_t cell) {
  const auto x = static_cast<float>(cell % 10) * 10.f;
  const auto y = static_cast<float>(cell / 10) * 10.f;
  const sf::View view(sf::FloatRect({x + 1.f, y + 1.f}, {8.f, 8.f}));
  target.setView(view);
  target.clear(sf::Color::White);
  local.draw(target, view, false, false, 0.f, true);
  target.display();
  const auto image = target.getTexture().copyToImage();
  const auto* pixels = image.getPixelsPtr();
  return {pixels, pixels + image.getSize().x * image.getSize().y * 4};
}

void testStreaming() {
  sf::RenderTexture target({64, 64});
  auto original = std::make_unique<TileFixture>(0.0);
  LocalMap local;
  local.prepare(original->map);
  const auto before = capture(local, target, 0);
  const auto feature = local.featureAt({5.f, 5.f}, false);
  require(feature && feature->name == "West Cave", "Loaded site could not be inspected");
  require(std::any_of(before.begin(), before.end(), [](auto channel) { return channel < 250; }),
          "The streaming test rendered no parcel detail");
  for (std::size_t i = 1; i < 80; ++i) capture(local, target, i);
  require(!local.featureAt({5.f, 5.f}, false), "Evicted tile retained a stale inspection target");
  require(capture(local, target, 0) == before, "Revisiting an evicted tile changed its appearance");
  const auto revisited = local.featureAt({5.f, 5.f}, false);
  require(revisited && sameFeature(*feature, *revisited), "Revisiting an evicted tile changed its feature identity");

  const sf::View lastTile(sf::FloatRect({91.f, 91.f}, {8.f, 8.f}));
  target.setView(lastTile);
  local.draw(target, lastTile, false, false, 0.f, false);
  local.reset();
  original.reset();
  TileFixture replacement(0.65);
  local.prepare(replacement.map);
  LocalMap fresh;
  fresh.prepare(replacement.map);
  const auto updated = capture(local, target, 99);
  require(updated == capture(fresh, target, 99), "A pending tile from the old map leaked across reset");
}
}

int main(int argc, char** argv) {
  try {
    testCrossing();
    testRoadOpacity();
    testWholeTown();
    testCityScale();
    testSites();
    testFeatureAccess();
    testBridgeGeometry();
    if (argc > 1 && std::string_view(argv[1]) == "--streaming") testStreaming();
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
