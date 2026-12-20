#include "mapgen/MapGenerator.hpp"
#include <SFML/Graphics/ConvexShape.hpp>
#include <functional>

class Administration;

template <typename T> using selectedFunc = std::function<void(T *)>;
template <typename T> using openedFunc = std::function<void(T *)>;
template <typename T> using titleFunc = std::function<std::string(T *)>;

class ObjectsWindow {
private:
  MapGenerator *mapgen;
  const Administration& administration;

  template <typename T>
  void listObjects(const std::vector<T *>& objects, std::vector<bool>& mask,
                   const char* title, selectedFunc<T> selected,
                   openedFunc<T> opened, titleFunc<T> getTitle);

  void highlightRegions(const std::vector<Region*>& regions, sf::Color color);
  void highlightLocation(const Location* location);

  std::vector<bool> selection_mask;
  std::vector<bool> mega_selection_mask;
  std::vector<bool> state_selection_mask;
  std::vector<bool> province_selection_mask;
  std::vector<bool> rivers_selection_mask;
  std::vector<bool> cities_selection_mask;
  std::vector<bool> location_selection_mask;

public:
  ObjectsWindow(MapGenerator *m, const Administration& divisions);

  std::vector<sf::ConvexShape> objectPolygons;
  void draw();
};
