#pragma once

#include <cstdint>
#include <memory>

#include <SFML/Graphics/Rect.hpp>

#include "mapgen/MapCamera.hpp"
#include "mapgen/RoadMesh.hpp"

enum class TravelKind { Pedestrian, Caravan, Courier, MerchantShip, FishingBoat };

struct TravelPose {
  sf::Vector2f position;
  sf::Vector2f heading;
};

class TravelPath {
public:
  explicit TravelPath(const RoadCenterline& route);
  float length() const { return distances.empty() ? 0.f : distances.back(); }
  bool intersects(const sf::FloatRect& view) const { return bounds.findIntersection(view).has_value(); }
  TravelPose sample(float distance, bool returning) const;

private:
  RoadCenterline points;
  std::vector<float> distances;
  sf::FloatRect bounds;
};

class Traveler {
public:
  Traveler(std::shared_ptr<const TravelPath> path, TravelKind kind, std::uint32_t seed,
           float speedScale = 1.f);
  TravelPose at(double seconds) const;
  bool intersects(const sf::FloatRect& view) const { return path->intersects(view); }
  bool visibleAt(MapDetail detail) const {
    return detail == MapDetail::Local ||
           (detail == MapDetail::Regional && kind != TravelKind::Pedestrian && kind != TravelKind::FishingBoat);
  }
  bool byWater() const { return kind == TravelKind::MerchantShip || kind == TravelKind::FishingBoat; }
  void appendMarker(std::vector<sf::Vertex>& out, const TravelPose& pose, float scale) const;

private:
  std::shared_ptr<const TravelPath> path;
  TravelKind kind;
  double phase;
  double speed;
};

std::uint32_t trafficSeed(sf::Vector2f point);
