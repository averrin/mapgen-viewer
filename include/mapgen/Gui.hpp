#pragma once

#include <filesystem>
#include <SFML/Graphics/RenderWindow.hpp>

struct MapDensity;

class Gui {
public:
  Gui(sf::RenderWindow& window, const std::filesystem::path& font, float scale, MapDensity& density);
  ~Gui();

  Gui(const Gui&) = delete;
  Gui& operator=(const Gui&) = delete;

  void processEvent(const sf::Event& event);
  void beginFrame(sf::Time elapsed);
  void drawWorkspace(bool visible);
  void render();
  void settingsChanged();

  bool capturesKeyboard() const;
  bool capturesMouse() const;

private:
  sf::RenderWindow& window;
  float scale;
};
