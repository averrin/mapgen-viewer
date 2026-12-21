#include "mapgen/Application.hpp"
#include "mapgen/Gui.hpp"
#include "mapgen/InfoWindow.hpp"
#include "mapgen/ObjectsWindow.hpp"
#include "mapgen/Painter.hpp"
#include "mapgen/SimulationWindow.hpp"
#include "mapgen/WeatherWindow.hpp"

#include <SFML/Window/Event.hpp>
#include <SFML/Window/Mouse.hpp>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <stdexcept>

#ifdef __linux__
#include <X11/Xlib.h>
#undef None
#endif

namespace {
constexpr const char* zoomLevels[] = {"World", "Regional", "Local"};

sf::Vector2u displayPixels() {
#ifdef __linux__
  std::unique_ptr<Display, decltype(&XCloseDisplay)> display(XOpenDisplay(nullptr), XCloseDisplay);
  if (display) {
    XWindowAttributes root{};
    if (XGetWindowAttributes(display.get(), DefaultRootWindow(display.get()), &root)) {
      return {static_cast<unsigned>(root.width), static_cast<unsigned>(root.height)};
    }
  }
#endif
  return sf::VideoMode::getDesktopMode().size;
}
}

Application::Application(const std::filesystem::path& assets, const std::string& version,
                         float uiScale, bool fillDisplay)
    : fillDisplay(fillDisplay) {
  sf::ContextSettings settings;
  settings.antiAliasingLevel = 4;
  const auto desktop = sf::VideoMode::getDesktopMode();
  const sf::VideoMode mode = fillDisplay ? sf::VideoMode(displayPixels()) :
      sf::VideoMode({std::min(desktop.size.x, 1600u), std::min(desktop.size.y, 1000u)});
  const auto style = fillDisplay ? sf::Style::None : sf::Style::Default;
  window.create(mode, "MapGen", style, sf::State::Windowed, settings);
  if (fillDisplay) {
    window.setPosition({0, 0});
    window.requestFocus();
  }
  if (!window.isOpen()) {
    throw std::runtime_error("Could not open the MapGen window");
  }
  window.setVerticalSyncEnabled(true);

  gui = std::make_unique<Gui>(window, assets / "font.ttf", uiScale, density);
  const auto size = window.getSize();
  mapgen = std::make_unique<MapGenerator>(size.x, size.y);
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  seed = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
  mapgen->setSeed(seed);
  octaves = mapgen->getOctaveCount();
  freq = mapgen->getFrequency();
  nPoints = mapgen->getPointCount();

  painter = std::make_unique<Painter>(&window, mapgen.get(), administration, version, assets, uiScale);
  infoWindow = std::make_unique<InfoWindow>(&window);
  objectsWindow = std::make_unique<ObjectsWindow>(mapgen.get(), administration);
  simulationWindow = std::make_unique<SimulationWindow>(&window, mapgen.get());
  weatherWindow = std::make_unique<WeatherWindow>(&window, mapgen.get());
}

Application::~Application() {
  if (backgroundJob.valid()) {
    backgroundJob.wait();
  }
}

void Application::startJob(Job job) {
  lockedFeature.reset();
  hoveredFeature.reset();
  panButton.reset();
  inspectedGroup = nullptr;
  inspectedRegions.clear();
  switch (job) {
  case Job::Generate:
  case Job::Randomize: {
    jobLabel = "Generating map";
    hoveredRegion = nullptr;
    lockedRegion = nullptr;
    rulerRegion = nullptr;
    lock = false;
    objectsWindow = std::make_unique<ObjectsWindow>(mapgen.get(), administration);
    const auto size = window.getSize();
    const sf::Vector2u mapSize{std::max(size.x, 3u), std::max(size.y, 3u)};
    painter->resetMap(mapSize);
    exportMessage.clear();
    mapgen->setSize(mapSize.x, mapSize.y);
    break;
  }
  case Job::Simulate:
    painter->resetRoutes();
    jobLabel = "Running simulation";
    break;
  case Job::ResetSimulation:
    painter->resetRoutes();
    jobLabel = "Resetting simulation";
    break;
  }

  jobProgress = {};
  backgroundJob = std::async(std::launch::async, [this, job] {
    const auto publish = [this](MapProgress progress) {
      std::scoped_lock lock(progressMutex);
      jobProgress = progress;
    };
    switch (job) {
    case Job::Randomize:
      mapgen->seed();
      [[fallthrough]];
    case Job::Generate: {
      std::size_t phases = 1;
      mapgen->update([&](MapProgress step) {
        phases = ++step.totalPhases;
        if (step.completedPhases + 1 < phases) publish(step);
      });
      publish({"Dividing countries into provinces", phases - 1, phases});
      administration.rebuild(*mapgen->map);
      publish({"Map ready", phases, phases});
      break;
    }
    case Job::Simulate:
      mapgen->startSimulation(publish);
      break;
    case Job::ResetSimulation:
      publish({"Clearing simulation results", 0, 1});
      mapgen->simulator->resetAll();
      publish({"Reset complete", 1, 1});
      break;
    }
  });
}

void Application::finishJob() {
  backgroundJob.get();
  seed = mapgen->getSeed();
  painter->invalidate();
}

void Application::processEvent(const sf::Event& event) {
  gui->processEvent(event);
  if (event.is<sf::Event::Closed>()) {
    closeRequested = true;
  } else if (event.is<sf::Event::FocusLost>()) {
    panButton.reset();
  } else if (const auto* resized = event.getIf<sf::Event::Resized>()) {
    if (resized->size.x > 0 && resized->size.y > 0) painter->resizeCamera();
  } else if (const auto* pressed = event.getIf<sf::Event::KeyPressed>()) {
    if (!gui->capturesKeyboard()) processKey(pressed->code);
  } else if (const auto* released = event.getIf<sf::Event::MouseButtonReleased>()) {
    if (panButton == released->button) panButton.reset();
  } else if (!backgroundJob.valid()) {
    if (const auto* moved = event.getIf<sf::Event::MouseMoved>(); moved && panButton) {
      painter->pan(sf::Vector2f(lastPanPixel - moved->position));
      lastPanPixel = moved->position;
    } else if (!gui->capturesMouse()) {
      if (const auto* wheel = event.getIf<sf::Event::MouseWheelScrolled>()) {
        if (wheel->wheel == sf::Mouse::Wheel::Vertical) {
          painter->zoomAt(wheel->delta, sf::Vector2f(wheel->position));
        }
      } else if (const auto* clicked = event.getIf<sf::Event::MouseButtonPressed>()) {
        if (clicked->button == sf::Mouse::Button::Left ||
            clicked->button == sf::Mouse::Button::Middle) {
          panButton = clicked->button;
          lastPanPixel = clicked->position;
        } else if (clicked->button == sf::Mouse::Button::Right && painter->info) {
          lock = !lock;
          const auto position = window.mapPixelToCoords(clicked->position);
          lockedFeature = lock ? painter->localFeatureAt(position) : std::nullopt;
          lockedRegion = !lock ? nullptr : lockedFeature ? mapgen->map->regions[lockedFeature->parent]
                                                         : mapgen->getRegion(nullptr, position);
        }
      }
    }
  }
}

void Application::processKey(sf::Keyboard::Key key) {
  using Key = sf::Keyboard::Key;
  if (key == Key::Escape) {
    closeRequested = true;
    return;
  }
  if (backgroundJob.valid()) {
    return;
  }

  const sf::Vector2f center = sf::Vector2f(window.getSize()) / 2.f;
  constexpr float movePixels = 48.f;
  switch (key) {
  case Key::Left:
    painter->pan({-movePixels, 0.f});
    break;
  case Key::Right:
    painter->pan({movePixels, 0.f});
    break;
  case Key::Up:
    painter->pan({0.f, -movePixels});
    break;
  case Key::Down:
    painter->pan({0.f, movePixels});
    break;
  case Key::Equal:
  case Key::Add:
    painter->zoomAt(1.f, center);
    break;
  case Key::Hyphen:
  case Key::Subtract:
    painter->zoomAt(-1.f, center);
    break;
  case Key::Home:
    painter->resetCamera();
    break;
  case Key::R:
    pendingJob = Job::Randomize;
    break;
  case Key::L:
    pendingJob = Job::Simulate;
    break;
  case Key::M:
    rulerRegion = rulerRegion ? nullptr :
        mapgen->getRegion(nullptr, window.mapPixelToCoords(sf::Mouse::getPosition(window)));
    break;
  case Key::P:
    painter->roads = !painter->roads;
    painter->invalidate();
    break;
  case Key::I:
    painter->info = !painter->info;
    focusInspector = painter->info;
    break;
  case Key::V:
    painter->verbose = !painter->verbose;
    painter->invalidate();
    break;
  case Key::U:
    showUI = !showUI;
    break;
  case Key::H:
    painter->temp = true;
    painter->labels = false;
    painter->locations = false;
    showUI = false;
    painter->invalidate();
    break;
  case Key::W:
    painter->showTraffic = !painter->showTraffic;
    break;
  case Key::S:
    saveImage = true;
    break;
  case Key::N:
    painter->labels = !painter->labels;
    painter->invalidate();
    break;
  case Key::B:
    painter->blur = !painter->blur;
    painter->invalidate();
    break;
  case Key::A:
    painter->areas = !painter->areas;
    painter->invalidate();
    break;
  case Key::T:
    painter->useTextures = !painter->useTextures;
    painter->invalidate();
    break;
  default:
    break;
  }
}

void Application::drawControls() {
  const float fps = ImGui::GetIO().Framerate;
  ImGui::Text("%.1f FPS", fps);
  int detail = static_cast<int>(painter->detail());
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.f);
  if (ImGui::Combo("Zoom level", &detail, zoomLevels, IM_ARRAYSIZE(zoomLevels))) {
    painter->setDetail(static_cast<MapDetail>(detail));
  }
  ImGui::Text("Zoom %.2fx", painter->zoom());
  ImGui::SameLine();
  if (ImGui::Button("Fit map")) painter->resetCamera();
  ImGui::Separator();
  if (ImGui::Button("Run simulation")) {
    pendingJob = Job::Simulate;
  }
  ImGui::SameLine();
  if (ImGui::Button("Save PNG")) {
    saveImage = true;
  }
  if (!exportMessage.empty()) {
    ImGui::TextWrapped("%s", exportMessage.c_str());
  }

  if (ImGui::TreeNode("Settings")) {

    if (ImGui::InputInt("Seed", &seed)) {
      mapgen->setSeed(seed);
    }

    const char *templates[] = {"basic", "archipelago", "new"};
    if (ImGui::Combo("Map template", &mapTemplate, templates, 3)) {
      mapgen->setMapTemplate(templates[mapTemplate]);
    }

    if (ImGui::SliderInt("Height octaves", &octaves, 1, 10)) {
      mapgen->setOctaveCount(octaves);
    }

    if (ImGui::SliderFloat("Height freq", &freq, 0.001, 2.f)) {
      mapgen->setFrequency(freq);
    }

    if (ImGui::InputInt("Points", &nPoints)) {
      if (nPoints < 5) {
        nPoints = 5;
      }
      mapgen->setPointCount(nPoints);
    }

    if (ImGui::Button("Random")) {
      pendingJob = Job::Randomize;
    }
    ImGui::SameLine();
    if (ImGui::Button("Update")) {
      pendingJob = Job::Generate;
    }

    ImGui::SeparatorText("Density");
    const auto slider = [](const char* label, int& value, const char* help) {
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.f);
      ImGui::SliderInt(label, &value, 0, MapDensity::maximum, "%d%%", ImGuiSliderFlags_AlwaysClamp);
      const bool changed = ImGui::IsItemDeactivatedAfterEdit();
      ImGui::SetItemTooltip("%s", help);
      return changed;
    };
    bool changed = slider("Travelers", density.travelers, "Land traffic between settlements and on local streets");
    changed |= slider("Boats", density.boats, "Merchant ships and local fishing boats");
    changed |= slider("Trees and shrubs", density.vegetation, "Plant cover on the local map at 4x and above");
    if (ImGui::Button("Reset densities")) {
      density = {};
      changed = true;
    }
    if (changed) {
      painter->setDensity(density);
      gui->settingsChanged();
    }
    ImGui::TreePop();
  }
  if (ImGui::TreeNode("Special layers")) {
    if (ImGui::Checkbox("Terrain relief", &painter->relief)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Edges", &painter->edges)) {
      painter->invalidate();
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Heights", &painter->heights)) {
      painter->invalidate();
    }

    if (ImGui::Checkbox("Minerals", &painter->minerals)) {
      painter->invalidate();
    }
    ImGui::TreePop();
  }

  if (ImGui::TreeNode("Info toggles")) {
    if (ImGui::Checkbox("City and landmark icons", &painter->locations)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("States", &painter->states)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("State areas", &painter->areas)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Province colors", &painter->provinceColors)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Roads", &painter->roads)) {
      painter->invalidate();
    }
    ImGui::Checkbox("Travelers and boats", &painter->showTraffic);
    ImGui::Checkbox("Vegetation", &painter->vegetation);
    if (ImGui::Checkbox("Labels", &painter->labels)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Experimental textures", &painter->useTextures)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Use cache map", &painter->useCacheMap)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Sea routes", &painter->showSeaRoutes)) {
      painter->invalidate();
    }
    if (ImGui::Checkbox("Water blur", &painter->blur)) {
      painter->invalidate();
    }

    ImGui::TreePop();
  }
  if (ImGui::Checkbox("Inspect map", &painter->info)) {
    focusInspector = painter->info;
  }

  if (ImGui::CollapsingHeader("Shortcuts")) {
    ImGui::TextUnformatted(
        "Drag or arrows  Pan\nWheel or +/-  Zoom\nHome  Fit map\n"
        "R  Random map\nL  Start simulation\nU  Toggle panels\n"
        "I  Inspect map\nM  Distance ruler\nRight click  Lock selection\n"
        "P  Roads\nN  Labels\nB  Water blur\nA  State areas\nT  Textures\n"
        "W  Travelers and boats\nS  Save PNG\nH  Temperature\nV  Verbose layers\nEsc  Exit");
  }
}

void Application::drawPanels() {
  if (ImGui::Begin("MapGen")) {
    drawControls();
  }
  ImGui::End();

  if (ImGui::Begin("Weather")) {
    weatherWindow->draw(mapgen->weather.get(), painter.get());
  }
  ImGui::End();

  if (ImGui::Begin("Simulation")) {
    simulationWindow->draw();
    if (mapgen->simulator->report && ImGui::Button("Reset simulation")) {
      pendingJob = Job::ResetSimulation;
    }
    if (ImGui::Button("Start simulation")) {
      pendingJob = Job::Simulate;
    }
  }
  ImGui::End();

  if (ImGui::Begin("Objects")) {
    objectsWindow->draw();
    painter->drawObjects(objectsWindow->objectPolygons);
  }
  ImGui::End();
}

void Application::updateInspection(Region* anchor, MapDetail detail, const Province* province) {
  const auto* city = anchor && detail != MapDetail::World ? anchor->urbanCity : nullptr;
  const void* group = city ? static_cast<const void*>(city) : anchor;
  if (anchor && detail == MapDetail::World) {
    group = anchor->state ? static_cast<const void*>(anchor->state) : anchor->megaCluster;
  } else if (anchor && detail == MapDetail::Regional && !city) {
    group = province ? static_cast<const void*>(province) : anchor->cluster;
  }
  if (group == inspectedGroup && detail == inspectedDetail) return;

  inspectedGroup = group;
  inspectedDetail = detail;
  inspectedRegions.clear();
  if (anchor) {
    if (detail == MapDetail::World && anchor->state) {
      const auto& regions = mapgen->map->regions;
      std::copy_if(regions.begin(), regions.end(), std::back_inserter(inspectedRegions),
                   [&](const Region* region) { return region->state == anchor->state; });
    } else if (detail == MapDetail::World && anchor->megaCluster) {
      inspectedRegions = anchor->megaCluster->regions;
    } else if (city) {
      inspectedRegions = city->builtUp;
    } else if (detail == MapDetail::Regional && province) {
      inspectedRegions = province->regions;
    } else if (detail == MapDetail::Regional && anchor->cluster) {
      inspectedRegions = anchor->cluster->regions;
    } else {
      inspectedRegions.push_back(anchor);
    }
  }
  painter->setInspection(inspectedRegions);
}

void Application::drawInfo() {
  if (!gui->capturesMouse() && !panButton) {
    const auto pos = window.mapPixelToCoords(sf::Mouse::getPosition(window));
    hoveredFeature = painter->localFeatureAt(pos);
    hoveredRegion = hoveredFeature ? mapgen->map->regions[hoveredFeature->parent]
                                   : mapgen->getRegion(nullptr, pos);
  }
  auto* currentRegion = lock && lockedRegion ? lockedRegion : hoveredRegion;
  const auto& feature = lock ? lockedFeature : hoveredFeature;
  const auto detail = painter->detail();
  const auto* province = painter->showsProvinces() ? administration.provinceFor(currentRegion) : nullptr;
  updateInspection(currentRegion, detail, province);
  if (focusInspector) {
    ImGui::SetNextWindowFocus();
    focusInspector = false;
  }
  const auto* localFeature = painter->zoom() >= 4.f && feature ? &*feature : nullptr;
  const auto routeDemand = currentRegion ? mapgen->map->transportDemand.regionLoad(*currentRegion) : 0u;
  infoWindow->draw(currentRegion, detail, inspectedRegions, province, localFeature, routeDemand);
  if (!currentRegion) return;

  painter->drawInspection(*currentRegion);
  if (localFeature) {
    sf::CircleShape marker(localFeature->radius);
    marker.setOrigin({localFeature->radius, localFeature->radius});
    marker.setPosition(localFeature->position);
    marker.setFillColor(sf::Color::Transparent);
    marker.setOutlineThickness(0.18f);
    marker.setOutlineColor(sf::Color(251, 224, 172));
    window.draw(marker);
  }

  if (rulerRegion != nullptr) {
    sf::ConvexShape rPolygon;
    PointList points = rulerRegion->getPoints();
    rPolygon.setPointCount(int(points.size()));
    for (int pi = 0; pi < int(points.size()); pi++) {
      Point p = points[pi];
      rPolygon.setPoint(pi, sf::Vector2f(static_cast<float>(p->x),
                                         static_cast<float>(p->y)));
    }
    rPolygon.setFillColor(sf::Color::Transparent);
    rPolygon.setOutlineColor(sf::Color::Black);
    rPolygon.setOutlineThickness(2);

    sf::CircleShape site(2.f);
    site.setFillColor(sf::Color::Red);
    site.setPosition({static_cast<float>(rulerRegion->site->x - 1),
                     static_cast<float>(rulerRegion->site->y - 1)});
    window.draw(rPolygon);
    window.draw(site);

    sf::Vertex line[2];
    line[0].position = sf::Vector2f(static_cast<float>(rulerRegion->site->x),
                                    static_cast<float>(rulerRegion->site->y));
    line[0].color = sf::Color::Red;
    line[1].position =
        sf::Vector2f(static_cast<float>(currentRegion->site->x),
                     static_cast<float>(currentRegion->site->y));
    line[1].color = sf::Color::Black;

    window.draw(line, 2, sf::PrimitiveType::Lines);

    sf::RectangleShape bg;
    bg.setFillColor(sf::Color::Black);
    bg.setOutlineColor(sf::Color(30,30,30));
    bg.setOutlineThickness(1);

    char mt[40];
    sprintf(mt, "%f",
            mg::getDistance(rulerRegion->site, currentRegion->site));
    sf::Text mark(painter->sffont, mt);
    mark.setCharacterSize(15);
    mark.setFillColor(sf::Color::White);
    // mark.setColor(sf::Color::White);
    mark.setPosition(line[1].position + sf::Vector2f(15.f, 15.f));

    bg.setSize(sf::Vector2f(mark.getGlobalBounds().size.x + 8, 18));
    bg.setPosition(
                   sf::Vector2f(line[1].position + sf::Vector2f(11.f, 15.f)));

    window.draw(bg);
    window.draw(mark);
  }
}


void Application::saveMapImage() {
  std::string stem = std::to_string(seed);
  if (painter->hum) {
    stem += "-hum";
  } else if (painter->temp) {
    stem += "-temp";
  }

  std::filesystem::path path = stem + ".png";
  std::error_code error;
  for (int suffix = 2; std::filesystem::exists(path, error) && !error; ++suffix) {
    path = stem + "-" + std::to_string(suffix) + ".png";
  }

  if (!error && painter->saveScreenshot(path)) {
    exportMessage = "Saved " + path.string();
    std::cout << exportMessage << std::endl;
  } else {
    exportMessage = "Could not save " + path.string();
    std::cerr << exportMessage << std::endl;
  }
}

void Application::drawJobProgress() {
  MapProgress progress;
  {
    std::scoped_lock lock(progressMutex);
    progress = jobProgress;
  }

  const auto* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
  if (ImGui::Begin("Map work", nullptr,
      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration |
      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
      ImGuiWindowFlags_NoInputs)) {
    const bool counted = progress.totalItems > 0;
    const float stageFraction = counted
        ? static_cast<float>(progress.completedItems) / progress.totalItems : 0.f;
    const float overall = std::clamp(
        (progress.completedPhases + stageFraction) / progress.totalPhases, 0.f, 1.f);
    const ImVec2 bar{ImGui::GetFontSize() * 22.f, 0.f};
    ImGui::TextUnformatted(jobLabel);
    ImGui::ProgressBar(overall, bar);
    ImGui::TextUnformatted(progress.stage);
    if (counted) {
      char count[64];
      std::snprintf(count, sizeof(count), "%zu / %zu",
                    progress.completedItems, progress.totalItems);
      ImGui::ProgressBar(stageFraction, bar, count);
    } else {
      ImGui::ProgressBar(-0.1f - static_cast<float>(ImGui::GetTime()), bar, "");
    }
  }
  ImGui::End();
}

void Application::run() {
  sf::Clock delta;
  sf::Clock displayRefresh;
  bool settingsLoaded = false;
  while (!closeRequested) {
    if (fillDisplay && displayRefresh.getElapsedTime() > sf::milliseconds(250)) {
      displayRefresh.restart();
      const auto size = displayPixels();
      if (size.x > 0 && size.y > 0 && size != window.getSize()) {
        window.setSize(size);
      }
    }
    while (const auto event = window.pollEvent()) {
      processEvent(*event);
      if (closeRequested) {
        break;
      }
    }
    if (closeRequested) {
      break;
    }

    if (backgroundJob.valid() &&
        backgroundJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      finishJob();
    }
    if (pendingJob && !backgroundJob.valid()) {
      startJob(*pendingJob);
      pendingJob.reset();
    }

    const auto elapsed = delta.restart();
    gui->beginFrame(elapsed);
    if (!settingsLoaded) {
      painter->setDensity(density);
      settingsLoaded = true;
    }
    gui->drawWorkspace(showUI);
    if (backgroundJob.valid()) {
      window.clear(sf::Color(23, 23, 23));
      drawJobProgress();
    } else {
      painter->draw(elapsed, saveImage);
      if (saveImage) {
        saveMapImage();
        saveImage = false;
      }
      if (showUI) {
        drawPanels();
        if (painter->info) {
          drawInfo();
        }
      }
    }
    gui->render();
    window.display();
  }
}
