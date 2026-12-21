#pragma once

#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <SFML/Graphics/RenderWindow.hpp>
#include <SFML/Window/Keyboard.hpp>
#include <SFML/Window/Mouse.hpp>

#include "mapgen/Administration.hpp"
#include "mapgen/MapCamera.hpp"
#include "mapgen/MapDensity.hpp"
#include "mapgen/LocalDetail.hpp"

#include "mapgen/Progress.hpp"

class Gui;
class MapGenerator;
class ObjectsWindow;
class Painter;
class Region;
class SimulationWindow;
class WeatherWindow;
class InfoWindow;

class Application {
public:
  Application(const std::filesystem::path& assets, const std::string& version,
              float uiScale, bool fillDisplay);
  ~Application();

  void run();

private:
  enum class Job { Generate, Randomize, Simulate, ResetSimulation };

  void processEvent(const sf::Event& event);
  void processKey(sf::Keyboard::Key key);
  void startJob(Job job);
  void finishJob();
  void drawJobProgress();
  void drawControls();
  void saveMapImage();
  void drawPanels();
  void drawInfo();
  void updateInspection(Region* anchor, MapDetail detail, const Province* province);

  bool fillDisplay;
  sf::RenderWindow window;
  MapDensity density;
  std::unique_ptr<Gui> gui;
  std::unique_ptr<MapGenerator> mapgen;
  Administration administration;
  std::unique_ptr<Painter> painter;
  std::unique_ptr<InfoWindow> infoWindow;
  std::unique_ptr<ObjectsWindow> objectsWindow;
  std::unique_ptr<SimulationWindow> simulationWindow;
  std::unique_ptr<WeatherWindow> weatherWindow;

  int octaves = 0;
  float freq = 0.f;
  int nPoints = 0;
  int seed = 0;
  int mapTemplate = 0;
  bool showUI = true;
  bool closeRequested = false;
  bool saveImage = false;
  bool focusInspector = false;
  std::string exportMessage;
  bool lock = false;
  Region* hoveredRegion = nullptr;
  Region* lockedRegion = nullptr;
  std::optional<LocalFeature> lockedFeature;
  std::optional<LocalFeature> hoveredFeature;
  Region* rulerRegion = nullptr;
  const void* inspectedGroup = nullptr;
  MapDetail inspectedDetail = MapDetail::Regional;
  std::vector<Region*> inspectedRegions;
  std::optional<sf::Mouse::Button> panButton;
  sf::Vector2i lastPanPixel;

  std::optional<Job> pendingJob = Job::Generate;
  const char* jobLabel = "";
  std::mutex progressMutex;
  MapProgress jobProgress;
  std::future<void> backgroundJob;
};
