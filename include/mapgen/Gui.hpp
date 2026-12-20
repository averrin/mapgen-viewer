#pragma once

#include <filesystem>
#include <SFML/Graphics/RenderWindow.hpp>

class Gui {
public:
  Gui(sf::RenderWindow& window, const std::filesystem::path& font, float scale);
  ~Gui();

  Gui(const Gui&) = delete;
  Gui& operator=(const Gui&) = delete;

  void processEvent(const sf::Event& event);
  void beginFrame(sf::Time elapsed);
  void drawWorkspace(bool visible);
  void render();

  bool capturesKeyboard() const;
  bool capturesMouse() const;

private:
  sf::RenderWindow& window;
  float scale;
};
