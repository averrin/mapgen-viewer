#pragma once
#include <filesystem>
#include <memory>

#include <SFML/Graphics.hpp>

#include "mapgen/Region.hpp"
#include "mapgen/Walker.hpp"
#include "mapgen/Layers.hpp"
#include "mapgen/LocalMap.hpp"
#include "mapgen/MapCamera.hpp"
#include "mapgen/MapDensity.hpp"
#include "mapgen/TransportDemand.hpp"
#include "mapgen/utils.hpp"

#include "SelbaWard/SelbaWard/Spline.hpp"

class Administration;
class MapGenerator;

class Painter {

public:
  Painter(sf::RenderWindow *w, MapGenerator *m, const Administration& administration,
          std::string version,
          const std::filesystem::path& assets, float uiScale);
  sf::Font sffont;

  bool edges = false;
  bool info = false;
  bool verbose = true;
  bool heights = false;
  bool hum = false;
  bool temp = false;
  bool minerals = false;
  bool roads = true;
  bool cities = true;
  bool locations = true;
  bool states = true;
  bool areas = false;
  bool provinceColors = false;
  bool vegetation = true;
  bool relief = true;
  bool showTraffic = true;
  bool labels = true;
  bool blur = false;
  bool showSeaRoutes = true;
  bool wind = false;


  bool useTextures = false;
  bool useCacheMap = true;
  int hueDelta = 7;
  float lumDelta = 18.f;
  int landBorderHeight = 4;
  int forrestBorderHeight = 5;

  void resetMap(sf::Vector2u size);
  void resetRoutes();
  void invalidate();
  void setDensity(MapDensity settings);
  void resizeCamera();
  void resetCamera();
  void setDetail(MapDetail level);
  void pan(sf::Vector2f pixels);
  void zoomAt(float steps, sf::Vector2f pixel);
  MapDetail detail() const { return camera.detail(); }
  float zoom() const { return camera.zoom(); }
  bool showsProvinces() const { return camera.showsProvinces(); }
  std::optional<LocalFeature> localFeatureAt(sf::Vector2f position) const;
  void setInspection(const std::vector<Region*>& regions);
  void drawInspection(const Region& anchor);
  void drawObjects(const std::vector<sf::ConvexShape>& objects);
  bool saveScreenshot(const std::filesystem::path& path) const;
  void draw(sf::Time elapsed, bool refreshView = false);
private:
  struct Landmark {
    sf::Vector2f position;
    sf::IntRect tile;
    bool major;
    bool roadside;
  };
  struct CityLabel {
    sf::Vector2f position;
    sf::Text text;
    sf::RectangleShape background;
    bool capital;
    int population;
  };
  struct TravelTrip {
    std::pair<std::size_t, std::size_t> ends;
    std::shared_ptr<const TravelPath> path;
    TripDemand demand;
    std::uint32_t seed;
  };

  sf::Texture iconAtlas;
  sf::Texture reliefTexture;
  bool reliefReady = false;
  std::map<LocationType, sf::IntRect> iconTiles;
  std::vector<Landmark> landmarks;
  std::vector<CityLabel> cityLabels;
  std::vector<sf::Vertex> iconVertices;
  void loadImages(const std::filesystem::path& directory);
  void prepareAnnotations();
  std::map<std::string, sf::Texture> images;
  sf::RenderWindow *window;
  sf::RenderTexture cachedMap;
  MapCamera camera;
  sf::View rasterView;
  sf::Vector2u rasterSize;
  sf::Clock navigation;
  sf::Clock zoomNavigation;
  bool viewDirty = true;
  sf::VertexArray inspection{sf::PrimitiveType::Triangles};
  std::vector<std::pair<std::string, sf::Vector2f>> politicalLabels;
  LayersManager layers;
  LocalMap localMap;
  std::shared_ptr<const RiverGeometry> riverGeometry;
  std::shared_ptr<const Shoreline> shoreline;
  std::vector<sf::Vertex> riverMesh;
  sf::Color bgColor{23, 23, 23};
  MapGenerator *mapgen;
  const Administration& administration;
  sf::Text watermark;
  bool needUpdate = true;
  bool rasterDirty = true;
  MapDetail detailBuilt = MapDetail::Regional;
  bool provinceLayersBuilt = false;
  bool detailedRoadsBuilt = false;
  MapDensity density;
  std::vector<TravelTrip> travelTrips;
  std::size_t travelNodeCount = 0;
  std::vector<Traveler> travelers;
  std::vector<Traveler> boats;
  bool waterTrafficReady = false;
  std::vector<sf::Vertex> trafficVertices;
  double trafficTime = 0.0;
  sf::Shader shader_blur;
  float uiScale;

  void cameraChanged();
  void rebuildLayers();
  void drawMap(bool refreshView);
  void drawTerrain();
  void drawRivers();
  void drawRoads();
  void populateTravelers();
  void buildWaterTraffic();
  void drawTraffic();
  void drawBorders();
  void drawProvinceBorders();
  void drawWind();
  void drawLocations();
  void drawLabels();
  void drawMark();
  bool visible(sf::Vector2f pixel, float padding = 0.f) const;
};
