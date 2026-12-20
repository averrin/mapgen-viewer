#pragma once
#include "mapgen/MapCamera.hpp"
#include <SFML/Graphics/RenderWindow.hpp>
#include "mapgen/Region.hpp"

struct Province;

class InfoWindow {
public:
  InfoWindow(sf::RenderWindow *w);
  void draw(Region* currentRegion, MapDetail level, const std::vector<Region*>& regions,
            const Province* province);
  sf::RenderWindow *window;
};
