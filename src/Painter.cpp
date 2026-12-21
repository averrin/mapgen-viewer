#include <map>
#include <memory>
#include <vector>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <cstdlib>

#include <SFML/Graphics.hpp>
#include <SFML/Graphics/RenderWindow.hpp>
#include <SFML/System.hpp>
#include <SFML/System/Clock.hpp>
#include <SFML/Window/Event.hpp>

#include "mapgen/Administration.hpp"
#include "mapgen/Biom.hpp"
#include "mapgen/Layers.hpp"
#include "mapgen/MapGenerator.hpp"
#include "mapgen/Painter.hpp"
#include "mapgen/utils.hpp"
#include "mapgen/hslColor.hpp"
#include "mapgen/TerrainMesh.hpp"
#include "mapgen/RoadMesh.hpp"
#include "mapgen/Shoreline.hpp"
#include "mapgen/Tributaries.hpp"

#include <stdexcept>
#include <set>
#include <unordered_map>

namespace fs = std::filesystem;

const std::map<Biom, sf::Color> biomColors = {
    {biom::ABYSS, sf::Color(23, 23, 40)},
    {biom::DEEP, sf::Color(39, 39, 70)},
    {biom::SHALLOW, sf::Color(51, 51, 91)},
    {biom::SHORE, sf::Color(68, 99, 130)},

    {biom::SAND, sf::Color(210, 185, 139)},
    {biom::GRASS, sf::Color(136, 170, 85)},
    {biom::FORREST, sf::Color(51, 119, 85)},
    {biom::ROCK, sf::Color(148, 148, 148)},
    {biom::SNOW, sf::Color(240, 240, 240)},
    {biom::ICE, sf::Color(220, 220, 255)},
    {biom::PRAIRIE, sf::Color(239, 220, 124)},
    {biom::MEADOW, sf::Color(126, 190, 75)},
    {biom::DESERT, sf::Color(244, 164, 96)},
    {biom::CITY, sf::Color(220, 220, 220)},
    {biom::RAIN_FORREST, sf::Color(51, 90, 75)},
    {biom::LAKE, sf::Color(66, 66, 96)},
    {biom::MARK, sf::Color::Red},
    {biom::MARK2, sf::Color::White},
};

const std::map<std::string, sf::Color> stateColors = {
    {"Blue empire", sf::Color(70, 70, 170)},
    {"Red lands", sf::Color(170, 70, 70)},
    {"Jade marches", sf::Color(62, 132, 85)},
    {"Golden reaches", sf::Color(178, 127, 43)},
};

namespace {

std::uint8_t channel(float value) {
  return static_cast<std::uint8_t>(std::clamp(value, 0.f, 255.f));
}

} // namespace

  Painter::Painter(sf::RenderWindow *w, MapGenerator *m, const Administration& divisions,
                   std::string version,
                   const fs::path& assets, float scale)
      : sffont(assets / "font.ttf"), window(w), mapgen(m), administration(divisions),
        watermark(sffont, "Mapgen [" + version + "] by Averrin",
                  static_cast<unsigned>(13.f * scale)), uiScale(scale) {
    watermark.setFillColor(sf::Color::White);
    watermark.setOutlineColor(bgColor);
    watermark.setOutlineThickness(1.f);
    loadImages(assets / "images");
    if (!shader_blur.loadFromFile(assets / "blur.frag", sf::Shader::Type::Fragment)) {
      throw std::runtime_error("Could not load the MapGen water blur shader");
    }
    shader_blur.setUniform("texture", sf::Shader::CurrentTexture);
  }

  void Painter::loadImages(const fs::path& directory) {
    for (const char* name : {"tt", "st", "snow", "pt"}) {
      auto [image, inserted] = images.try_emplace(name, directory / (std::string(name) + ".png"));
      image->second.setSmooth(true);
    }

    const std::pair<LocationType, const char*> icons[] = {
        {CAPITAL, "castle"}, {PORT, "docks"}, {MINE, "mine"},
        {AGRO, "farm"}, {TRADE, "trade"}, {LIGHTHOUSE, "lighthouse"},
        {CAVE, "cave"}, {FORT, "fort"}, {FISHERY, "ship"},
        {FARMSTEAD, "farm"}, {INN, "town"}};
    std::vector<std::pair<LocationType, sf::Image>> tiles;
    sf::Vector2u atlasSize{0, 0};
    for (const auto& [type, name] : icons) {
      sf::Image tile(directory / (std::string(name) + ".png"));
      const auto size = tile.getSize();
      atlasSize.x += size.x + 2;
      atlasSize.y = std::max(atlasSize.y, size.y + 2);
      tiles.emplace_back(type, std::move(tile));
    }
    sf::Image atlas(atlasSize, sf::Color::Transparent);
    unsigned offset = 1;
    for (const auto& [type, tile] : tiles) {
      if (!atlas.copy(tile, {offset, 1})) {
        throw std::runtime_error("Could not assemble the landmark atlas");
      }
      const auto size = tile.getSize();
      iconTiles.emplace(type, sf::IntRect({static_cast<int>(offset), 1}, sf::Vector2i(size)));
      offset += size.x + 2;
    }
    if (!iconAtlas.loadFromImage(atlas)) {
      throw std::runtime_error("Could not load the landmark atlas");
    }
    iconAtlas.setSmooth(false);
  }

  void Painter::resetMap(sf::Vector2u size) {
    camera.resize(window->getSize());
    camera.reset(size);
    window->setView(camera.view());
    inspection.clear();
    reliefReady = false;
    resetRoutes();
  }

  void Painter::resetRoutes() {
    localMap.reset();
    riverGeometry.reset();
    shoreline.reset();
    riverMesh.clear();
    travelTrips.clear();
    travelNodeCount = 0;
    travelers.clear();
    boats.clear();
    waterTrafficReady = false;
    trafficTime = 0.0;
    invalidate();
  }

  void Painter::invalidate() { needUpdate = true; }

  void Painter::setDensity(MapDensity settings) {
    const auto previous = density;
    density = settings;
    if (previous.travelers != density.travelers) {
      localMap.setTravelerDensity(density.travelers);
      populateTravelers();
    }
    if (previous.boats != density.boats) waterTrafficReady = false;
    if (previous.vegetation != density.vegetation) localMap.setVegetationDensity(density.vegetation);
  }

  void Painter::cameraChanged() {
    window->setView(camera.view());
    navigation.restart();
    viewDirty = true;
  }

  void Painter::resizeCamera() {
    camera.resize(window->getSize());
    cameraChanged();
  }

  void Painter::resetCamera() {
    if (camera.resetView()) {
      zoomNavigation.restart();
      cameraChanged();
    }
  }

  void Painter::setDetail(MapDetail level) {
    if (camera.setDetail(level)) {
      zoomNavigation.restart();
      cameraChanged();
    }
  }

  void Painter::pan(sf::Vector2f pixels) {
    if (camera.pan(pixels)) cameraChanged();
  }

  void Painter::zoomAt(float steps, sf::Vector2f pixel) {
    if (camera.zoomAt(steps, pixel)) {
      zoomNavigation.restart();
      cameraChanged();
    }
  }

  void Painter::setInspection(const std::vector<Region*>& regions) {
    inspection.clear();
    const sf::Color fill(245, 220, 130, 58);
    for (auto* region : regions) {
      const auto points = region->getPoints();
      for (std::size_t i = 0; i < points.size(); ++i) {
        inspection.append({sf::Vector2f(*region->site), fill});
        inspection.append({sf::Vector2f(*points[i]), fill});
        inspection.append({sf::Vector2f(*points[(i + 1) % points.size()]), fill});
      }
    }
  }

  void Painter::drawInspection(const Region& anchor) {
    if (verbose || camera.detail() == MapDetail::Local) {
      window->draw(inspection);
    }
    const float radius = 3.f * uiScale * camera.view().getSize().x / window->getSize().x;
    sf::CircleShape marker(radius);
    marker.setOrigin({radius, radius});
    marker.setPosition(sf::Vector2f(*anchor.site));
    marker.setFillColor(sf::Color(255, 215, 130));
    window->draw(marker);
  }

  void Painter::drawRivers() {
    if (!riverGeometry) {
      auto geometry = std::make_shared<RiverGeometry>();
      const auto& map = *mapgen->map;
      std::unordered_map<const Region*, std::size_t> cellIds;
      std::unordered_map<const sf::Vector2<double>*, std::size_t> siteIds;
      for (std::size_t i = 0; i < map.regions.size(); ++i) {
        cellIds.emplace(map.regions[i], i);
        siteIds.emplace(map.regions[i]->site, i);
      }
      const auto renderChannel = [&](const RoadCenterline& path, const std::vector<float>& widths,
                                      unsigned steps) {
        if (path.size() < 2) return;
        sw::Spline line;
        line.setThickness(1.f);
        line.setColor(sf::Color(59, 94, 112));
        for (std::size_t i = 0; i < path.size(); ++i) {
          line.addVertex(i, path[i]);
          line.setThickness(i, widths[i]);
        }
        line.setBezierInterpolation();
        line.setInterpolationSteps(steps);
        line.smoothHandles();
        line.update();
        geometry->addStrip(line.getThickVertices());
      };
      std::vector<RiverChannel> channels;
      std::vector<StreamOutlet> outlets;
      std::vector<bool> riverCells(map.regions.size());
      for (const auto* river : mapgen->map->rivers) {
        if (!river || !river->points || river->points->size() < 2) continue;
        std::vector<sf::Vector2f> path;
        for (const auto* point : *river->points) {
          if (!point) continue;
          const auto position = sf::Vector2f(*point);
          if (path.empty() || path.back() != position) path.push_back(position);
          const auto found = siteIds.find(point);
          if (found != siteIds.end() && !riverCells[found->second]) {
            riverCells[found->second] = true;
            outlets.push_back({found->second, position, true});
          }
        }
        if (path.size() > 1) channels.push_back({std::move(path), 0.f, 6.f});
      }
      std::vector<DrainageCell> drainage;
      drainage.reserve(map.regions.size());
      for (auto* region : map.regions) {
        const auto id = drainage.size();
        DrainageCell cell{sf::Vector2f(*region->site), region->getHeight(region->site), region->humidity,
                          region->megaCluster->isLand && region->biom != biom::LAKE, {}};
        if (cell.land) {
          for (const auto* neighbor : region->neighbors) {
            const auto found = cellIds.find(neighbor);
            if (found != cellIds.end()) cell.neighbors.push_back(found->second);
          }
          std::sort(cell.neighbors.begin(), cell.neighbors.end());
          const auto& coast = shoreline->edges(id);
          if (!riverCells[id] && !coast.empty()) {
            const auto midpoint = [](const LocalSegment& edge) { return (edge.first + edge.second) / 2.f; };
            const auto mouth = std::min_element(coast.begin(), coast.end(), [&](const auto& a, const auto& b) {
              return (midpoint(a) - cell.center).lengthSquared() < (midpoint(b) - cell.center).lengthSquared();
            });
            outlets.push_back({id, midpoint(*mouth), false});
          }
        }
        drainage.push_back(std::move(cell));
      }
      auto streams = buildTributaries(drainage, outlets);
      const auto mainCount = channels.size();
      for (auto& stream : streams) {
        channels.push_back({std::move(stream.path), 0.22f, stream.width});
      }
      const auto widths = riverChannelWidths(channels);
      for (std::size_t i = 0; i < channels.size(); ++i) {
        renderChannel(channels[i].path, widths[i], i < mainCount ? 10 : 6);
      }
      if (std::getenv("MAPGEN_LOCAL_PROFILE")) {
        const auto tributaries = std::count_if(streams.begin(), streams.end(), [](const auto& stream) {
          return stream.tributary;
        });
        std::clog << "Small waterways: " << streams.size() << " (" << tributaries << " tributaries)\n";
      }
      geometry->setWaterFootprint(shoreline->water());
      const auto& terrain = mapgen->heightMap();
      geometry->sampleFordTerrain(terrain.GetConstSlabPtr(), {terrain.GetWidth(), terrain.GetHeight()},
                                  terrain.GetStride());
      riverMesh = geometry->drawableVertices();
      shoreline->blendLakeMouths(riverMesh);
      riverGeometry = std::move(geometry);
      localMap.setRiverGeometry(riverGeometry);
    }
    layers.getLayer("rivers")->addMesh(riverMesh);
  }

  void Painter::drawRoads() {
    using EdgeKey = std::pair<std::size_t, std::size_t>;
    const auto edgeKey = [](std::size_t first, std::size_t second) -> EdgeKey {
      return {std::min(first, second), std::max(first, second)};
    };

    std::unordered_map<const Region*, std::size_t> nodeIndex;
    std::map<EdgeKey, std::size_t> edgeIndex;
    std::vector<const Region*> nodes;
    std::vector<RoadEdge> edges;
    std::vector<const Road*> visibleRoutes;
    const auto& map = *mapgen->map;
    const bool modeled = !map.transportDemand.empty();
    const auto fallback = modeled ? TransportDemand{} : TransportDemand::countRoutes(map);
    const auto& transport = modeled ? map.transportDemand : fallback;
    const auto addNode = [&](const Region* region) {
      const auto [entry, inserted] = nodeIndex.try_emplace(region, nodes.size());
      if (inserted) {
        nodes.push_back(region);
      }
      return entry->second;
    };

    const bool world = camera.detail() == MapDetail::World;
    const auto major = [](const City* city) {
      return city && (city->isCapital || city->type == PORT);
    };
    for (const auto& entry : map.roadMap) {
      const auto* route = entry.second;
      if (!route || route->regions.size() < 2 || (!showSeaRoutes && route->seaPath)) continue;
      const auto& regions = route->regions;
      if (world && !route->seaPath &&
          (!major(regions.front()->city) || !major(regions.back()->city))) continue;

      visibleRoutes.push_back(route);
      auto previous = addNode(regions.front());
      for (std::size_t i = 1; i < regions.size(); ++i) {
        const auto next = addNode(regions[i]);
        const auto key = edgeKey(previous, next);
        if (edgeIndex.try_emplace(key, edges.size()).second) {
          edges.push_back({key.first, key.second, transport.edgeLoad(*nodes[key.first], *nodes[key.second])});
        }
        previous = next;
      }
    }

    struct RouteSegments {
      std::size_t first;
      std::optional<std::size_t> second;
    };
    const auto dryLand = [](const Region* region) {
      return region->megaCluster->isLand && region->biom != biom::LAKE;
    };
    RoadGraph graph;
    std::vector<RouteSegments> segments;
    segments.reserve(edges.size());
    const bool local = camera.showsLocalDetail();
    std::vector<sf::Vector2f> directions(nodes.size());
    std::map<std::size_t, sf::Vector2f> dryAnchors;
    if (local && riverGeometry) {
      for (const auto& edge : edges) {
        if (!dryLand(nodes[edge.first]) || !dryLand(nodes[edge.second])) continue;
        const auto delta = sf::Vector2f(*nodes[edge.second]->site - *nodes[edge.first]->site);
        if (delta.lengthSquared() < 0.0001f) continue;
        const auto bias = delta.normalized() * std::sqrt(1.f + static_cast<float>(edge.traffic));
        directions[edge.first] += bias;
        directions[edge.second] -= bias;
      }
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      const auto* region = nodes[i];
      const auto id = local ? localMap.anchor(*region) : RoadPointId{RoadPointKind::Anchor, i};
      const auto position = sf::Vector2f(*region->site);
      const auto anchor = local && riverGeometry && dryLand(region)
          ? riverGeometry->roadAnchor(position, position + directions[i]) : position;
      if (anchor != position) dryAnchors.emplace(id.first, anchor);
      graph.addNode(id, {anchor, dryLand(region)});
    }
    for (const auto& edge : edges) {
      const auto* crossing = local ? localMap.crossing(*nodes[edge.first], *nodes[edge.second]) : nullptr;
      if (crossing) {
        const auto via = graph.addNode(crossing->id, {crossing->position, true});
        segments.push_back({graph.addEdge(edge.first, via, edge.traffic),
                            graph.addEdge(via, edge.second, edge.traffic)});
      } else {
        segments.push_back({graph.addEdge(edge.first, edge.second, edge.traffic), std::nullopt});
      }
    }

    auto mesh = buildRoadMesh(graph.nodes(), graph.edges());
    if (local && riverGeometry) {
      std::vector<RiverRoad> riverRoads(segments.size());
      for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto& segment = segments[i];
        const auto& edge = edges[i];
        if (!graph.nodes()[edge.first].land || !graph.nodes()[edge.second].land) continue;
        const auto& first = mesh.centerlines[segment.first];
        std::vector<sf::Vector2f> path(first.begin(), first.end());
        if (segment.second) {
          const auto& second = mesh.centerlines[*segment.second];
          path.insert(path.end(), second.begin() + 1, second.end());
        }
        const auto parent = std::min(localMap.anchor(*nodes[edge.first]).first,
                                     localMap.anchor(*nodes[edge.second]).first);
        riverRoads[i] = {std::move(path), edge.traffic, landRoadRadius(edge), parent};
      }
      auto plan = riverGeometry->planRoads(riverRoads);
      std::vector<RoadPathEdit> edits;
      for (std::size_t i = 0; i < segments.size(); ++i) {
        if (plan.paths[i]) edits.push_back({segments[i].first, segments[i].second, std::move(*plan.paths[i])});
      }
      replaceRoadPaths(mesh, graph.edges(), std::move(edits));
      riverGeometry->clipRoads(mesh.vertices);
      std::map<std::size_t, std::size_t> ordinals;
      std::vector<LocalFeature> features;
      for (const auto& crossing : plan.crossings) {
        appendCrossing(mesh.vertices, features, crossing, ordinals[crossing.parent]++);
      }
      std::vector<RoadClearance> mainRoads;
      for (std::size_t i = 0; i < graph.edges().size(); ++i) {
        const auto& edge = graph.edges()[i];
        if (!graph.nodes()[edge.first].land && !graph.nodes()[edge.second].land) continue;
        const auto radius = landRoadRadius(edge) + 0.18f;
        const auto& path = mesh.centerlines[i];
        for (std::size_t j = 1; j < path.size(); ++j) {
          mainRoads.push_back({{path[j - 1], path[j]}, radius});
        }
      }
      localMap.setArterialCrossings(std::move(features), std::move(plan.crossings), std::move(dryAnchors),
                                  std::move(mainRoads));
    }
    auto roadLayer = layers.getLayer("roads");
    roadLayer->addMesh(std::move(mesh.vertices));
    roadLayer->addMesh(std::move(mesh.seaVertices));

    travelTrips.clear();
    travelers.clear();
    travelNodeCount = nodes.size();
    if (world) return;
    for (const auto* route : visibleRoutes) {
      const auto& regions = route->regions;
      const auto* first = regions.front();
      const auto* last = regions.back();
      if (route->seaPath || !first->city || !last->city || first == last ||
          !std::all_of(regions.begin(), regions.end(), dryLand)) continue;
      auto demand = transport.between(*first, *last);
      if (modeled && demand.total() == 0.f) continue;

      std::vector<sf::Vector2f> path{graph.nodes()[nodeIndex.at(first)].position};
      const auto append = [&](std::size_t segment, bool forward) {
        const auto& line = mesh.centerlines[segment];
        if (line.size() < 2) return false;
        if (forward) path.insert(path.end(), line.begin() + 1, line.end());
        else path.insert(path.end(), line.rbegin() + 1, line.rend());
        return true;
      };
      bool connected = true;
      float traffic = 0.f;
      auto previous = nodeIndex.at(first);
      for (std::size_t i = 1; i < regions.size(); ++i) {
        const auto next = nodeIndex.at(regions[i]);
        const auto key = edgeKey(previous, next);
        const auto index = edgeIndex.at(key);
        const auto& segment = segments[index];
        if (!modeled) traffic += edges[index].traffic;
        if (previous == key.first) {
          connected = append(segment.first, true) && (!segment.second || append(*segment.second, true));
        } else {
          connected = (!segment.second || append(*segment.second, false)) && append(segment.first, false);
        }
        if (!connected) break;
        previous = next;
      }
      if (!connected) continue;
      const auto from = std::pair{first->site->x, first->site->y};
      const auto to = std::pair{last->site->x, last->site->y};
      if (to < from) std::reverse(path.begin(), path.end());
      const auto journey = std::make_shared<TravelPath>(path);
      if (journey->length() < 18.f) continue;
      if (!modeled) {
        const auto average = traffic / static_cast<float>(regions.size() - 1);
        demand = {0.6f + average * 0.18f, 0.2f + average * 0.10f};
      }
      const auto a = trafficSeed(sf::Vector2f(*first->site));
      const auto b = trafficSeed(sf::Vector2f(*last->site));
      const auto seed = to < from ? b ^ (a * 2246822519u) : a ^ (b * 2246822519u);
      travelTrips.push_back({edgeKey(nodeIndex.at(first), nodeIndex.at(last)), journey, demand, seed});
    }

    std::sort(travelTrips.begin(), travelTrips.end(), [](const TravelTrip& a, const TravelTrip& b) {
      return std::pair{a.demand.total(), a.seed} > std::pair{b.demand.total(), b.seed};
    });
    std::set<EdgeKey> served;
    travelTrips.erase(std::remove_if(travelTrips.begin(), travelTrips.end(), [&](const TravelTrip& trip) {
      return !served.insert(trip.ends).second;
    }), travelTrips.end());
    populateTravelers();
  }

  void Painter::populateTravelers() {
    travelers.clear();
    if (travelTrips.empty()) return;
    const auto base = std::clamp(mapgen->map->cities.size() * 3, std::size_t{12}, std::size_t{144});
    const auto budget = landTravelerCount(static_cast<unsigned>(base), density.travelers);
    const auto townLimit = landTravelerCount(9, density.travelers);
    const auto routeLimit = landTravelerCount(5, density.travelers);
    const auto trafficScale = landTrafficScale(density.travelers);
    travelers.reserve(budget * 2);
    // Give each eligible route a departure before adding more on the busy ones.
    const auto populate = [&](bool pedestrians) {
      std::vector<const TravelTrip*> trips;
      for (const auto& trip : travelTrips) trips.push_back(&trip);
      const auto volume = [pedestrians](const TravelTrip& trip) {
        return pedestrians ? trip.demand.passengers : trip.demand.freight + 0.25f * trip.demand.passengers;
      };
      std::stable_sort(trips.begin(), trips.end(), [&](const auto* a, const auto* b) {
        return volume(*a) > volume(*b);
      });
      std::vector<unsigned> departures(travelNodeCount);
      const auto limit = travelers.size() + budget;
      for (unsigned ordinal = 0; ordinal < routeLimit; ++ordinal) {
        for (const auto* item : trips) {
          const auto& trip = *item;
          if (travelers.size() == limit) return;
          const auto [first, last] = trip.ends;
          if (departures[first] >= townLimit || departures[last] >= townLimit) continue;
          const auto slots = 2.f * std::sqrt(volume(trip));
          if (ordinal + 1 > slots * trafficScale) continue;
          const auto seed = trip.seed + ordinal * 0x9e3779b9u + (pedestrians ? 0x85ebca6bu : 0u);
          const float freightShare = trip.demand.freight / trip.demand.total();
          const auto kind = pedestrians ? TravelKind::Pedestrian :
                            seed % 100u < freightShare * 100.f ?
                            TravelKind::Caravan : TravelKind::Courier;
          travelers.emplace_back(trip.path, kind, seed);
          ++departures[first];
          ++departures[last];
        }
      }
    };
    populate(false);
    const auto regionalTravelers = travelers.size();
    populate(true);
    if (std::getenv("MAPGEN_LOCAL_PROFILE")) {
      std::clog << "Land travelers: " << travelers.size() << " (" << regionalTravelers
                << " regional, " << travelers.size() - regionalTravelers << " local only)\n";
    }
  }

  void Painter::buildWaterTraffic() {
    if (!shoreline || waterTrafficReady || camera.detail() == MapDetail::World) return;
    waterTrafficReady = true;
    boats.clear();
    if (density.boats == 0) return;
    const auto shipLimit = densityCount(18, density.boats);
    const auto fishingLimit = densityCount(24, density.boats);
    const auto portLimit = std::max(1u, densityCount(3, density.boats));
    const auto water = shoreline->water();
    using Coordinates = std::pair<double, double>;
    using Ports = std::pair<Coordinates, Coordinates>;
    struct Voyage {
      RoadCenterline path;
      float freight;
    };
    std::map<Ports, Voyage> voyages;
    for (const auto& [key, route] : mapgen->map->roadMap) {
      if (!route || !route->seaPath || route->regions.size() < 3) continue;
      auto regions = route->regions;
      Coordinates first{regions.front()->site->x, regions.front()->site->y};
      Coordinates last{regions.back()->site->x, regions.back()->site->y};
      if (last < first) {
        std::swap(first, last);
        std::reverse(regions.begin(), regions.end());
      }
      auto path = shippingPath(regions, *water);
      if (path.size() >= 2 && !voyages.count({first, last})) {
        const auto demand = mapgen->map->transportDemand.between(*regions.front(), *regions.back());
        voyages.emplace(Ports{first, last}, Voyage{std::move(path), demand.freight});
      }
    }
    std::vector<std::tuple<float, std::uint32_t, Ports>> order;
    for (const auto& [ports, voyage] : voyages) {
      const auto seed = trafficSeed(voyage.path.front()) ^ (trafficSeed(voyage.path.back()) * 2654435761u);
      order.emplace_back(-voyage.freight, seed, ports);
    }
    std::sort(order.begin(), order.end());
    std::map<Coordinates, unsigned> departures;
    for (const auto& [freight, seed, ports] : order) {
      if (boats.size() >= shipLimit) break;
      if (departures[ports.first] >= portLimit || departures[ports.second] >= portLimit) continue;
      auto path = std::make_shared<TravelPath>(voyages.at(ports).path);
      if (path->length() < 12.f) continue;
      boats.emplace_back(std::move(path), TravelKind::MerchantShip, seed);
      ++departures[ports.first];
      ++departures[ports.second];
    }

    std::vector<const City*> harbors;
    for (const auto* city : mapgen->map->cities) {
      if (city->type == FISHERY || city->type == PORT) harbors.push_back(city);
    }
    std::sort(harbors.begin(), harbors.end(), [](const Location* a, const Location* b) {
      const auto order = [](const Location* site) {
        return std::pair{site->type != FISHERY, trafficSeed(sf::Vector2f(*site->region->site))};
      };
      return order(a) < order(b);
    });
    std::vector<sf::Vector2f> fishingGrounds;
    for (const auto* harbor : harbors) {
      if (fishingGrounds.size() >= fishingLimit) break;
      const auto path = fishingPath(*harbor->region, *water);
      if (path.empty() || std::any_of(fishingGrounds.begin(), fishingGrounds.end(), [&](sf::Vector2f point) {
            return (point - path.back()).lengthSquared() < 48.f * 48.f;
          })) continue;
      boats.emplace_back(std::make_shared<TravelPath>(path), TravelKind::FishingBoat,
                         trafficSeed(sf::Vector2f(*harbor->region->site)));
      fishingGrounds.push_back(path.back());
    }
    if (std::getenv("MAPGEN_LOCAL_PROFILE")) {
      std::clog << "Water traffic: " << boats.size() - fishingGrounds.size() << " merchant ships, "
                << fishingGrounds.size() << " fishing boats\n";
    }
  }

  bool Painter::visible(sf::Vector2f pixel, float padding) const {
    const auto size = sf::Vector2f(window->getSize());
    return pixel.x >= -padding && pixel.y >= -padding &&
           pixel.x < size.x + padding && pixel.y < size.y + padding;
  }

  std::optional<LocalFeature> Painter::localFeatureAt(sf::Vector2f position) const {
    return camera.showsLocalDetail() ? localMap.featureAt(position, roads) : std::nullopt;
  }

  void Painter::prepareAnnotations() {
    landmarks.clear();
    const auto& map = *mapgen->map;
    for (const auto* region : map.regions) {
      if (!region->location) continue;
      const auto type = region->city && region->city->isCapital ? CAPITAL : region->location->type;
      const auto tile = iconTiles.find(type);
      if (tile != iconTiles.end()) {
        landmarks.push_back({sf::Vector2f(*region->site), tile->second,
                             type == CAPITAL || type == PORT,
                             type == FARMSTEAD || type == INN});
      }
    }
    iconVertices.reserve(landmarks.size() * 6);

    cityLabels.clear();
    cityLabels.reserve(map.cities.size());
    const bool local = camera.showsLocalDetail();
    for (const auto* city : map.cities) {
      const float size = local && !city->isCapital ? 9.f : 11.f;
      sf::Text label(sffont, city->name, static_cast<unsigned>(size * uiScale));
      label.setFillColor(sf::Color(255, 255, 220));

      sf::RectangleShape background({label.getLocalBounds().size.x + 8.f * uiScale,
                                     (size + 7.f) * uiScale});
      background.setFillColor(sf::Color(50, 30, 22, local ? 151 : 200));
      const auto color = city->region->state ? stateColors.find(city->region->state->name)
                                            : stateColors.end();
      background.setOutlineColor(states && color != stateColors.end()
          ? color->second : sf::Color(200, 200, 180, 180));
      background.setOutlineThickness(1.f);
      cityLabels.push_back({sf::Vector2f(*city->region->site), std::move(label),
                            std::move(background), city->isCapital, city->population});
    }
    if (local) {
      std::stable_sort(cityLabels.begin(), cityLabels.end(), [](const auto& a, const auto& b) {
        return std::tie(a.capital, a.population) > std::tie(b.capital, b.population);
      });
    }
  }

  void Painter::drawLabels() {
    const bool local = camera.showsLocalDetail();
    std::vector<sf::FloatRect> occupied;
    const auto overlaps = [&](const auto& bounds) {
      return std::any_of(occupied.begin(), occupied.end(),
                         [&](const auto& other) { return bounds.findIntersection(other).has_value(); });
    };
    for (auto& city : cityLabels) {
      if (camera.detail() == MapDetail::World && !city.capital) continue;
      const sf::Vector2f pixel(window->mapCoordsToPixel(city.position, camera.view()));
      if (!visible(pixel, 64.f * uiScale)) continue;
      city.text.setPosition(pixel + sf::Vector2f(0.f, 10.f) * uiScale);
      city.background.setPosition(pixel + sf::Vector2f(-4.f, 7.f) * uiScale);
      if (local) {
        const auto bounds = city.background.getGlobalBounds();
        if (overlaps(bounds)) continue;
        occupied.push_back(bounds);
      }
      window->draw(city.background);
      window->draw(city.text);
    }

    const float labelSize = local ? 10.f : camera.showsProvinces() ? 13.f : 17.f;
    for (const auto& [name, position] : politicalLabels) {
      const sf::Vector2f pixel(window->mapCoordsToPixel(position, camera.view()));
      if (!visible(pixel, 60.f * uiScale)) continue;
      sf::Text label(sffont, name, static_cast<unsigned>(labelSize * uiScale));
      label.setFillColor(sf::Color(255, 240, 197, local ? 180 : 255));
      label.setOutlineColor(bgColor);
      label.setOutlineThickness(2.f);
      const auto bounds = label.getLocalBounds();
      label.setOrigin(bounds.position + bounds.size / 2.f);
      label.setPosition(pixel);
      const auto screenBounds = label.getGlobalBounds();
      if (overlaps(screenBounds)) continue;
      occupied.push_back(screenBounds);
      window->draw(label);
    }
  }

  void Painter::rebuildLayers() {
    layers.clear();

    auto* water = layers.getLayer("water");
    water->shader = blur ? &shader_blur : nullptr;
    layers.getLayer("landBorder")->enabled = blur;
    layers.getLayer("land");
    layers.getLayer("forrest")->enabled = useTextures;
    layers.getLayer("lakes");
    layers.getLayer("stateAreas")->enabled = areas || camera.detail() == MapDetail::World ||
                                              (camera.showsProvinces() && provinceColors);
    layers.getLayer("urban")->enabled = camera.detail() != MapDetail::World;
    layers.getLayer("relief")->enabled = relief;
    layers.getLayer("shoreDetail");
    layers.getLayer("rivers");

    layers.getLayer("roads")->enabled = roads;
    layers.getLayer("heights")->enabled = heights;
    layers.getLayer("temp")->enabled = temp;
    layers.getLayer("hum")->enabled = hum;
    layers.getLayer("provinceBorders")->enabled = camera.showsProvinces();
    layers.getLayer("borders")->enabled = states;
    layers.getLayer("wind")->enabled = wind;

    drawTerrain();
    drawRivers();
    if (camera.showsProvinces()) drawProvinceBorders();
    if (roads || camera.showsLocalDetail()) drawRoads();
    if (states) drawBorders();
    if (wind) drawWind();
    prepareAnnotations();

    politicalLabels.clear();
    if (camera.showsProvinces()) {
      std::vector<const Province*> labeled;
      for (const auto& province : administration.provinces()) {
        if (province.regions.size() >= 12) labeled.push_back(&province);
      }
      std::stable_sort(labeled.begin(), labeled.end(), [](const Province* a, const Province* b) {
        return a->regions.size() > b->regions.size();
      });
      for (const auto* province : labeled) {
        politicalLabels.emplace_back(province->name, province->labelPosition);
      }
    }
    if (camera.detail() == MapDetail::World && states) {
      struct CountryLabel {
        sf::Vector2f center;
        std::vector<sf::Vector2f> sites;
      };
      std::map<const State*, CountryLabel> centers;
      for (const auto* region : mapgen->map->regions) {
        if (!region->state || !region->megaCluster->isLand || region->biom == biom::LAKE) continue;
        auto& country = centers[region->state];
        const auto position = sf::Vector2f(*region->site);
        country.center += position;
        country.sites.push_back(position);
      }
      for (const auto& [state, country] : centers) {
        const auto center = country.center / static_cast<float>(country.sites.size());
        const auto position = std::min_element(country.sites.begin(), country.sites.end(),
            [center](auto a, auto b) {
              return (a - center).lengthSquared() < (b - center).lengthSquared();
            });
        politicalLabels.emplace_back(state->name, *position);
      }
    }
  }

  void Painter::drawMap(bool refreshView) {
    const auto size = window->getSize();
    if (size.x == 0 || size.y == 0) return;

    constexpr float overscan = 1.12f;
    const auto limit = sf::Texture::getMaximumSize();
    const sf::Vector2u pixels{
        std::min(limit, static_cast<unsigned>(std::ceil(size.x * overscan))),
        std::min(limit, static_cast<unsigned>(std::ceil(size.y * overscan)))};
    const auto& view = camera.view();
    const bool settled = !viewDirty || navigation.getElapsedTime() > sf::milliseconds(130);
    const bool zoomSettled = zoomNavigation.getElapsedTime() > sf::milliseconds(130);
    const bool detailChanged = detailBuilt != camera.detail() ||
                               provinceLayersBuilt != camera.showsProvinces() ||
                               detailedRoadsBuilt != camera.showsLocalDetail();

    if (needUpdate || (detailChanged && (zoomSettled || refreshView))) {
      const auto started = std::chrono::steady_clock::now();
      rebuildLayers();
      detailBuilt = camera.detail();
      provinceLayersBuilt = camera.showsProvinces();
      detailedRoadsBuilt = camera.showsLocalDetail();
      needUpdate = false;
      rasterDirty = true;
      static const bool profile = std::getenv("MAPGEN_LOCAL_PROFILE") != nullptr;
      if (profile) {
        std::clog << "Base layers ms="
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
                  << '\n';
      }
    }

    if ((rasterSize != pixels || rasterDirty || viewDirty) &&
        (rasterSize.x == 0 || settled || refreshView)) {
      const auto start = std::chrono::steady_clock::now();
      auto nextView = view;
      nextView.setSize({view.getSize().x * pixels.x / size.x,
                        view.getSize().y * pixels.y / size.y});
      shader_blur.setUniform("blur_step", sf::Glsl::Vec2(
          5.f * uiScale / pixels.x, 5.f * uiScale / pixels.y));
      if (!layers.prepareEffects(pixels, nextView)) return;

      rasterSize = pixels;
      rasterView = nextView;
      if (useCacheMap) {
        if (cachedMap.getSize() != pixels) {
          sf::ContextSettings settings;
          settings.antiAliasingLevel = std::min(4u, sf::RenderTexture::getMaximumAntiAliasingLevel());
          if (!cachedMap.resize(pixels, settings) && !cachedMap.resize(pixels)) return;
        }
        cachedMap.setSmooth(true);
        cachedMap.setView(rasterView);
        cachedMap.clear(bgColor);
        sf::Transform effectPosition;
        effectPosition.translate(rasterView.getCenter() - rasterView.getSize() / 2.f);
        effectPosition.scale({rasterView.getSize().x / rasterSize.x,
                              rasterView.getSize().y / rasterSize.y});
        layers.draw(cachedMap, &effectPosition);
        cachedMap.display();
      }
      rasterDirty = false;
      viewDirty = false;
      const std::chrono::duration<double, std::milli> elapsed =
          std::chrono::steady_clock::now() - start;
      std::cout << "Map rendered at " << size.x << "×" << size.y
                << " in " << elapsed.count() << " ms" << std::endl;
    }

    const auto* cachedTexture = useCacheMap && !rasterDirty && rasterSize.x > 0
        ? &cachedMap.getTexture() : nullptr;
    const auto topLeft = view.getCenter() - view.getSize() / 2.f;
    const auto bottomRight = view.getCenter() + view.getSize() / 2.f;
    const auto rasterTop = rasterView.getCenter() - rasterView.getSize() / 2.f;
    const auto rasterBottom = rasterView.getCenter() + rasterView.getSize() / 2.f;
    const bool covered = !rasterDirty && rasterSize.x > 0 &&
                         topLeft.x >= rasterTop.x && topLeft.y >= rasterTop.y &&
                         bottomRight.x <= rasterBottom.x && bottomRight.y <= rasterBottom.y;
    if (!covered) {
      // Draw the current meshes while the camera is outside the cached pixels.
      layers.draw(*window);
      return;
    }

    sf::Transform effectPosition;
    effectPosition.translate(rasterTop);
    effectPosition.scale({rasterView.getSize().x / rasterSize.x,
                          rasterView.getSize().y / rasterSize.y});
    if (cachedTexture) {
      sf::RenderStates states(effectPosition);
      states.blendMode = sf::BlendNone;
      window->draw(sf::Sprite(*cachedTexture), states);
    } else {
      layers.draw(*window, &effectPosition);
    }
  }

  void Painter::drawProvinceBorders() {
    std::vector<sf::Vertex> lines;
    const auto& borders = administration.provinceBorders();
    lines.reserve(borders.size() * 2);
    const sf::Color color(241, 220, 164, 215);
    for (const auto& [first, second] : borders) {
      lines.push_back({first, color});
      lines.push_back({second, color});
    }
    layers.getLayer("provinceBorders")->addMesh(std::move(lines), nullptr, sf::PrimitiveType::Lines);
  }

  void Painter::drawBorders() {
    std::vector<sf::Vertex> triangles;
    const auto& borders = administration.countryBorders();
    triangles.reserve(borders.size() * 6);
    const sf::Color color(251, 224, 172);
    constexpr float halfWidth = 0.85f;
    for (const auto& [first, second] : borders) {
      const auto delta = second - first;
      const auto length = delta.length();
      if (length == 0.f) continue;
      const auto cap = delta * (halfWidth / length);
      const sf::Vector2f normal{-cap.y, cap.x};
      const sf::Vertex a{first - cap + normal, color};
      const sf::Vertex b{first - cap - normal, color};
      const sf::Vertex c{second + cap - normal, color};
      const sf::Vertex d{second + cap + normal, color};
      triangles.insert(triangles.end(), {a, b, c, a, c, d});
    }
    layers.getLayer("borders")->addMesh(std::move(triangles));
  }

  void Painter::drawMark() {
    const auto size = sf::Vector2f(window->getSize());
    const auto bounds = watermark.getLocalBounds();
    watermark.setPosition(size - bounds.position - bounds.size - sf::Vector2f(10.f, 10.f) * uiScale);
    window->draw(watermark);
  }

  void Painter::drawObjects(const std::vector<sf::ConvexShape>& op) {
    for (const auto& obj : op) {
      window->draw(obj);
    }
  }

  void Painter::drawLocations() {
    iconVertices.clear();
    for (const auto& icon : landmarks) {
      if (camera.detail() == MapDetail::World && !icon.major) continue;
      if (icon.roadside && !camera.showsProvinces()) continue;
      const sf::Vector2f pixel(window->mapCoordsToPixel(icon.position, camera.view()));
      if (!visible(pixel, 20.f * uiScale)) continue;

      const float scale = uiScale * (icon.roadside ? 0.75f : 1.f) *
                          (camera.showsLocalDetail() ? 0.81f : 1.f);
      const sf::Vector2f size{std::round(icon.tile.size.x * scale),
                              std::round(icon.tile.size.y * scale)};
      const sf::Vector2f top{std::round(pixel.x - size.x / 2.f),
                             std::round(pixel.y - size.y / 2.f)};
      const sf::Vector2f uv(icon.tile.position);
      const sf::Vector2f texSize(icon.tile.size);
      const sf::Vertex a{top, sf::Color::White, uv};
      const sf::Vertex b{{top.x + size.x, top.y}, sf::Color::White, {uv.x + texSize.x, uv.y}};
      const sf::Vertex c{top + size, sf::Color::White, uv + texSize};
      const sf::Vertex d{{top.x, top.y + size.y}, sf::Color::White, {uv.x, uv.y + texSize.y}};
      iconVertices.insert(iconVertices.end(), {a, b, c, a, c, d});
    }
    if (!iconVertices.empty()) {
      window->draw(iconVertices.data(), iconVertices.size(), sf::PrimitiveType::Triangles, &iconAtlas);
    }
  }

  void Painter::drawWind() {
    std::vector<sf::Vertex> lines;
    const auto& weather = *mapgen->weather;
    for (auto* region : mapgen->map->regions) {
      if (!region->cluster->isLand) continue;
      const auto* target =
          region->getRegionWithDirection(weather.windAngle, weather.windForce);
      if (!target) continue;
      lines.push_back({sf::Vector2f(*region->site), sf::Color::Green});
      lines.push_back({sf::Vector2f(*target->site), sf::Color::Red});
    }
    layers.getLayer("wind")->addMesh(std::move(lines), nullptr, sf::PrimitiveType::Lines);
  }

  void Painter::drawTerrain() {
    if (!shoreline) {
      std::vector<ShoreCell> shoreCells;
      shoreCells.reserve(mapgen->map->regions.size());
      for (auto* region : mapgen->map->regions) {
        const auto surface = region->biom == biom::LAKE ? Surface::Lake :
                             region->megaCluster->isLand ? Surface::Land : Surface::Sea;
        ShoreCell cell{sf::Vector2f(*region->site), {}, surface};
        for (const auto* point : region->getPoints()) cell.boundary.emplace_back(*point);
        shoreCells.push_back(std::move(cell));
      }
      shoreline = std::make_shared<Shoreline>(std::move(shoreCells));
      localMap.setShoreline(shoreline);
    }
    std::vector<TerrainCell> cells;
    cells.reserve(mapgen->map->regions.size());
    const bool local = camera.detail() == MapDetail::Local;
    const bool world = camera.detail() == MapDetail::World;
    const bool blendBiomes = camera.showsLocalDetail() && !minerals;
    const bool provinces = camera.showsProvinces();
    const std::array provinceTints{
        sf::Color(205, 168, 106, 109), sf::Color(63, 90, 114, 110),
        sf::Color(168, 111, 92, 113), sf::Color(89, 134, 121, 104),
        sf::Color(105, 76, 124, 109), sf::Color(185, 185, 109, 109)};
    for (auto* region : mapgen->map->regions) {
      TerrainCell cell;
      cell.boundary = shoreline->boundary(cells.size());
      if (!shoreline->edges(cells.size()).empty()) cell.shorelineCenter = sf::Vector2f(*region->site);

      const auto& biome = region->biom;
      const auto palette = biomColors.find(biome);
      const auto base = palette == biomColors.end() ? sf::Color::White : palette->second;
      auto blended = base;
      cell.land = region->megaCluster->isLand;
      cell.lake = biome == biom::LAKE;
      cell.coast = blur && cell.land && region->isCoast();
      const float height = region->getHeight(region->site);
      if (region->border && !cell.land) {
        unsigned red = base.r, green = base.g, blue = base.b, count = 1;
        for (const auto* neighbor : region->neighbors) {
          if (neighbor->megaCluster->isLand) continue;
          const auto it = biomColors.find(neighbor->biom);
          if (it == biomColors.end()) continue;
          red += it->second.r;
          green += it->second.g;
          blue += it->second.b;
          ++count;
        }
        blended = sf::Color(red / count, green / count, blue / count);
      }

      auto hsl = TurnToHSL(blended);
      if (cell.land) {
        hsl.Luminance = std::clamp(hsl.Luminance - 20.0 + lumDelta * height, 0.0, 100.0);
      }
      if (hueDelta > 0) {
        const auto x = static_cast<unsigned>(region->site->x * 32.0);
        const auto y = static_cast<unsigned>(region->site->y * 32.0);
        const auto variation = (x * 73856093u) ^ (y * 19349663u);
        hsl.Hue += static_cast<int>(variation % (2u * hueDelta)) - hueDelta;
      }
      cell.fill = hsl.TurnToRGB();
      if (minerals && (cell.land || !blur)) {
        const auto green = channel(255.f * region->minerals / 1.2f);
        cell.fill = sf::Color(green / 3, green, base.b / 3);
      }
      if (blur && cell.land) {
        auto shade = TurnToHSL(base);
        shade.Luminance -= 20;
        cell.coastShade = shade.TurnToRGB();
        cell.coastShade.a = 180;
      }
      if ((edges || (local && cell.land && !cell.shorelineCenter)) && !cell.lake) {
        cell.outline = edges ? 1.f : blendBiomes ? 0.2f : 0.3f;
        cell.outlineColor = edges ? sf::Color(100, 100, 100) : sf::Color(35, 40, 35, blendBiomes ? 78 : 145);
      }
      if (useTextures) {
        if (biome == biom::FORREST || biome == biom::RAIN_FORREST) {
          cell.texture = TerrainTexture::Forest;
          cell.elevation = -static_cast<float>(forrestBorderHeight);
        } else if (biome == biom::SAND || biome == biom::DESERT) {
          cell.texture = TerrainTexture::Sand;
        } else if (biome == biom::GRASS || biome == biom::MEADOW ||
                   biome == biom::ICE || biome == biom::SNOW) {
          cell.texture = TerrainTexture::Snow;
        } else if (biome == biom::PRAIRIE) {
          cell.texture = TerrainTexture::Prairie;
        }
      }

      if (cell.land && !cell.lake && region->state) {
        if (const auto* province = provinces && provinceColors ? administration.provinceFor(region) : nullptr) {
          cell.stateArea = provinceTints[province->tint % provinceTints.size()];
        } else if (world || areas) {
          const auto color = stateColors.find(region->state->name);
          if (color != stateColors.end()) {
            cell.stateArea = color->second;
            cell.stateArea->a = world ? 225 : 150;
          }
        }
      }
      if (cell.shorelineCenter) cell.elevation = 0.f;
      if (!world && !cell.lake && region->urbanCity && (local || region->urbanCity->builtUp.size() > 1)) {
        const bool detailed = camera.showsLocalDetail();
        cell.urbanArea = region->city ? sf::Color(223, 180, 130, detailed ? 148 : 228)
                                     : sf::Color(199, 144, 106, detailed ? 113 : 197);
      }
      if (region->cluster->isLand && !cell.lake) {
        if (heights) cell.heightOverlay = sf::Color(channel(255.f * height / 1.6f), 20, 20);
        if (temp) {
          const float t = region->temperature;
          cell.temperatureOverlay = t > 0.f
              ? sf::Color(channel(50.f + 205.f * t / 45.f), 50, 50)
              : sf::Color(50, 50, channel(50.f - 205.f * t / 15.f));
        }
        if (hum) cell.humidityOverlay = sf::Color(50, 50, channel(255.f * region->humidity / 2.f));
      }
      cells.push_back(std::move(cell));
    }

    const auto& heightsMap = mapgen->heightMap();
    const sf::Vector2i heightSize{heightsMap.GetWidth(), heightsMap.GetHeight()};
    if (relief && !reliefReady && heightSize.x > 0 && heightSize.y > 0) {
      const auto image = buildTerrainRelief(heightSize, heightsMap.GetConstSlabPtr(), heightsMap.GetStride());
      reliefReady = reliefTexture.loadFromImage(image);
      if (reliefReady) reliefTexture.setSmooth(true);
    }
    const std::uint8_t reliefOpacity = relief && reliefReady ? (world ? 192 : 255) : 0;
    auto batches = buildTerrainMesh(cells, blur, static_cast<float>(landBorderHeight),
                                    sf::Vector2f(heightSize), reliefOpacity, blendBiomes);
    constexpr std::array names{"water", "landBorder", "land", "forrest", "lakes",
                               "stateAreas", "urban", "relief", "heights", "temp", "hum"};
    constexpr std::array textures{"", "tt", "st", "snow", "pt", ""};
    for (std::size_t layer = 0; layer < batches.size(); ++layer) {
      auto* target = layers.getLayer(names[layer]);
      for (std::size_t material = 0; material < batches[layer].size(); ++material) {
        auto& vertices = batches[layer][material];
        if (vertices.empty()) continue;
        const auto texture = textures[material][0] ? images.find(textures[material]) : images.end();
        const auto* materialTexture = layer == static_cast<std::size_t>(TerrainLayer::Relief) ? &reliefTexture :
                                      texture != images.end() ? &texture->second : nullptr;
        target->addMesh(std::move(vertices), materialTexture);
      }
    }
    layers.getLayer("lakes")->addMesh(shoreline->lakes());
    if (camera.showsLocalDetail()) {
      layers.getLayer("shoreDetail")->addMesh(shoreline->shallows());
      layers.getLayer("shoreDetail")->addMesh(shoreline->banks());
    }
  }

  bool Painter::saveScreenshot(const fs::path& path) const {
    sf::Texture texture;
    if (!texture.resize(window->getSize())) {
      return false;
    }
    texture.update(*window);
    return texture.copyToImage().saveToFile(path);
  }

  void Painter::draw(sf::Time elapsed, bool refreshView) {
    const auto size = window->getSize();
    if (!size.x || !size.y) return;

    window->clear(bgColor);
    window->setView(camera.view());
    const bool local = camera.showsLocalDetail();
    trafficTime += std::min(elapsed.asSeconds(), 0.1f);
    if (local) localMap.prepare(*mapgen->map);
    drawMap(refreshView);
    buildWaterTraffic();
    if (local && detailedRoadsBuilt) {
      localMap.draw(*window, camera.view(), roads, showTraffic,
                    elapsed.asSeconds(), refreshView, vegetation, trafficTime);
    }

    window->setView(sf::View(sf::FloatRect({0.f, 0.f}, sf::Vector2f(size))));
    if (locations) drawLocations();
    if (labels) drawLabels();
    if (showTraffic && camera.detail() != MapDetail::World) drawTraffic();
    drawMark();
    window->setView(camera.view());
  }

  void Painter::drawTraffic() {
    trafficVertices.clear();
    const auto detail = camera.detail();
    const bool local = camera.showsLocalDetail();
    const auto& view = camera.view();
    const auto size = view.getSize();
    const float padding = 9.f * uiScale * size.x / window->getSize().x;
    const sf::Vector2f margin{padding, padding};
    const sf::FloatRect bounds(view.getCenter() - size / 2.f - margin, size + margin * 2.f);
    const auto draw = [&](const Traveler& traveler) {
      if (!traveler.visibleAt(detail) || !traveler.intersects(bounds)) return;
      auto pose = traveler.at(trafficTime);
      if (!bounds.contains(pose.position)) return;
      if (local && !traveler.byWater() && riverGeometry && riverGeometry->contains(pose.position)) {
        const auto feature = localMap.featureAt(pose.position, roads);
        if (!feature || !isRiverCrossing(feature->kind)) return;
      }
      pose.position = sf::Vector2f(window->mapCoordsToPixel(pose.position, view));
      traveler.appendMarker(trafficVertices, pose, (local ? 0.92f : 0.81f) * uiScale);
    };
    if (roads) for (const auto& traveler : travelers) draw(traveler);
    for (const auto& boat : boats) draw(boat);
    if (!trafficVertices.empty()) {
      window->draw(trafficVertices.data(), trafficVertices.size(), sf::PrimitiveType::Triangles);
    }
  }
