#include "mapgen/Walker.hpp"

#include <algorithm>
#include <cmath>

namespace {
struct Pace {
  double outbound;
  double inbound;
  double turnaround;
  double rest;
};

Pace pace(TravelKind kind) {
  switch (kind) {
  case TravelKind::Pedestrian: return {5.4, 5.4, 2.5, 3.0};
  case TravelKind::Caravan: return {8.0, 9.5, 8.0, 12.0};
  case TravelKind::Courier: return {20.0, 20.0, 0.6, 1.0};
  case TravelKind::MerchantShip: return {24.0, 21.0, 9.0, 12.0};
  case TravelKind::FishingBoat: return {5.2, 6.7, 11.0, 4.0};
  }
  return {};
}
}

TravelPath::TravelPath(const RoadCenterline& route) {
  if (route.empty()) return;
  auto low = route.front();
  auto high = low;
  points.reserve(route.size());
  distances.reserve(route.size());
  for (const auto point : route) {
    low = {std::min(low.x, point.x), std::min(low.y, point.y)};
    high = {std::max(high.x, point.x), std::max(high.y, point.y)};
    const auto distance = points.empty() ? 0.f : length() + (point - points.back()).length();
    if (points.empty() || distance > length()) {
      points.push_back(point);
      distances.push_back(distance);
    }
  }
  constexpr sf::Vector2f margin{0.01f, 0.01f};
  bounds = {low - margin, high - low + margin * 2.f};
}

TravelPose TravelPath::sample(float distance, bool returning) const {
  if (points.size() < 2) return {points.empty() ? sf::Vector2f{} : points.front(), {1.f, 0.f}};
  const auto along = std::clamp(distance, 0.f, length());
  const auto next = std::lower_bound(distances.begin() + 1, distances.end(), along) - distances.begin();
  const auto delta = points[next] - points[next - 1];
  const auto offset = (along - distances[next - 1]) / (distances[next] - distances[next - 1]);
  return {points[next - 1] + delta * offset, delta.normalized() * (returning ? -1.f : 1.f)};
}

Traveler::Traveler(std::shared_ptr<const TravelPath> path, TravelKind kind, std::uint32_t seed,
                   float speedScale)
    : path(std::move(path)), kind(kind), phase(static_cast<double>(seed) / 4294967296.0),
      speed(speedScale * (0.9 + (seed % 251u) * 0.0008)) {}

TravelPose Traveler::at(double seconds) const {
  if (path->length() <= 0.f) return path->sample(0.f, false);
  const auto profile = pace(kind);
  const auto out = path->length() / (profile.outbound * speed);
  const auto back = path->length() / (profile.inbound * speed);
  const auto cycle = out + profile.turnaround + back + profile.rest;
  auto t = std::fmod(seconds + phase * cycle, cycle);
  if (t <= out) return path->sample(static_cast<float>(t * profile.outbound * speed), false);
  t -= out;
  if (t <= profile.turnaround) return path->sample(path->length(), false);
  t -= profile.turnaround;
  if (t <= back) return path->sample(path->length() - static_cast<float>(t * profile.inbound * speed), true);
  return path->sample(0.f, true);
}

void Traveler::appendMarker(std::vector<sf::Vertex>& out, const TravelPose& pose, float scale) const {
  using Point = sf::Vector2f;
  const auto forward = pose.heading * scale;
  const Point side{-forward.y, forward.x};
  const auto triangle = [&](Point a, Point b, Point c, sf::Color color) {
    const auto vertex = [&](Point p) { return sf::Vertex{pose.position + forward * p.x + side * p.y, color}; };
    out.insert(out.end(), {vertex(a), vertex(b), vertex(c)});
  };
  const auto quad = [&](Point a, Point b, Point c, Point d, sf::Color color) {
    triangle(a, b, c, color);
    triangle(a, c, d, color);
  };
  constexpr sf::Color outline(46, 34, 26);
  constexpr sf::Color cream(252, 235, 181);
  const auto diamond = [&](float halfLength, float halfWidth, sf::Color fill) {
    quad({halfLength, 0}, {0, halfWidth}, {-halfLength, 0}, {0, -halfWidth}, outline);
    quad({halfLength - 0.65f, 0}, {0, halfWidth - 0.55f}, {0.65f - halfLength, 0},
         {0, 0.55f - halfWidth}, fill);
  };

  switch (kind) {
  case TravelKind::Pedestrian:
    diamond(2.6f, 2.35f, cream);
    break;
  case TravelKind::Caravan:
    quad({-3.9f,-2.5f}, {2.1f,-2.5f}, {2.1f,2.5f}, {-3.9f,2.5f}, outline);
    quad({-3.2f,-1.7f}, {1.5f,-1.7f}, {1.5f,1.7f}, {-3.2f,1.7f}, sf::Color(222, 164, 83));
    triangle({1.5f,-1.6f}, {4.0f,0}, {1.5f,1.6f}, cream);
    break;
  case TravelKind::Courier:
    triangle({4.2f,0}, {-2.8f,2.5f}, {-2.8f,-2.5f}, outline);
    triangle({2.4f,0}, {-2.0f,1.45f}, {-2.0f,-1.45f}, sf::Color(231, 137, 113));
    break;
  case TravelKind::MerchantShip:
    diamond(6.7f, 3.3f, sf::Color(170, 114, 76));
    triangle({3.7f,0.2f}, {-1.6f,2.1f}, {-2.8f,-1.65f}, cream);
    triangle({-0.8f,-0.2f}, {-4.1f,-1.35f}, {-3.0f,1.25f}, sf::Color(221, 193, 139));
    break;
  case TravelKind::FishingBoat:
    diamond(4.0f, 2.35f, sf::Color(125, 196, 169));
    quad({-0.25f,-2.7f}, {0.32f,-2.7f}, {0.32f,2.7f}, {-0.25f,2.7f}, cream);
    break;
  }
}

std::uint32_t trafficSeed(sf::Vector2f point) {
  auto seed = static_cast<std::uint32_t>(std::lround(point.x * 128.f)) * 73856093u ^
              static_cast<std::uint32_t>(std::lround(point.y * 128.f)) * 19349663u;
  seed ^= seed >> 16;
  seed *= 0x7feb352du;
  seed ^= seed >> 15;
  return seed;
}
