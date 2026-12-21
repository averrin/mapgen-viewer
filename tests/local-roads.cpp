#include "mapgen/LocalDetail.hpp"
#include "mapgen/Layers.hpp"
#include "mapgen/LocalMap.hpp"
#include "mapgen/Map.hpp"
#include "mapgen/SiteLayout.hpp"
#include "mapgen/Shoreline.hpp"
#include "mapgen/Settlements.hpp"
#include "mapgen/TerrainMesh.hpp"
#include "mapgen/Tributaries.hpp"
#include "mapgen/Vegetation.hpp"
#include "mapgen/TownLayout.hpp"
#include "mapgen/TownWalls.hpp"
#include "mapgen/Walker.hpp"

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
         sameVertices(a.vegetation, b.vegetation) &&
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

void testTransportDemand() {
  std::array<Region, 7> cells;
  auto& [portCell, farmCell, mineCell, junction, unusedRoad, isolatedCell, landmark] = cells;
  City port(&portCell, "Port", PORT);
  City farm(&farmCell, "Farm", AGRO);
  City mine(&mineCell, "Mine", MINE);
  City isolated(&isolatedCell, "Isolated", TRADE);
  port.population = farm.population = mine.population = 9000;

  Road nearby, remote, longer, track;
  nearby.regions = {&portCell, &junction, &farmCell};
  nearby.cost = 45.f;
  remote.regions = {&portCell, &junction, &mineCell};
  remote.cost = 5000.f;
  longer.regions = {&farmCell, &unusedRoad, &portCell};
  longer.cost = 120.f;
  track.regions = {&portCell, &landmark};
  track.cost = 15.f;
  Map map;
  map.worldSize = {400, 320};
  map.regions = {&portCell, &farmCell, &mineCell, &junction, &unusedRoad, &isolatedCell, &landmark};
  map.cities = {&port, &farm, &mine, &isolated};
  map.roads = {&longer, &nearby, &remote, &track};
  map.transportDemand.rebuild(map);

  const auto& demand = map.transportDemand;
  const auto close = demand.between(portCell, farmCell);
  const auto far = demand.between(mineCell, portCell);
  require(close.passengers > far.passengers && close.freight > far.freight && far.total() > 0.f,
          "Route demand does not favor reachable nearby markets");
  require(demand.between(farmCell, portCell).total() == close.total() &&
          demand.edgeLoad(portCell, junction) == std::lround(close.total() + far.total()) &&
          demand.edgeLoad(junction, farmCell) == std::lround(close.total()),
          "The same journeys did not contribute to every edge of their route");
  require(demand.edgeLoad(portCell, unusedRoad) == 0 && demand.regionLoad(isolatedCell) == 0 &&
          demand.edgeLoad(portCell, landmark) == 1,
          "Duplicate, unreachable, or service routes have incorrect demand");

  farm.population = 36000;
  map.transportDemand.rebuild(map);
  require(demand.between(portCell, farmCell).total() > close.total() &&
          demand.between(portCell, mineCell).total() < far.total(),
          "A growing market did not attract traffic away from competing destinations");
}

void testRoadLoops() {
  RoadCenterline path{{0, 0}, {8, 0}, {8, 5}, {4, 5}, {4, -4}, {12, -4}};
  require(eraseRoadLoops(path) && path == RoadCenterline{{0, 0}, {4, 0}, {4, -4}, {12, -4}},
          "A river diversion can leave a closed loop where it rejoins the approach");
  RoadCenterline retraced{{0, 0}, {9, 0}, {3, 0}, {3, 8}};
  require(eraseRoadLoops(retraced) && retraced == RoadCenterline{{0, 0}, {3, 0}, {3, 8}},
          "An out-and-back spur was left on the road");
  RoadCenterline bend{{0, 0}, {9, 0}, {9, 3}, {1, 3}};
  require(!eraseRoadLoops(bend), "A legitimate bend around a river source was removed");

  const std::vector<RoadEdge> edges{{0, 1, 15}, {0, 2, 15}, {0, 3, 15}};
  auto mesh = buildRoadMesh({{{10, 10}, true}, {{30, 10}, true}, {{0, 0}, true}, {{0, 20}, true}}, edges);
  const sf::Vector2f stub{10.22f, 9.9f};
  require(coveredByStreet(stub, mesh.vertices), "The junction fixture does not cover the original approach");
  replaceRoadPaths(mesh, edges, {{0, std::nullopt, {{10,10},{10,15},{30,15},{30,10}}}});
  require(!coveredByStreet(stub, mesh.vertices) && coveredByStreet({17,15}, mesh.vertices),
          "A dry diversion kept the old road wedge at its junction");
}

void testTravelPaces() {
  require(landTravelerCount(144, 500) == 3 * densityCount(144, 200) &&
          landTravelerCount(5, 500) == 3 * densityCount(5, 200) &&
          densityCount(18, 500) == 90 && landTravelerCount(144, 0) == 0,
          "The new density range does not scale land and water traffic as intended");
  const auto route = std::make_shared<TravelPath>(RoadCenterline{{0, 0}, {0, 0}, {20, 0}});
  const Traveler foot(route, TravelKind::Pedestrian, 0);
  const Traveler cart(route, TravelKind::Caravan, 0);
  const Traveler rider(route, TravelKind::Courier, 0);
  const Traveler fishing(route, TravelKind::FishingBoat, 0);
  require(foot.at(1).position.x < cart.at(1).position.x && cart.at(1).position.x < rider.at(1).position.x,
          "Land travelers move at the same pace");
  require(fishing.byWater() && !cart.byWater() && fishing.at(6).position.x == 20.f &&
          fishing.at(10).position.x == 20.f && fishing.at(17).heading.x < 0.f,
          "The fishing boat doesn't stop at its fishing ground before returning");
  const Traveler ship(route, TravelKind::MerchantShip, 0);
  require(ship.byWater() && ship.at(3).position.x == 20.f,
          "The merchant ship did not reach its offshore berth");
  require(!foot.visibleAt(MapDetail::Regional) && !fishing.visibleAt(MapDetail::Regional) &&
          foot.visibleAt(MapDetail::Local) && fishing.visibleAt(MapDetail::Local) &&
          cart.visibleAt(MapDetail::Regional) && rider.visibleAt(MapDetail::Regional) &&
          ship.visibleAt(MapDetail::Regional) && !ship.visibleAt(MapDetail::World),
          "Traffic types did not respect their zoom levels");
}

void testWaterTraffic() {
  Cluster land, sea;
  land.isLand = true;
  std::array<Region, 4> regions;
  std::array<Cell, 4> cells{Cell({5., 5.}), Cell({15., 5.}), Cell({25., 5.}), Cell({35., 5.})};
  std::array<sf::Vector2<double>, 6> corners{{{10., 0.}, {10., 10.}, {20., 0.},
                                             {20., 10.}, {30., 0.}, {30., 10.}}};
  std::array<Edge, 3> seams{Edge(&cells[0].site, &cells[1].site, &corners[0], &corners[1]),
                           Edge(&cells[1].site, &cells[2].site, &corners[2], &corners[3]),
                           Edge(&cells[2].site, &cells[3].site, &corners[4], &corners[5])};
  std::array<HalfEdge, 6> halves;
  std::vector<Region*> voyage;
  for (std::size_t i = 0; i < regions.size(); ++i) {
    regions[i].megaCluster = i == 0 || i == 3 ? &land : &sea;
    regions[i].biom = i == 0 || i == 3 ? biom::GRASS : biom::SHALLOW;
    regions[i].cell = &cells[i];
    regions[i].site = &cells[i].site.p;
    voyage.push_back(&regions[i]);
  }
  for (std::size_t i = 0; i < seams.size(); ++i) {
    halves[2 * i].edge = halves[2 * i + 1].edge = &seams[i];
    halves[2 * i].site = &cells[i].site;
    halves[2 * i + 1].site = &cells[i + 1].site;
    cells[i].halfEdges.push_back(&halves[2 * i]);
    cells[i + 1].halfEdges.push_back(&halves[2 * i + 1]);
  }
  regions[0].neighbors = {&regions[1]};
  const Shoreline coastline({{{5,5}, {{0,0},{10,0},{10,10},{0,10}}, Surface::Land},
                             {{15,5}, {{10,0},{20,0},{20,10},{10,10}}, Surface::Sea},
                             {{25,5}, {{20,0},{30,0},{30,10},{20,10}}, Surface::Sea},
                             {{35,5}, {{30,0},{40,0},{40,10},{30,10}}, Surface::Land}});
  const auto water = coastline.water();
  const auto shipping = shippingPath(voyage, *water);
  require(shipping.size() >= 4 && water->contains(shipping.front()) && water->contains(shipping.back()) &&
          water->covers({15,5}, {25,5}) && !water->covers({5,5}, {25,5}),
          "A ship cannot join the two water cells between neighboring ports");
  require(fishingPath(regions[0], *water).size() == 2, "A coastal settlement has no fishing trip");
  regions[1].biom = biom::LAKE;
  require(shippingPath(voyage, *water).empty() && fishingPath(regions[0], *water).size() == 2,
          "Water traffic does not distinguish an inland fishery from an ocean trade route");
  WaterFootprint islands;
  islands.addFace({14,5}, {{10,0},{18,0},{18,10},{10,10}});
  islands.addFace({26,5}, {{22,0},{30,0},{30,10},{22,10}});
  require(!islands.covers({14,5}, {26,5}), "Boat navigation can cut across a strip of land");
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
  require(!first.walks.empty() && std::all_of(first.walks.begin(), first.walks.end(), [&](const auto& walk) {
            return walk.back() == town.cells[0].center;
          }),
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

void testTownDefenses() {
  LocalTownInput town;
  town.capital = true;
  town.population = 54000;
  for (std::size_t i = 0; i < 2; ++i) {
    const auto x = static_cast<float>(24 * i);
    town.cells.push_back({{{x,0},{x+24,0},{x+24,24},{x,24}}, {x+12,12}, {}, i,
                          static_cast<unsigned>(710 + i), LocalLandUse::Town, 0.8f});
  }
  auto water = std::make_shared<RiverGeometry>();
  water->addStrip({{{34,-5}}, {{38,-5}}, {{34,30}}, {{38,30}}});
  town.rivers = water;
  const std::vector<RoadClearance> roads{{{{-4,12},{51,12}}, 0.85f}};
  LocalDetailMesh ring;
  appendTownWalls(ring, town, roads);
  require(coveredByStreet({0, 5}, ring.buildings) && coveredByStreet({48, 7}, ring.buildings) &&
          !coveredByStreet({0, 12}, ring.buildings) && !coveredByStreet({48, 12}, ring.buildings) &&
          !coveredByStreet({24, 5}, ring.buildings) && !coveredByStreet({36, 0}, ring.buildings),
          "The city wall blocks a road, crosses water, or encloses every town cell separately");
  require(std::count_if(ring.features.begin(), ring.features.end(), [](const auto& feature) {
            return feature.kind == LocalSite::CityGate;
          }) == 2, "A road across the town did not produce both gates");

  LocalTownInput capital;
  capital.capital = true;
  capital.population = 46000;
  capital.cells.push_back({{{0,0},{48,0},{48,48},{0,48}}, {24,24}, {}, 4, 33,
                           LocalLandUse::Town, 0.8f});
  capital.cells.front().site = LocalSite::Civic;
  capital.cells.front().siteName = "Blackstone";
  LocalDetailMesh capitalMesh;
  appendTownLayout(capitalMesh, capital, roads);
  const auto has = [&](LocalSite site) {
    return std::any_of(capitalMesh.features.begin(), capitalMesh.features.end(),
                       [&](const auto& feature) { return feature.kind == site; });
  };
  require(has(LocalSite::Castle), "The fortified city lacks a castle");
  require(has(LocalSite::Garrison), "The fortified city lacks a garrison");
  require(has(LocalSite::CityWall), "The fortified city lacks an outer wall");
}

void testRoadsideCamps() {
  LocalCellInput cell{{{0,0},{40,0},{40,40},{0,40}}, {20,20},
                      {{{RoadPointKind::Crossing, 4, 5}, {40,20}, 18}}, 4, 9,
                      LocalLandUse::Countryside, 0.25f};
  cell.cover = VegetationCover::Woodland;
  cell.game = 0.8f;
  LocalDetailMesh outlaw, guarded, garrison;
  appendLocalDetail(outlaw, cell);
  cell.nearFortification = true;
  appendLocalDetail(guarded, cell);
  cell.seed = 10;
  appendLocalDetail(garrison, cell);
  const auto has = [](const LocalDetailMesh& mesh, LocalSite site) {
    return std::any_of(mesh.features.begin(), mesh.features.end(), [&](const auto& feature) {
      return feature.kind == site;
    });
  };
  require(has(outlaw, LocalSite::BanditCamp) && outlaw.streets.empty() && !has(guarded, LocalSite::BanditCamp) &&
          has(garrison, LocalSite::Garrison) && !garrison.streets.empty(),
          "Bandit camps or garrisons ignored woodland, road access, or nearby fortifications");
}

void testSites() {
  LocalCellInput cell{{{0,0},{40,0},{40,40},{0,40}}, {20,20}, {}, 0, 107,
                      LocalLandUse::Countryside, 0.8f};
  const std::vector<LocalSegment> river{{{25.f, 0.f}, {25.f, 40.f}}};
  std::vector<LocalDetailMesh> sites;
  for (const auto site : {LocalSite::Civic, LocalSite::Market, LocalSite::Port, LocalSite::Fishing,
                          LocalSite::Fort, LocalSite::Mine, LocalSite::Farm, LocalSite::Inn,
                          LocalSite::Lighthouse, LocalSite::Cave, LocalSite::Pasture, LocalSite::HuntingCamp,
                          LocalSite::Castle, LocalSite::Garrison, LocalSite::BanditCamp}) {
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
  LocalCellInput cell{{{0,0},{40,0},{40,40},{0,40}}, {20,20}, {}, 12, 35,
                      LocalLandUse::Countryside, 0.8f};
  cell.site = LocalSite::Inn;
  cell.siteName = "Crossfield Inn";
  LocalDetailMesh offRoute;
  appendLocalDetail(offRoute, cell);
  require(offRoute.features.empty(), "An inn appeared away from a travel route");
  cell.roadCrossings = {{{RoadPointKind::Crossing, 12, 13}, {40.f, 20.f}, 7}};
  LocalDetailMesh onRoute;
  appendLocalDetail(onRoute, cell);
  require(!onRoute.features.empty() && onRoute.features[0].name == "Crossfield Inn" &&
          !onRoute.streets.empty() && coveredByStreet(cell.center, onRoute.streets),
          "A named inn lost its road access or identity");
  require(std::any_of(onRoute.features.begin(), onRoute.features.end(), [&](const auto& feature) {
            return feature.kind == LocalSite::Well && feature.position != onRoute.features.front().position;
          }), "An inn with yard space did not get a separate well");

  cell.site.reset();
  const std::vector<LocalSegment> bank{{{0.f, 30.f}, {40.f, 30.f}}};
  RiverGeometry water;
  water.addStrip({{{0,28}}, {{0,32}}, {{40,28}}, {{40,32}}});
  LocalDetailMesh mill;
  appendLocalDetail(mill, cell, bank, &water);
  require(std::any_of(mill.features.begin(), mill.features.end(), [&](const auto& feature) {
            return feature.kind == LocalSite::Mill && feature.position.y > 25.f && !water.contains(feature.position);
          }) && std::any_of(mill.buildings.begin(), mill.buildings.end(), [&](const auto& vertex) {
            return water.contains(vertex.position);
          }) && std::all_of(mill.buildings.begin(), mill.buildings.end(), [](const auto& vertex) {
            return vertex.position.y < 30.f;
          }) && !mill.streets.empty(),
          "The watermill is separated from its wheel, reaches across the river, or lacks a bank approach");

  LocalDetailMesh windmill, woods;
  cell.cover = VegetationCover::Meadow;
  appendLocalDetail(windmill, cell);
  cell.cover = VegetationCover::Woodland;
  appendLocalDetail(woods, cell);
  const auto hasWindmill = [](const LocalDetailMesh& mesh) {
    return std::any_of(mesh.features.begin(), mesh.features.end(), [](const auto& feature) {
      return feature.kind == LocalSite::Windmill;
    });
  };
  require(hasWindmill(windmill) && !windmill.buildings.empty() && !hasWindmill(woods),
          "Windmills must have geometry and use open countryside");
}

void testRuralResources() {
  Cluster land;
  land.isLand = true;
  Region region;
  region.megaCluster = &land;
  region.humidity = 0.6f;
  region.biom = biom::GRASS;
  const auto meadow = ruralResources(region);
  region.biom = biom::FORREST;
  const auto woodland = ruralResources(region);
  region.biom = biom::LAKE;
  const auto lake = ruralResources(region);
  require(meadow.pasture > 0.55f && meadow.game == 0.f && woodland.game > 0.58f &&
          woodland.pasture == 0.f && lake.pasture == 0.f && lake.game == 0.f,
          "The rural economy assigned grazing or game to the wrong habitat");

  LocalCellInput cell{{{0,0},{40,0},{40,40},{0,40}}, {20,20},
                      {{{RoadPointKind::Crossing, 4, 5}, {40,20}, 8}}, 4, 7,
                      LocalLandUse::Countryside, 0.25f};
  const auto has = [](const LocalDetailMesh& mesh, LocalSite site) {
    return std::any_of(mesh.features.begin(), mesh.features.end(), [site](const auto& feature) {
      return feature.kind == site;
    });
  };
  cell.elevation = 0.65f;
  cell.minerals = 0.82f;
  LocalDetailMesh mine, lowland;
  appendLocalDetail(mine, cell);
  cell.elevation = 0.2f;
  appendLocalDetail(lowland, cell);
  require(has(mine, LocalSite::Mine) && !mine.streets.empty() && !has(lowland, LocalSite::Mine),
          "A mining plot ignored the deposit, high ground, or road access");

  cell.seed = 8;
  cell.pasture = meadow.pasture;
  LocalDetailMesh pasture;
  appendLocalDetail(pasture, cell);
  require(has(pasture, LocalSite::Pasture) && !pasture.streets.empty(),
          "Pasture did not appear in grazing country near a road");

  cell.seed = 4;
  cell.pasture = 0.f;
  cell.game = woodland.game;
  cell.roadCrossings.clear();
  LocalDetailMesh camp;
  appendLocalDetail(camp, cell);
  require(has(camp, LocalSite::HuntingCamp) && camp.streets.empty(),
          "A forest camp depended on a road or generated an isolated street");
}

void testSeaRoutesAtRiverMouth() {
  const std::vector<RoadNode> nodes{{{2, 15}, true}, {{40, 15}, false}, {{2, 5}, true},
                                    {{40, 5}, true}, {{48, 15}, false}, {{46, 26}, false}};
  auto paths = buildRoadMesh(nodes, {{0, 1, 25}, {2, 3, 25}, {1, 4, 25}, {1, 5, 25}});
  RiverGeometry river;
  river.addStrip({{{16, 0}}, {{24, 0}}, {{16, 24}}, {{24, 24}}});
  river.clipRoads(paths.vertices);
  require(!coveredByStreet({20, 5}, paths.vertices) && coveredByStreet({20, 15}, paths.seaVertices) &&
          coveredByStreet({40, 15}, paths.seaVertices),
          "River clipping removed part of a shipping route or left a dry road underwater");
}

void testBridgeGeometry() {
  RiverGeometry river;
  river.addStrip({{{15.f, 5.f}}, {{22.f, 5.f}}, {{15.f, 20.f}}, {{22.f, 20.f}},
                  {{15.f, 35.f}}, {{22.f, 35.f}}});
  const RoadCenterline road{{2.f, 13.f}, {19.f, 20.f}, {38.f, 26.f}};
  LocalDetailMesh crossing;
  std::size_t ordinal = 0;
  appendBridges(crossing.streets, crossing.features, road, river, 12, ordinal, 1.1f);
  const auto spans = river.crossings(road, 1.1f);
  require(crossing.features.size() == 1 && crossing.features.front().kind == LocalSite::Bridge &&
          spans.size() == 1 && spans.front().path.size() == 2 &&
          std::abs((spans.front().path.front() - spans.front().path.back()).y) < 0.001f &&
          coveredByStreet({14.8f, spans.front().center.y}, crossing.streets) &&
          coveredByStreet({22.2f, spans.front().center.y}, crossing.streets),
          "Bridge did not cross both banks at right angles to the river");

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
  require(river.crossings({{18.f, 3.f}, {18.f, 10.f}, {23.f, 21.f}}, 1.f).empty(),
          "Following the water from its source produced a bridge");
  require(river.crossings({{10.f, 2.f}, {29.f, 2.f}}, 1.f).empty(),
          "A road outside the visible river geometry produced a floating bridge");

  RiverGeometry diagonal;
  diagonal.addStrip({{{-2,2}}, {{2,-2}}, {{38,42}}, {{42,38}}});
  const auto across = diagonal.crossings({{2,24}, {42,24}}, 0.8f);
  require(across.size() == 1 &&
          std::abs((across.front().path.back() - across.front().path.front()).dot({1,1})) < 0.001f,
          "A bridge across a diagonal channel was not perpendicular to it");
}

void testSharedBridges() {
  RiverGeometry river;
  std::vector<sf::Vertex> strip;
  for (float y = -140.f; y <= 450.f; y += 5.f) {
    strip.push_back({{18.f, y}});
    strip.push_back({{22.f, y}});
  }
  river.addStrip(strip);
  const std::vector<RiverRoad> roads{
      {{{2.f, 31.f}, {38.f, 31.f}}, 3, 0.6f, 1},
      {{{2.f, 19.f}, {38.f, 19.f}}, 62, 1.f, 2},
      {{{38.f, 34.f}, {2.f, 34.f}}, 7, 0.64f, 3},
      {{{2.f, 278.f}, {38.f, 278.f}}, 8, 0.7f, 4}};
  const auto plan = river.planRoads(roads);
  require(plan.crossings.size() == 2 && plan.crossings.front().parent == 2,
          "Neighboring crossings did not share the busy road's bridge");
  require(plan.paths[0] && plan.paths[1] && plan.paths[2] && plan.paths[3],
          "A path did not get connected to its bridge deck");
  const auto& bridge = plan.crossings.front().span.path;
  for (const auto i : {0, 2}) {
    const auto& path = *plan.paths[i];
    require(path.front() == roads[i].path.front() && path.back() == roads[i].path.back() &&
            std::find(path.begin(), path.end(), bridge.front()) != path.end() &&
            std::find(path.begin(), path.end(), bridge.back()) != path.end(),
            "A rerouted road lost its endpoints or missed the shared deck");
    const auto wet = river.crossings(path, roads[i].halfWidth);
    require(wet.size() == 1 && (wet.front().center - plan.crossings.front().span.center).length() < 0.1f,
            "A rerouted road touched another part of the river");
  }
  const auto town = river.planRoads({roads[0]}, plan.crossings);
  require(town.crossings.empty() && town.paths[0], "A local street ignored the existing arterial bridge");

  const RiverRoad parallel{{{12, 40}, {15.9f, 46}, {16.9f, 51}, {17.f, 57}, {16.2f, 63}, {12, 70}},
                          5, 0.65f, 8};
  const auto beside = river.planRoads({parallel});
  require(beside.crossings.empty() && beside.paths[0] &&
          std::count_if(beside.paths[0]->begin(), beside.paths[0]->end(), [](auto point) {
            return std::abs(point.x - 16.65f) < 0.01f;
          }) >= 2 && std::all_of(beside.paths[0]->begin(), beside.paths[0]->end(), [](auto point) {
            return point.x < 18.f;
          }), "A river road did not follow its original bank");

  const auto left = river.roadAnchor({20, 45}, {5, 45});
  const auto right = river.roadAnchor({20, 45}, {37, 45});
  require(left.x < 18.f && right.x > 22.f && !river.contains(left) && !river.contains(right),
          "A wet junction was not anchored on the approach side");

  const RiverRoad shallow{{{3, 10}, {18.2f, 20}, {21.8f, 100}, {39, 110}}, 4, 0.6f, 9};
  const auto perpendicular = river.planRoads({shallow});
  require(perpendicular.crossings.size() == 1 && perpendicular.paths[0] &&
          perpendicular.crossings[0].span.length < 7.f,
          "An isolated shallow crossing did not get a short transverse bridge");
}

void testBridgeConstructionCost() {
  RiverGeometry channel;
  channel.addStrip({{{21,-150}}, {{29,-150}}, {{21,23}}, {{29,23}}, {{23.5f,37}}, {{26.5f,37}},
                    {{23.5f,160}}, {{26.5f,160}}});
  const RiverRoad route{{{9, 20}, {41, 20}}, 14, 0.9f, 1};
  const auto narrow = channel.planRoads({route});
  require(narrow.crossings.size() == 1 && narrow.paths.front() && !narrow.paths.front()->empty() &&
          narrow.crossings.front().waterWidth < 4.f && narrow.crossings.front().span.center.y > 30.f,
          "The route built a wider bridge even though a narrow section was reachable");

  RiverGeometry headwater;
  headwater.addStrip({{{22,12}}, {{28,12}}, {{22,52}}, {{28,52}}});
  const RiverRoad nearSource{{{10, 20}, {40, 20}}, 6, 0.9f, 1};
  const auto around = headwater.planRoads({nearSource});
  require(around.crossings.empty() && around.paths.front() && around.paths.front()->size() >= 4 &&
          std::any_of(around.paths.front()->begin(), around.paths.front()->end(),
                      [](auto point) { return point.y < 12.f; }),
          "A short detour around a river source still commissioned a bridge");

  RiverGeometry valley;
  std::vector<sf::Vertex> strip;
  for (float y = -140.f; y <= 340.f; y += 4.f) {
    strip.push_back({{22.f, y}});
    strip.push_back({{28.f, y}});
  }
  valley.addStrip(strip);
  std::vector<RiverRoad> roads;
  for (float y = 20.f; y <= 180.f; y += 20.f) {
    roads.push_back({{{10, y}, {40, y}}, 40, 0.9f, roads.size()});
  }
  const auto shared = valley.planRoads(roads);
  require(shared.crossings.size() <= roads.size() / 2 &&
          std::all_of(shared.paths.begin(), shared.paths.end(), [](const auto& path) {
            return path && path->size() >= 4;
          }), "Higher construction cost did not consolidate crossings while preserving routes");
}

void testFords() {
  const std::vector<sf::Vertex> stream{{{24,0}}, {{26,0}}, {{24,46}}, {{26,46}},
                                       {{24,92}}, {{26,92}}};
  const RiverRoad lane{{{12, 38}, {38, 38}}, 9, 0.75f, 3};
  RiverGeometry valley;
  valley.addStrip(stream);
  constexpr sf::Vector2i size{64, 96};
  std::vector<float> heights(size.x * size.y, 0.48f);
  valley.sampleFordTerrain(heights.data(), size, size.x);
  const auto plan = valley.planRoads({lane});
  require(plan.crossings.size() == 1 && plan.crossings.front().kind == CrossingKind::Ford &&
          plan.paths.front() && plan.paths.front()->size() >= 4 &&
          (plan.crossings.front().span.center - sf::Vector2f{25, 38}).length() < 1.f,
          "The road along a shallow stream did not choose a direct ford");

  const auto reused = valley.planRoads({lane}, plan.crossings);
  require(reused.crossings.empty() && reused.paths.front() == plan.paths.front(),
          "The stream crossing was not reused by the next road");
  LocalDetailMesh drawn;
  appendCrossing(drawn.streets, drawn.features, plan.crossings.front(), 0);
  require(!drawn.streets.empty() && drawn.features.size() == 1 &&
          drawn.features.front().kind == LocalSite::Ford &&
          coveredByStreet(plan.crossings.front().span.center, drawn.streets),
          "A ford lost its markings or feature identity");

  RiverGeometry steep;
  steep.addStrip(stream);
  for (int y = 0; y < size.y; ++y) {
    for (int x = 0; x < size.x; ++x) heights[y * size.x + x] = 0.038f * x;
  }
  steep.sampleFordTerrain(heights.data(), size, size.x);
  const auto acrossSteepBanks = steep.planRoads({lane});
  require(acrossSteepBanks.crossings.size() == 1 && acrossSteepBanks.crossings.front().kind == CrossingKind::Bridge,
          "The planner used a ford on steep banks or looped around the source");
}

void testRoadsAtRiverJunctions() {
  const auto approachesAreDry = [](const RiverGeometry& river, const RoadCenterline& path,
                                    const RoadCenterline& bridge) {
    for (std::size_t i = 1; i < path.size(); ++i) {
      const auto a = path[i - 1];
      const auto b = path[i];
      if (!bridge.empty() && ((a == bridge.front() && b == bridge.back()) ||
                              (b == bridge.front() && a == bridge.back()))) continue;
      const auto steps = std::max(1, static_cast<int>(std::ceil((b - a).length() * 4.f)));
      for (int j = 0; j <= steps; ++j) {
        if (river.contains(a + (b - a) * (static_cast<float>(j) / steps))) return false;
      }
    }
    return true;
  };

  RiverGeometry headwater;
  headwater.addStrip({{{18,20}}, {{22,20}}, {{18,40}}, {{22,40}}, {{18,80}}, {{22,80}}});
  const RiverRoad alongSource{{{20,13}, {20,27}, {13,36}}, 7, 0.72f, 1};
  const auto source = headwater.planRoads({alongSource});
  require(source.crossings.empty() && source.paths[0] && source.paths[0]->size() > 2 &&
          source.paths[0]->front() == alongSource.path.front() &&
          source.paths[0]->back() == alongSource.path.back() &&
          approachesAreDry(headwater, *source.paths[0], {}),
          "A path clipping the head of a channel did not follow dry ground");

  RiverGeometry confluence;
  confluence.addStrip({{{18,-120}}, {{22,-120}}, {{18,30}}, {{22,30}}, {{18,70}}, {{22,70}},
                       {{18,180}}, {{22,180}}});
  confluence.addStrip({{{0,52}}, {{0,48}}, {{12,52}}, {{12,48}}, {{20,52}}, {{20,48}}});
  const RiverRoad busy{{{4,24}, {34,24}}, 60, 0.96f, 1};
  const RiverRoad local{{{8,42}, {20,50}, {32,60}}, 4, 0.64f, 2};
  const auto plan = confluence.planRoads({busy, local});
  require(plan.crossings.size() == 1 && plan.paths[1] && plan.paths[1]->size() > 2 &&
          plan.paths[1]->front() == local.path.front() && plan.paths[1]->back() == local.path.back(),
          "The road at a confluence did not reach the existing bridge");
  const auto& deck = plan.crossings.front().span.path;
  require(std::find(plan.paths[1]->begin(), plan.paths[1]->end(), deck.front()) != plan.paths[1]->end() &&
          std::find(plan.paths[1]->begin(), plan.paths[1]->end(), deck.back()) != plan.paths[1]->end() &&
          approachesAreDry(confluence, *plan.paths[1], deck),
          "The shared bridge left a wet or disconnected approach at a confluence");

  const std::vector<RoadEdge> edges{{0, 1, 15}, {0, 2, 15}, {0, 3, 15}};
  auto mesh = buildRoadMesh({{{10, 10}, true}, {{30, 10}, true}, {{0, 0}, true}, {{0, 20}, true}}, edges);
  replaceRoadPaths(mesh, edges, {{0, std::nullopt, {}}});
  require(mesh.centerlines[0].empty() && !coveredByStreet({24, 10}, mesh.vertices) &&
          coveredByStreet({4, 4}, mesh.vertices),
          "Removing an impassable road either left a stub or removed a usable branch");
}

void testShoreline() {
  const std::vector<ShoreCell> cells{
      {{0, 10}, {{-10,0},{10,0},{10,20},{-10,20}}, Surface::Land},
      {{20, 10}, {{10,0},{30,0},{30,20},{10,20}}, Surface::Lake},
      {{40, 10}, {{30,0},{50,0},{50,20},{30,20}}, Surface::Lake}};
  const Shoreline shore(cells);
  require(shore.edges(0) == shore.edges(1) && shore.edges(0).size() > 2 && shore.edges(2).empty(),
          "Wet and dry cells did not share the same sampled shoreline");
  require(shore.water()->contains({20, 10}) && shore.water()->contains({40, 10}) &&
          !shore.water()->contains({0, 10}), "Lake footprint does not cover its connected cells");
  require(!shore.lakes().empty() && !shore.banks().empty() &&
          std::any_of(shore.lakes().begin(), shore.lakes().end(), [&](const auto& vertex) {
            return vertex.color != shore.lakes().front().color;
          }), "Lake shading or the land-side blend is missing");
  RiverGeometry river;
  river.addStrip({{{-5,8}}, {{-5,12}}, {{24,8}}, {{24,12}}});
  river.setWaterFootprint(shore.water());
  auto visible = river.drawableVertices();
  shore.blendLakeMouths(visible);
  require(coveredByStreet({0, 10}, visible) && !coveredByStreet({16, 10}, visible) &&
          !coveredByStreet({23, 10}, visible), "Direct drawing leaves a river on top of a lake");
  require(coveredByStreet({16, 10}, shore.lakes()), "The river mouth left a gap in the lake surface");
  require(river.dryFootprint({{{-2,2}, {2,2}, {2,4}, {-2,4}}}) &&
          !river.dryFootprint({{{-2,7}, {2,7}, {2,9}, {-2,9}}}) &&
          !river.dryFootprint({{{18,5}, {22,5}, {22,8}, {18,8}}}),
          "A building footprint was allowed to reach into a lake or split a wide channel bank");
  require(std::any_of(visible.begin(), visible.end(), [&](const auto& vertex) {
            return vertex.color == sf::Color(77, 116, 121);
          }), "The river mouth did not take on the lake's shoreline color");
}

void testTerrainRelief() {
  constexpr int side = 128;
  constexpr int stride = side + 4;
  std::vector<float> heights(stride * side);
  for (int y = 0; y < side; ++y) {
    for (int x = 0; x < side; ++x) {
      const sf::Vector2f offset{static_cast<float>(x - side / 2), static_cast<float>(y - side / 2)};
      const auto dome = std::max(0.f, 1.f - offset.lengthSquared() / (48.f * 48.f));
      heights[y * stride + x] = 0.14f + 0.75f * dome * dome;
    }
  }
  const auto relief = buildTerrainRelief({side, side}, heights.data(), stride);
  const auto sunny = relief.getPixel({48, 48});
  const auto shadow = relief.getPixel({80, 80});
  const auto summit = relief.getPixel({64, 64});
  const auto plain = relief.getPixel({4, 4});
  require(sunny.a < summit.a && summit.a < plain.a && plain.a + 40 < shadow.a &&
          sf::Color(sunny.r, sunny.g, sunny.b) == sf::Color::Black &&
          sf::Color(shadow.r, shadow.g, shadow.b) == sf::Color::Black,
          "Relief tints the terrain or loses the difference between sunny slopes and shadows");

  TerrainCell land, lake, sea;
  land.boundary = {{0, 0}, {8, 0}, {8, 8}, {0, 8}};
  land.land = true;
  land.fill = sf::Color::White;
  lake.boundary = {{8, 0}, {16, 0}, {16, 8}, {8, 8}};
  lake.land = lake.lake = true;
  sea.boundary = {{0, 8}, {8, 8}, {8, 16}, {0, 16}};
  const auto mesh = buildTerrainMesh({land, lake, sea}, false, 0.f, {16.f, 16.f}, 192);
  const auto& vertices = mesh[static_cast<std::size_t>(TerrainLayer::Relief)]
                             [static_cast<std::size_t>(TerrainTexture::None)];
  require(vertices.size() == 6 && std::all_of(vertices.begin(), vertices.end(), [](const auto& vertex) {
            return vertex.position.x <= 8 && vertex.position.y <= 8 && vertex.color.a == 192 &&
                   vertex.texCoords == vertex.position / 16.f;
          }), "Relief is misaligned with the terrain or shades a water cell");
}

void testBiomeTransitions() {
  TerrainCell grass, rock, wood, lake;
  grass.boundary = {{0, 0}, {8, 0}, {8, 8}, {0, 8}};
  grass.fill = {120, 144, 60};
  grass.land = true;
  rock.boundary = {{8, 0}, {16, 0}, {16, 8}, {8, 8}};
  rock.fill = {132, 132, 132};
  rock.land = true;
  wood.boundary = {{8, 8}, {16, 8}, {16, 16}, {8, 16}};
  wood.fill = {36, 102, 60};
  wood.land = true;
  lake.boundary = {{0, 8}, {8, 8}, {8, 16}, {0, 16}};
  lake.fill = sf::Color::Blue;
  lake.land = lake.lake = true;

  const auto flat = buildTerrainMesh({grass, rock, wood, lake}, false, 0.f, {16.f, 16.f}, 255);
  const auto blended = buildTerrainMesh({grass, rock, wood, lake}, false, 0.f, {16.f, 16.f}, 255, true);
  const auto layer = [](const TerrainBatches& mesh, TerrainLayer part) -> const std::vector<sf::Vertex>& {
    return mesh[static_cast<std::size_t>(part)][static_cast<std::size_t>(TerrainTexture::None)];
  };
  const auto colorsAt = [](const std::vector<sf::Vertex>& vertices, sf::Vector2f point) {
    std::vector<sf::Color> colors;
    for (const auto& vertex : vertices) {
      if (vertex.position == point) colors.push_back(vertex.color);
    }
    return colors;
  };
  const auto matches = [](const std::vector<sf::Color>& colors, sf::Color color) {
    return colors.size() >= 2 && std::all_of(colors.begin(), colors.end(), [color](auto value) {
      return value == color;
    });
  };
  const auto& land = layer(blended, TerrainLayer::Land);
  require(colorsAt(layer(flat, TerrainLayer::Land), {8, 4}).empty() &&
          matches(colorsAt(land, {8, 4}), sf::Color(126, 138, 96)) &&
          matches(colorsAt(land, {8, 8}), sf::Color(96, 126, 84)),
          "The shared edge or three-way junction of land biomes has a seam");
  require(matches(colorsAt(land, {4, 4}), grass.fill) &&
          std::abs(area(land) - 192.f) < 0.001f &&
          colorsAt(land, {4, 12}).empty(),
          "The blend changed the cell interiors, opened a gap, or spilled over the lake");
  const auto relief = colorsAt(layer(blended, TerrainLayer::Relief), {8, 4});
  require(!relief.empty() && matches(relief, relief.front()),
          "The relief mask reintroduced a seam at a blended boundary");
}

void testTributaries() {
  constexpr std::size_t width = 17;
  std::vector<DrainageCell> cells;
  std::vector<StreamOutlet> outlets;
  for (std::size_t y = 0; y < width; ++y) {
    for (std::size_t x = 0; x < width; ++x) {
      const auto i = y * width + x;
      DrainageCell cell{{10.f * x, 10.f * y}, 0.24f + 0.032f * std::abs(static_cast<int>(x) - 8), 0.56f, true, {}};
      if (x > 0) cell.neighbors.push_back(i - 1);
      if (x + 1 < width) cell.neighbors.push_back(i + 1);
      if (y > 0) cell.neighbors.push_back(i - width);
      if (y + 1 < width) cell.neighbors.push_back(i + width);
      if (x == 8) outlets.push_back({i, cell.center, true});
      cells.push_back(std::move(cell));
    }
  }
  const auto creeks = buildTributaries(cells, outlets);
  const auto repeated = buildTributaries(cells, outlets);
  require(creeks.size() >= 4 && creeks.size() == repeated.size(), "A wet valley produced too few stable tributaries");
  std::set<std::pair<float, float>> channels;
  for (const auto& outlet : outlets) channels.emplace(outlet.position.x, outlet.position.y);
  for (std::size_t i = 0; i < creeks.size(); ++i) {
    const auto& creek = creeks[i];
    require(creek.path == repeated[i].path && creek.path.size() >= 4 && creek.width < 2.2f && creek.tributary,
            "A tributary was unstable, too short, or wider than a main river");
    const auto mouth = creek.path.back();
    require(channels.count({mouth.x, mouth.y}) == 1, "A tributary did not join the downstream channel");
    for (const auto point : creek.path) channels.emplace(point.x, point.y);
  }

  std::vector<DrainageCell> coastal;
  for (std::size_t i = 0; i < 8; ++i) {
    DrainageCell cell{{10.f * i, 0}, 0.25f + 0.036f * i, 0.60f, true, {}};
    if (i > 0) cell.neighbors.push_back(i - 1);
    if (i < 7) cell.neighbors.push_back(i + 1);
    coastal.push_back(std::move(cell));
  }
  const auto runoff = buildTributaries(coastal, {{0, {-5, 0}, false}});
  require(runoff.size() == 1 && !runoff.front().tributary && runoff.front().path.back() == sf::Vector2f(-5, 0),
          "An independent brook did not reach its shoreline outlet");
}

void testRiverChannelWidths() {
  const std::vector<RiverChannel> channels{
      {{{5, 0}, {10, 0}, {20, 0}, {30, 0}}, 0.22f, 0.45f},
      {{{10, -20}, {10, -10}, {10, 0}}, 0.22f, 2.f},
      {{{0, -20}, {0, -10}, {10, -10}}, 0.22f, 1.8f}};
  const auto width = riverChannelWidths(channels);
  require(std::abs(width[0][0] - 0.22f) < 0.0001f &&
          width[1][1] > width[2].back() && width[0][1] > width[1].back() &&
          width[0].back() >= width[0][1] && width[1].back() >= width[1][1],
          "A receiving channel becomes narrower than its upstream flow");
}

void testVegetation() {
  LocalCellInput cell{{{0,0},{46,0},{46,44},{0,44}}, {22,22}, {}, 4, 17,
                      LocalLandUse::Countryside, 0.8f};
  cell.cover = VegetationCover::Woodland;
  cell.moisture = 0.76f;
  RiverGeometry water;
  water.addStrip({{{32,0}}, {{36,0}}, {{32,45}}, {{36,45}}});
  const std::vector<RoadClearance> roads{{{{0,22},{46,22}}, 1.4f}};
  LocalDetailMesh first, repeated, barren;
  first.features.push_back({4, LocalSite::Farm, 0, {12, 12}, 4.f, {}});
  repeated.features = first.features;
  appendVegetation(first, {cell}, roads, &water);
  appendVegetation(repeated, {cell}, roads, &water);
  require(!first.vegetation.empty() && sameVertices(first.vegetation, repeated.vegetation),
          "Forest vegetation is missing or changes across cache regeneration");
  LocalDetailMesh noTrees, sparseForest, denseForest, thickForest, maximumForest;
  noTrees.features = sparseForest.features = denseForest.features = thickForest.features =
      maximumForest.features = first.features;
  appendVegetation(noTrees, {cell}, roads, &water, 0);
  appendVegetation(sparseForest, {cell}, roads, &water, 50);
  appendVegetation(denseForest, {cell}, roads, &water, 200);
  appendVegetation(thickForest, {cell}, roads, &water, 400);
  appendVegetation(maximumForest, {cell}, roads, &water, 500);
  require(noTrees.vegetation.empty() && !sparseForest.vegetation.empty() &&
          sparseForest.vegetation.size() < first.vegetation.size() &&
          denseForest.vegetation.size() > first.vegetation.size() &&
          sameVertices(first.vegetation, {denseForest.vegetation.begin(),
                                         denseForest.vegetation.begin() + first.vegetation.size()}),
          "Changing density moved existing trees or ignored the requested density");
  require(thickForest.vegetation.size() > denseForest.vegetation.size() &&
          sameVertices(denseForest.vegetation, {thickForest.vegetation.begin(),
                                                thickForest.vegetation.begin() + denseForest.vegetation.size()}) &&
          maximumForest.vegetation.size() > thickForest.vegetation.size(),
          "High density removed existing trees or stopped increasing above 200 percent");
  for (const auto& vertex : maximumForest.vegetation) {
    require(std::abs(vertex.position.y - 22.f) > 1.35f && !water.contains(vertex.position) &&
            (vertex.position - sf::Vector2f(12, 12)).length() >= 3.9f,
            "Vegetation overlaps a road, river, or farmyard");
  }
  LocalDetailMesh meadow;
  meadow.features = first.features;
  cell.cover = VegetationCover::Meadow;
  appendVegetation(meadow, {cell}, roads, &water);
  const auto trees = [](const LocalDetailMesh& mesh) {
    std::set<std::pair<float, float>> crowns;
    for (const auto& vertex : mesh.vegetation) {
      if (vertex.color == sf::Color(95, 133, 70)) crowns.emplace(vertex.position.x, vertex.position.y);
    }
    return crowns.size();
  };
  require(trees(first) >= 60 && trees(first) > 3 * trees(meadow),
          "Woodland lost its dense canopy relative to open terrain");
  require(trees(thickForest) * 10 >= trees(denseForest) * 19,
          "At 400 percent the extra planting pass did not nearly double the forest");
  cell.cover = VegetationCover::None;
  appendVegetation(barren, {cell}, {}, nullptr);
  require(barren.vegetation.empty(), "Barren terrain grew vegetation");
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

std::vector<std::uint8_t> capture(LocalMap& local, sf::RenderTexture& target, std::size_t cell,
                                  bool vegetation = true) {
  const auto x = static_cast<float>(cell % 10) * 10.f;
  const auto y = static_cast<float>(cell / 10) * 10.f;
  const sf::View view(sf::FloatRect({x + 1.f, y + 1.f}, {8.f, 8.f}));
  target.setView(view);
  target.clear(sf::Color::White);
  local.draw(target, view, false, false, 0.f, true, vegetation);
  target.display();
  const auto image = target.getTexture().copyToImage();
  const auto* pixels = image.getPixelsPtr();
  return {pixels, pixels + image.getSize().x * image.getSize().y * 4};
}

void testStreaming() {
  sf::RenderTexture target({64, 64});
  auto original = std::make_unique<TileFixture>(0.0);
  original->cells[57]->biom = biom::FORREST;
  original->cells[57]->humidity = 0.8f;
  LocalMap local;
  local.prepare(original->map);
  const auto trees = capture(local, target, 57);
  const auto bare = capture(local, target, 57, false);
  require(trees != bare && trees == capture(local, target, 57),
          "The vegetation toggle did not hide and restore cached trees");
  local.setVegetationDensity(0);
  require(capture(local, target, 57) == bare, "Zero density did not clear cached vegetation");
  local.setVegetationDensity(200);
  local.draw(target, target.getView(), false, false, 0.f, false);
  local.setVegetationDensity(50);
  {
    LocalMap fresh;
    fresh.setVegetationDensity(50);
    fresh.prepare(original->map);
    const auto sparse = capture(local, target, 57);
    require(sparse != trees && sparse == capture(fresh, target, 57),
            "An old vegetation job overwrote the newly selected density");
  }
  local.setVegetationDensity(MapDensity::normal);
  require(capture(local, target, 57) == trees, "Restoring density changed the original trees");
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

void testReliefColors() {
  TerrainCell woodland, rock;
  woodland.boundary = {{0, 0}, {8, 0}, {8, 8}, {0, 8}};
  woodland.land = true;
  woodland.fill = {54, 100, 74};
  rock.boundary = {{8, 0}, {16, 0}, {16, 8}, {8, 8}};
  rock.land = true;
  rock.fill = {182, 149, 115};

  auto terrain = buildTerrainMesh({woodland, rock}, false, 0.f, {16.f, 8.f}, 255);
  sf::Texture shade;
  require(shade.loadFromImage(sf::Image({1, 1}, sf::Color(0, 0, 0, 90))),
          "Could not upload the relief texture");
  LayersManager layers;
  layers.getLayer("land")->addMesh(std::move(terrain[static_cast<std::size_t>(TerrainLayer::Land)][0]));
  layers.getLayer("relief")->addMesh(std::move(terrain[static_cast<std::size_t>(TerrainLayer::Relief)][0]), &shade);
  sf::RenderTexture frame({16, 8});
  frame.clear();
  layers.draw(frame);
  frame.display();
  const auto image = frame.getTexture().copyToImage();
  const auto testColors = [](sf::Color base, sf::Color lit) {
    const auto factor = static_cast<float>(lit.r) / base.r;
    require(lit.r < base.r && std::abs(lit.g - base.g * factor) < 1.5f &&
            std::abs(lit.b - base.b * factor) < 1.5f, "Shading shifts the terrain color");
    return factor;
  };
  require(testColors(woodland.fill, image.getPixel({4, 4})) >
          testColors(rock.fill, image.getPixel({12, 4})),
          "Dark woodland is shaded as strongly as exposed rock");
}

void testLakePan() {
  const Shoreline shore({
      {{0, 10}, {{-10,0},{10,0},{10,20},{-10,20}}, Surface::Land},
      {{20, 10}, {{10,0},{30,0},{30,20},{10,20}}, Surface::Lake}});
  RiverGeometry river;
  river.addStrip({{{-5,8}, sf::Color::White}, {{-5,12}, sf::Color::White},
                  {{24,8}, sf::Color::White}, {{24,12}, sf::Color::White}});
  river.setWaterFootprint(shore.water());
  LayersManager layers;
  auto* lake = layers.getLayer("lakes");
  lake->addMesh(shore.lakes());
  layers.getLayer("rivers")->addMesh(river.drawableVertices());
  sf::RenderTexture frame({96, 96});
  const auto colorAt = [&](sf::FloatRect bounds, sf::Vector2f point, bool drawRiver, bool useRaster) {
    frame.setView(sf::View(bounds));
    frame.clear();
    const sf::Transform raster;
    if (drawRiver) layers.draw(frame, useRaster ? &raster : nullptr);
    else lake->drawGeometry(frame);
    frame.display();
    return frame.getTexture().copyToImage().getPixel(sf::Vector2u(frame.mapCoordsToPixel(point)));
  };
  for (const bool useRaster : {true, false}) {
    const sf::FloatRect view({useRaster ? -1.f : 3.f, 2.f}, {24, 16});
    require(colorAt(view, {18, 10}, true, useRaster) == colorAt(view, {18, 10}, false, useRaster),
            "The lake changes color when panning over a formerly submerged river segment");
    require(colorAt(view, {6, 10}, true, useRaster) == sf::Color::White,
            "The river disappeared upstream of the lake while panning");
  }
}

int main(int argc, char** argv) {
  try {
    testCrossing();
    testRoadOpacity();
    testTransportDemand();
    testRoadLoops();
    testTravelPaces();
    testWaterTraffic();
    testSeaRoutesAtRiverMouth();
    testWholeTown();
    testCityScale();
    testTownDefenses();
    testRoadsideCamps();
    testSites();
    testFeatureAccess();
    testRuralResources();
    testBridgeGeometry();
    testSharedBridges();
    testBridgeConstructionCost();
    testFords();
    testRoadsAtRiverJunctions();
    testShoreline();
    testTerrainRelief();
    testBiomeTransitions();
    testTributaries();
    testRiverChannelWidths();
    testVegetation();
    if (argc > 1 && std::string_view(argv[1]) == "--streaming") {
      testStreaming();
      testLakePan();
      testReliefColors();
    }
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
