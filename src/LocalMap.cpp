#include "mapgen/LocalMap.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <variant>

#include <Edge.h>

#include "mapgen/Layers.hpp"
#include "mapgen/LocalDetail.hpp"
#include "mapgen/Shoreline.hpp"
#include "mapgen/Settlements.hpp"
#include "mapgen/Map.hpp"
#include "mapgen/TownLayout.hpp"
#include "mapgen/Walker.hpp"

namespace {
bool dryLand(const Region& region) {
  return region.megaCluster->isLand && region.biom != biom::LAKE;
}

using TerrainTile = std::pair<int, int>;
using TileKey = std::variant<TerrainTile, std::size_t>;
RoadPointId crossingId(std::size_t first, std::size_t second) {
  return {RoadPointKind::Crossing, std::min(first, second), std::max(first, second)};
}

struct CellSource {
  Region* region;
  std::uint32_t seed;
};

struct LocalWalk {
  std::shared_ptr<const TravelPath> path;
  std::uint32_t seed;
  unsigned count;
};

struct Tile {
  std::vector<CellSource> cells;
  const City* town = nullptr;
  sf::FloatRect bounds;
  std::unique_ptr<Layer> parcels;
  std::unique_ptr<Layer> streets;
  std::unique_ptr<Layer> buildings;
  std::unique_ptr<Layer> vegetation;
  int vegetationDensity = MapDensity::normal;
  std::vector<LocalWalk> walks;
  std::vector<Traveler> travelers;
  std::vector<LocalFeature> features;
  std::size_t lastVisible = 0;
  bool queued = false;
};

struct TileInput {
  TileKey key;
  LocalTownInput layout;
  bool isTown;
  std::vector<RoadClearance> mainRoads;
};

struct TileResult {
  TileKey key;
  LocalDetailMesh mesh;
};

std::optional<LocalSite> siteType(const Location* location) {
  if (!location) return std::nullopt;
  switch (location->type) {
  case CAPITAL: return LocalSite::Civic;
  case PORT: return LocalSite::Port;
  case MINE: return LocalSite::Mine;
  case AGRO:
  case FARMSTEAD: return LocalSite::Farm;
  case TRADE: return LocalSite::Market;
  case LIGHTHOUSE: return LocalSite::Lighthouse;
  case CAVE: return LocalSite::Cave;
  case FORT: return LocalSite::Fort;
  case FISHERY: return LocalSite::Fishing;
  case INN: return LocalSite::Inn;
  }
  return std::nullopt;
}

VegetationCover vegetationFor(const Biom& biome) {
  if (biome == biom::RAIN_FORREST) return VegetationCover::Rainforest;
  if (biome == biom::FORREST) return VegetationCover::Woodland;
  if (biome == biom::GRASS || biome == biom::MEADOW || biome == biom::PRAIRIE)
    return VegetationCover::Meadow;
  if (biome == biom::DESERT || biome == biom::SAND || biome == biom::ROCK)
    return VegetationCover::Sparse;
  return VegetationCover::None;
}

std::uint32_t cellSeed(const Region& region, std::size_t index) {
  const auto x = static_cast<std::uint32_t>(std::lround(region.site->x * 128.0));
  const auto y = static_cast<std::uint32_t>(std::lround(region.site->y * 128.0));
  return (x * 73856093u) ^ (y * 19349663u) ^ static_cast<std::uint32_t>(index);
}

void includeBounds(sf::FloatRect& bounds, sf::Vector2f point) {
  const auto oldMax = bounds.position + bounds.size;
  bounds.position = {std::min(bounds.position.x, point.x), std::min(bounds.position.y, point.y)};
  bounds.size = sf::Vector2f(std::max(oldMax.x, point.x), std::max(oldMax.y, point.y)) - bounds.position;
}
}

std::optional<sf::Vector2f> localRoadCrossing(const Region& first, const Region& second) {
  if (!dryLand(first) || !dryLand(second)) return std::nullopt;
  return sharedEdgeCrossing(first, second);
}

struct LocalMap::Cache {
  std::map<TileKey, Tile> tiles;
  std::unordered_map<const Region*, std::size_t> anchors;
  std::map<RoadPointId, RoadCrossing> crossings;
  std::unordered_map<const Region*, std::vector<RoadCrossing>> approaches;
  std::unordered_map<const Region*, sf::Vector2f> landings;
  std::unordered_set<const Cell*> waterCells;
  std::shared_ptr<const RiverGeometry> rivers;
  std::shared_ptr<const Shoreline> shoreline;
  std::future<std::vector<TileResult>> job;
  std::vector<TileResult> pending;
  std::vector<LocalFeature> arterialCrossings;
  std::shared_ptr<const std::vector<RiverCrossing>> crossingPlan;
  std::map<std::size_t, sf::Vector2f> roadAnchors;
  std::vector<RoadClearance> mainRoads;
  std::optional<sf::View> previousView;
  sf::Vector2f motion;
  const bool profile = std::getenv("MAPGEN_LOCAL_PROFILE") != nullptr;
  std::size_t revision = 0;
  std::size_t jobRevision = 0;
  std::size_t frame = 0;
  bool indexed = false;
  int travelerDensity = MapDensity::normal;
  int vegetationDensity = MapDensity::normal;

  bool ready(const Tile& tile) const {
    return tile.parcels && tile.vegetationDensity == vegetationDensity;
  }

  void populateTravelers(Tile& tile) const {
    tile.travelers.clear();
    for (const auto& walk : tile.walks) {
      const auto count = landTravelerCount(walk.count, travelerDensity);
      for (unsigned i = 0; i < count; ++i) {
        tile.travelers.emplace_back(walk.path, TravelKind::Pedestrian,
                                    walk.seed + i * 0x9e3779b9u, 0.65f);
      }
    }
  }

  void index(const Map& map) {
    indexed = true;
    const double tileWidth = std::max(1.0, map.worldSize.x / 16.0);
    const double tileHeight = std::max(1.0, map.worldSize.y / 16.0);
    for (std::size_t i = 0; i < map.regions.size(); ++i) anchors.emplace(map.regions[i], i);
    for (std::size_t i = 0; i < map.regions.size(); ++i) {
      auto* region = map.regions[i];
      if (!dryLand(*region)) {
        waterCells.insert(region->cell);
        continue;
      }
      const TerrainTile terrain{
          static_cast<int>(std::floor(region->site->x / tileWidth)),
          static_cast<int>(std::floor(region->site->y / tileHeight))};
      const auto* town = region->urbanCity ? region->urbanCity : region->city;
      const TileKey key = town ? TileKey(anchors.at(town->region)) : TileKey(terrain);
      auto& tile = tiles[key];
      tile.town = town;
      if (tile.cells.empty()) tile.bounds.position = sf::Vector2f(*region->site);
      tile.cells.push_back({region, cellSeed(*region, i)});
      for (const auto point : region->getPoints()) includeBounds(tile.bounds, sf::Vector2f(*point));
    }

    for (const auto& entry : map.roadMap) {
      const auto* road = entry.second;
      if (!road) continue;
      for (std::size_t i = 1; i < road->regions.size(); ++i) {
        const auto* first = road->regions[i - 1];
        const auto* second = road->regions[i];
        if (road->seaPath && dryLand(*first) != dryLand(*second)) {
          const auto* land = dryLand(*first) ? first : second;
          if (const auto landing = sharedEdgeCrossing(*first, *second)) landings.try_emplace(land, *landing);
        }
        const auto id = crossingId(anchors.at(first), anchors.at(second));
        if (crossings.count(id)) continue;
        if (const auto point = localRoadCrossing(*first, *second)) {
          const RoadCrossing crossing{id, *point};
          crossings.emplace(id, crossing);
          approaches[first].push_back(crossing);
          approaches[second].push_back(crossing);
        }
      }
    }
    for (const auto* road : map.roads) {
      if (!road) continue;
      for (std::size_t i = 1; i < road->regions.size(); ++i) {
        const auto id = crossingId(anchors.at(road->regions[i - 1]), anchors.at(road->regions[i]));
        const auto found = crossings.find(id);
        if (found != crossings.end()) ++found->second.traffic;
      }
    }
    for (auto& entry : approaches) {
      auto& roads = entry.second;
      for (auto& road : roads) road.traffic = crossings.at(road.id).traffic;
      std::sort(roads.begin(), roads.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    }
  }

  void upload(TileResult result) {
      auto& tile = tiles.at(result.key);
      tile.parcels = std::make_unique<Layer>("local parcels");
      tile.parcels->addMesh(std::move(result.mesh.ground));
      tile.parcels->addMesh(std::move(result.mesh.edges), nullptr, sf::PrimitiveType::Lines);
      tile.streets = std::make_unique<Layer>("local streets");
      tile.streets->addMesh(std::move(result.mesh.streets));
      tile.buildings = std::make_unique<Layer>("local buildings");
      tile.buildings->addMesh(std::move(result.mesh.buildings));
      tile.vegetation = std::make_unique<Layer>("local vegetation");
      tile.vegetation->addMesh(std::move(result.mesh.vegetation));
      tile.vegetationDensity = vegetationDensity;
      tile.walks.clear();
      tile.features = std::move(result.mesh.features);
      for (const auto& path : result.mesh.walks) {
        auto route = std::make_shared<TravelPath>(path);
        if (route->length() < 7.f) continue;
        const auto seed = trafficSeed(path.front());
        const auto limit = tile.town && tile.town->population >= 22000 ? 5u : 3u;
        const auto count = std::min(limit, 1u + static_cast<unsigned>(route->length() / 7.f));
        tile.walks.push_back({std::move(route), seed, count});
      }
      populateTravelers(tile);
      tile.queued = false;
  }

  void generate(std::vector<TileInput> inputs) {
    jobRevision = revision;
    job = std::async(std::launch::async, [inputs = std::move(inputs), density = vegetationDensity] {
      std::vector<TileResult> results;
      results.reserve(inputs.size());
      for (const auto& input : inputs) {
        TileResult result{input.key, {}};
        for (const auto& cell : input.layout.cells) {
          appendLocalDetail(result.mesh, cell, input.layout.waterways, input.layout.rivers.get());
        }
        if (input.layout.rivers) input.layout.rivers->clipRoads(result.mesh.streets);
        if (input.isTown) appendTownLayout(result.mesh, input.layout, input.mainRoads);
        if (input.layout.rivers) input.layout.rivers->clipRoads(result.mesh.ground);
        appendVegetation(result.mesh, input.layout.cells, input.mainRoads, input.layout.rivers.get(), density);
        results.push_back(std::move(result));
      }
      return results;
    });
  }

  TileInput copyTile(TileKey key, Tile& tile) const {
    TileInput input{key, {}, tile.town != nullptr};
    auto& layout = input.layout;
    layout.cells.reserve(tile.cells.size());
    for (const auto& [region, seed] : tile.cells) {
      LocalCellInput cell{{}, sf::Vector2f(*region->site), {}, anchors.at(region), seed,
                          input.isTown ? LocalLandUse::Town : LocalLandUse::Countryside, region->biom.feritlity};
      const auto roadAnchor = roadAnchors.find(cell.parent);
      if (roadAnchor != roadAnchors.end()) cell.center = roadAnchor->second;
      cell.cover = vegetationFor(region->biom);
      cell.moisture = region->humidity;
      cell.elevation = region->getHeight(region->site);
      cell.minerals = region->minerals;
      const auto [pasture, game] = ruralResources(*region);
      cell.pasture = pasture;
      cell.game = game;
      if (!input.isTown) {
        cell.nearFortification = std::any_of(region->neighbors.begin(), region->neighbors.end(), [](const auto* neighbor) {
          const auto* city = neighbor->urbanCity ? neighbor->urbanCity : neighbor->city;
          return city && (city->isCapital || city->type == FORT || city->population >= 20000);
        });
      }
      if (shoreline) {
        cell.boundary = shoreline->boundary(cell.parent);
        cell.shoreBlend = shoreline->edges(cell.parent);
      } else {
        for (const auto point : region->getPoints()) cell.boundary.emplace_back(*point);
      }
      if (const auto* city = tile.town) {
        cell.residents = static_cast<unsigned>(city->population) /
                         std::max<std::size_t>(1, city->builtUp.size());
      }
      const auto* location = region->location ? region->location : region->city;
      cell.site = siteType(location);
      if (location) cell.siteName = location->name;
      const auto landing = landings.find(region);
      if (landing != landings.end()) cell.landing = landing->second;
      if (region->cell && (input.isTown || cell.site == LocalSite::Lighthouse ||
                           cell.site == LocalSite::Fishing || cell.site == LocalSite::Port)) {
        for (const auto* half : region->cell->halfEdges) {
          const auto* edge = half->edge;
          if (!edge || !edge->lSite || !edge->rSite || !edge->vertA || !edge->vertB) continue;
          const auto* other = edge->lSite == half->site ? edge->rSite : edge->lSite;
          if (waterCells.count(other->cell)) {
            cell.shore.emplace_back(sf::Vector2f(*edge->vertA), sf::Vector2f(*edge->vertB));
          }
        }
      }
      cell.townCenter = region->city != nullptr;
      cell.townPlan = input.isTown;
      const auto road = approaches.find(region);
      if (road != approaches.end()) cell.roadCrossings = road->second;
      layout.cells.push_back(std::move(cell));
    }
    if (input.isTown) copyTownInputs(tile, layout);
    layout.rivers = rivers;
    layout.arterialCrossings = crossingPlan;
    if (rivers) {
      constexpr sf::Vector2f padding{5.f, 5.f};
      layout.waterways = rivers->centerlines({tile.bounds.position - padding, tile.bounds.size + padding * 2.f});
    }
    const auto low = tile.bounds.position - sf::Vector2f{3.f, 3.f};
    const auto high = tile.bounds.position + tile.bounds.size + sf::Vector2f{3.f, 3.f};
    for (const auto& road : mainRoads) {
      const auto& [a, b] = road.segment;
      if (std::min(a.x, b.x) > high.x || std::max(a.x, b.x) < low.x ||
          std::min(a.y, b.y) > high.y || std::max(a.y, b.y) < low.y) continue;
      input.mainRoads.push_back(road);
    }
    tile.queued = true;
    return input;
  }

  void copyTownInputs(const Tile& tile, LocalTownInput& layout) const {
    std::unordered_map<const Region*, std::size_t> members;
    for (std::size_t i = 0; i < tile.cells.size(); ++i) {
      const auto* region = tile.cells[i].region;
      members.emplace(region, i);
      if (region == tile.town->region) layout.center = i;
    }
    layout.population = static_cast<unsigned>(tile.town->population);
    layout.capital = tile.town->isCapital;

    for (std::size_t i = 0; i < tile.cells.size(); ++i) {
      auto* region = tile.cells[i].region;
      for (auto* adjacent : region->neighbors) {
        const auto neighbor = members.find(adjacent);
        if (neighbor == members.end() || neighbor->second <= i) continue;
        const auto point = localRoadCrossing(*region, *adjacent);
        if (!point) continue;

        const auto crossing = crossings.find(crossingId(anchors.at(region), anchors.at(adjacent)));
        const auto traffic = crossing == crossings.end() ? std::nullopt
                                                         : std::optional<unsigned>(crossing->second.traffic);
        const auto position = crossing == crossings.end() ? *point : crossing->second.position;
        const auto grade = std::abs(region->getHeight(region->site) - adjacent->getHeight(adjacent->site));
        layout.connections.push_back({i, neighbor->second, position, grade, traffic});
      }
    }
    std::sort(layout.connections.begin(), layout.connections.end(), [](const auto& a, const auto& b) {
      return std::tie(a.first, a.second) < std::tie(b.first, b.second);
    });

  }

  void evict() {
    constexpr std::size_t maxTiles = 72;
    std::vector<Tile*> outside;
    std::size_t readyCount = 0;
    for (auto& [key, tile] : tiles) {
      if (!tile.parcels) continue;
      ++readyCount;
      if (tile.lastVisible != frame) outside.push_back(&tile);
    }
    if (readyCount <= maxTiles) return;
    std::sort(outside.begin(), outside.end(), [](const Tile* a, const Tile* b) {
      return a->lastVisible < b->lastVisible;
    });
    const auto count = std::min(outside.size(), readyCount - maxTiles);
    for (std::size_t i = 0; i < count; ++i) {
      outside[i]->parcels.reset();
      outside[i]->streets.reset();
      outside[i]->buildings.reset();
      outside[i]->vegetation.reset();
      outside[i]->walks.clear();
      outside[i]->travelers.clear();
      outside[i]->features.clear();
    }
  }
};

LocalMap::LocalMap() : cache(std::make_unique<Cache>()) {}
LocalMap::~LocalMap() = default;

void LocalMap::reset() {
  ++cache->revision;
  cache->tiles.clear();
  cache->crossings.clear();
  cache->approaches.clear();
  cache->landings.clear();
  cache->waterCells.clear();
  cache->anchors.clear();
  cache->rivers.reset();
  cache->shoreline.reset();
  cache->pending.clear();
  cache->arterialCrossings.clear();
  cache->crossingPlan.reset();
  cache->roadAnchors.clear();
  cache->mainRoads.clear();
  cache->previousView.reset();
  cache->motion = {};
  cache->indexed = false;
}

void LocalMap::prepare(const Map& map) {
  if (!cache->indexed) cache->index(map);
}

RoadPointId LocalMap::anchor(const Region& region) const {
  return {RoadPointKind::Anchor, cache->anchors.at(&region)};
}

const RoadCrossing* LocalMap::crossing(const Region& first, const Region& second) const {
  const auto id = crossingId(cache->anchors.at(&first), cache->anchors.at(&second));
  const auto found = cache->crossings.find(id);
  return found == cache->crossings.end() ? nullptr : &found->second;
}

void LocalMap::setRiverGeometry(std::shared_ptr<const RiverGeometry> rivers) {
  cache->rivers = std::move(rivers);
}

void LocalMap::setShoreline(std::shared_ptr<const Shoreline> shoreline) {
  cache->shoreline = std::move(shoreline);
}

void LocalMap::setTravelerDensity(int percent) {
  auto& state = *cache;
  state.travelerDensity = std::clamp(percent, 0, MapDensity::maximum);
  for (auto& [key, tile] : state.tiles) {
    if (tile.parcels) state.populateTravelers(tile);
  }
}

void LocalMap::setVegetationDensity(int percent) {
  auto& state = *cache;
  percent = std::clamp(percent, 0, MapDensity::maximum);
  if (state.vegetationDensity == percent) return;
  state.vegetationDensity = percent;
  ++state.revision;
  state.pending.clear();
  for (auto& [key, tile] : state.tiles) tile.queued = false;
}

void LocalMap::setArterialCrossings(std::vector<LocalFeature> features, std::vector<RiverCrossing> crossings,
                                 std::map<std::size_t, sf::Vector2f> roadAnchors,
                                 std::vector<RoadClearance> mainRoads) {
  cache->arterialCrossings = std::move(features);
  cache->crossingPlan = std::make_shared<const std::vector<RiverCrossing>>(std::move(crossings));
  cache->roadAnchors = std::move(roadAnchors);
  cache->mainRoads = std::move(mainRoads);
}

std::optional<LocalFeature> LocalMap::featureAt(sf::Vector2f position, bool roads) const {
  const LocalFeature* found = nullptr;
  float nearest = std::numeric_limits<float>::max();
  const auto inspect = [&](const auto& features) {
    for (const auto& feature : features) {
      if (!roads && isRiverCrossing(feature.kind)) continue;
      const auto length = (position - feature.position).lengthSquared();
      if (length <= feature.radius * feature.radius && length < nearest) {
        nearest = length;
        found = &feature;
      }
    }
  };
  inspect(cache->arterialCrossings);
  for (const auto& [key, tile] : cache->tiles) {
    if (tile.features.empty()) continue;
    constexpr sf::Vector2f padding{8.f, 8.f};
    const sf::FloatRect bounds(tile.bounds.position - padding, tile.bounds.size + padding * 2.f);
    if (bounds.contains(position)) inspect(tile.features);
  }
  return found ? std::optional<LocalFeature>(*found) : std::nullopt;
}

void LocalMap::draw(sf::RenderTarget& target, const sf::View& view, bool roads, bool showTraffic,
                    float elapsed, bool waitForVisible, bool vegetation, double trafficTime) {
  auto& state = *cache;
  const bool profiling = state.profile && state.frame < 1200;
  const auto started = profiling ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};

  ++state.frame;
  const auto center = view.getCenter();
  const auto size = view.getSize() + sf::Vector2f(10.f, 10.f);
  const sf::FloatRect visible(center - size / 2.f, size);
  if (state.previousView && state.previousView->getSize() == view.getSize()) {
    state.motion = state.motion * 0.72f + (center - state.previousView->getCenter());
  } else {
    state.motion = {};
  }
  state.previousView = view;
  const auto lead = state.motion * 4.f;
  const sf::Vector2f ahead{std::clamp(lead.x, -size.x * 0.32f, size.x * 0.32f),
                          std::clamp(lead.y, -size.y * 0.32f, size.y * 0.32f)};
  const auto prefetchSize = size * 1.08f;
  const sf::FloatRect prefetch(center + ahead - prefetchSize / 2.f, prefetchSize);
  std::vector<std::pair<TileKey, Tile*>> tiles;
  std::vector<std::pair<TileKey, Tile*>> upcoming;
  for (auto& [key, tile] : state.tiles) {
    if (visible.findIntersection(tile.bounds)) {
      tile.lastVisible = state.frame;
      tiles.emplace_back(key, &tile);
    } else if (!waitForVisible && prefetch.findIntersection(tile.bounds)) {
      upcoming.emplace_back(key, &tile);
    }
  }
  const auto sortByDistance = [](auto& batch, sf::Vector2f origin) {
    std::stable_sort(batch.begin(), batch.end(), [origin](const auto& a, const auto& b) {
      return (a.second->bounds.getCenter() - origin).lengthSquared() <
             (b.second->bounds.getCenter() - origin).lengthSquared();
    });
  };
  sortByDistance(tiles, center);
  sortByDistance(upcoming, center + ahead);

  // Screenshots wait for their own visible detail. Camera motion can use the coarse map immediately.
  unsigned uploaded = 0;
  std::size_t uploadVertices = 0;
  std::size_t prefetched = 0;
  for (;;) {
    if (state.job.valid() &&
        (waitForVisible || state.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
      auto results = state.job.get();
      if (state.jobRevision == state.revision) {
        std::move(results.begin(), results.end(), std::back_inserter(state.pending));
      }
    }
    state.pending.erase(std::remove_if(state.pending.begin(), state.pending.end(), [&](const auto& result) {
      auto& tile = state.tiles.at(result.key);
      if (tile.lastVisible == state.frame || waitForVisible ||
          prefetch.findIntersection(tile.bounds)) return false;
      tile.queued = false;
      return true;
    }), state.pending.end());
    const auto uploadFrom = [&](const auto& batch) {
      for (const auto& item : batch) {
        const auto* tile = item.second;
        if (state.ready(*tile) || !tile->queued) continue;
        const auto result = std::find_if(state.pending.begin(), state.pending.end(),
                                         [&](const auto& entry) { return entry.key == item.first; });
        if (result == state.pending.end()) continue;
        const auto vertices = result->mesh.ground.size() + result->mesh.edges.size() +
                              result->mesh.streets.size() + result->mesh.buildings.size() +
                              result->mesh.vegetation.size();
        if (!waitForVisible && (uploaded >= 2 || (uploaded && uploadVertices + vertices > 24000))) return;
        state.upload(std::move(*result));
        state.pending.erase(result);
        ++uploaded;
        uploadVertices += vertices;
      }
    };
    uploadFrom(tiles);
    const auto missing = std::count_if(tiles.begin(), tiles.end(), [&](const auto& entry) {
      return !state.ready(*entry.second);
    });
    if (!waitForVisible && missing == 0) uploadFrom(upcoming);

    if (!state.job.valid()) {
      std::vector<TileInput> inputs;
      for (const auto& [key, tile] : tiles) {
        if (state.ready(*tile) || tile->queued) continue;
        inputs.push_back(state.copyTile(key, *tile));
        if (inputs.size() == 4) break;
      }
      if (missing == 0 && !waitForVisible && state.pending.size() < 6) {
        for (const auto& [key, tile] : upcoming) {
          if (state.ready(*tile) || tile->queued) continue;
          inputs.push_back(state.copyTile(key, *tile));
          if (++prefetched == 2) break;
        }
      }
      if (!inputs.empty()) state.generate(std::move(inputs));
    }
    if (!waitForVisible || missing == 0 || !state.job.valid()) break;
  }

  for (const auto& [key, tile] : tiles) {
    if (tile->parcels) tile->parcels->drawGeometry(target);
  }
  for (const auto& [key, tile] : tiles) {
    if (vegetation && state.vegetationDensity && tile->vegetation) tile->vegetation->drawGeometry(target);
    if (tile->streets && roads) tile->streets->drawGeometry(target);
    if (tile->buildings) tile->buildings->drawGeometry(target);
  }
  unsigned shown = 0;
  const auto visibleLimit = landTravelerCount(64, state.travelerDensity);
  if (roads && showTraffic && visibleLimit) {
    std::vector<sf::Vertex> markers;
    for (const auto& [key, tile] : tiles) {
      for (const auto& traveler : tile->travelers) {
        if (!traveler.intersects(visible)) continue;
        const auto pose = traveler.at(trafficTime);
        if (!visible.contains(pose.position)) continue;
        if (state.rivers && state.rivers->contains(pose.position)) {
          const auto feature = featureAt(pose.position, roads);
          if (!feature || !isRiverCrossing(feature->kind)) continue;
        }
        traveler.appendMarker(markers, pose, 0.18f);
        if (++shown == visibleLimit) break;
      }
      if (shown == visibleLimit) break;
    }
    if (!markers.empty()) {
      target.draw(markers.data(), markers.size(), sf::PrimitiveType::Triangles);
    }
  }
  state.evict();
  if (profiling) {
    const auto ready = std::count_if(tiles.begin(), tiles.end(), [&](const auto& entry) {
      return state.ready(*entry.second);
    });
    const auto duration = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started);
    std::clog << "Local frame " << state.frame << ' ' << center.x << ' ' << center.y
              << ' ' << ready << '/' << tiles.size() << " upload=" << uploaded
              << " prefetch=" << prefetched << " walkers=" << shown << " ms=" << duration.count()
              << " dt=" << elapsed * 1000.f << '\n';
  }
}
