#pragma once

#include <vector>

#include <SFML/Graphics/CircleShape.hpp>

class Walker {
public:
  Walker(const std::vector<sf::Vector2f>& route, bool reverse);
  void advance(float seconds, float speed = 42.f);
  sf::CircleShape shape{2.25f};

private:
  struct Waypoint {
    sf::Vector2f position;
    float distance;
  };
  std::vector<Waypoint> path;
  float progress = 0.f;
};
