#pragma once

#include <cstddef>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

class Map;
class Region;
class Road;

struct TripDemand {
  float passengers = 0.f;
  float freight = 0.f;

  float total() const { return passengers + freight; }
};

class TransportDemand {
public:
  void rebuild(const Map& map);
  static TransportDemand countRoutes(const Map& map);

  bool empty() const { return regions.empty(); }
  unsigned edgeLoad(const Region& a, const Region& b) const;
  unsigned regionLoad(const Region& region) const;
  TripDemand between(const Region& a, const Region& b) const;

private:
  using Edge = std::pair<std::size_t, std::size_t>;
  std::unordered_map<const Region*, std::size_t> regions;
  std::vector<float> regionalLoad;
  std::map<Edge, float> edgeLoads;
  std::map<Edge, TripDemand> trips;

  void index(const Map& map);
  void addRoute(const Road& road, float load);
};
