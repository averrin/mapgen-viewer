#ifndef OBJW_CPP_
#define OBJW_CPP_
#include "mapgen/Administration.hpp"
#include "mapgen/MapGenerator.hpp"
#include "mapgen/Region.hpp"
#include "mapgen/ObjectsWindow.hpp"
#include <SFML/Graphics.hpp>
#include <SFML/Graphics/RenderWindow.hpp>
#include <imgui.h>

ObjectsWindow::ObjectsWindow(MapGenerator* m, const Administration& divisions)
    : mapgen(m), administration(divisions) {}

template <typename T>
void ObjectsWindow::listObjects(const std::vector<T*>& objects, std::vector<bool>& mask,
                                const char* title, selectedFunc<T> selected,
                                openedFunc<T> opened, titleFunc<T> getTitle) {
  mask.resize(objects.size());
  ImGui::PushID(title);
  if (ImGui::TreeNode("heading", "%s (%zu)", title, objects.size())) {
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, ImGui::GetFontSize() * 3);
    for (std::size_t i = 0; i < objects.size(); ++i) {
      auto* object = objects[i];
      if (mask[i]) selected(object);
      const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
          ImGuiTreeNodeFlags_OpenOnDoubleClick | (mask[i] ? ImGuiTreeNodeFlags_Selected : 0);

      ImGui::PushID(static_cast<int>(i));
      const bool nodeOpen = ImGui::TreeNodeEx("item", flags, "%s", getTitle(object).c_str());
      if (ImGui::IsItemClicked()) mask[i] = !mask[i];
      if (nodeOpen) {
        opened(object);
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::TreePop();
  }
  ImGui::PopID();
}

void ObjectsWindow::highlightRegions(const std::vector<Region*>& regions, sf::Color color) {
  for (auto* region : regions) {
    const auto points = region->getPoints();
    sf::ConvexShape polygon(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
      polygon.setPoint(i, sf::Vector2f(*points[i]));
    }
    polygon.setFillColor(color);
    polygon.setOutlineColor(color);
    polygon.setOutlineThickness(1.f);
    objectPolygons.push_back(std::move(polygon));
  }
}

void ObjectsWindow::highlightLocation(const Location* location) {
  if (location->type == FARMSTEAD || location->type == INN) {
    highlightRegions({location->region}, sf::Color(251, 204, 100, 150));
  } else {
    highlightRegions(location->region->neighbors, sf::Color(255, 70, 0, 100));
  }
}

void ObjectsWindow::draw() {
  objectPolygons.clear();

  listObjects<MegaCluster>(
      mapgen->map->megaClusters, mega_selection_mask, "MegaClusters",
      (selectedFunc<MegaCluster>)[&](MegaCluster * cluster) {
        highlightRegions(cluster->regions, sf::Color(255, 70, 100, 150));
      },
      (openedFunc<MegaCluster>)[&](MegaCluster * cluster) {
        ImGui::Text("Regions: %zu", cluster->regions.size());
        ImGui::Text("States: %zu", cluster->states.size());
        // ImGui::Text("Clusters: %zu", cluster->clusters.size());
        ImGui::Text("Is land: %s", cluster->isLand ? "true" : "false");
      },
      (titleFunc<MegaCluster>)[&](MegaCluster * cluster) {
        return cluster->name.c_str();
      });

  listObjects<StateCluster>(
                           mapgen->map->stateClusters, state_selection_mask, "StateClusters",
                           (selectedFunc<StateCluster>)[&](StateCluster * cluster) {
                             highlightRegions(cluster->regions, sf::Color(255, 70, 100, 150));
                           },
                           (openedFunc<StateCluster>)[&](StateCluster * cluster) {
                             ImGui::Text("Regions: %zu", cluster->regions.size());
                             ImGui::Text("States: %zu", cluster->states.size());
                           },
                           (titleFunc<StateCluster>)[&](StateCluster * cluster) {
                             auto n = int(cluster->regions.size());
                             char t[100];
                             sprintf(t, "%s [%p]: %d", cluster->states[0]->name.c_str(),
                                     cluster, n);
                             return std::string(t);
                           });

  std::vector<const Province*> provinces;
  provinces.reserve(administration.provinces().size());
  for (const auto& province : administration.provinces()) provinces.push_back(&province);
  listObjects<const Province>(
      provinces, province_selection_mask, "Provinces",
      [&](const Province* province) {
        highlightRegions(province->regions, sf::Color(251, 204, 100, 125));
      },
      [](const Province* province) {
        ImGui::Text("Country: %s", province->state->name.c_str());
        ImGui::Text("Cells: %zu", province->regions.size());
      },
      [](const Province* province) { return province->name; });

  listObjects<Cluster>(
      mapgen->map->clusters, selection_mask, "Clusters",
      (selectedFunc<Cluster>)[&](Cluster * cluster) {
        highlightRegions(cluster->regions, sf::Color(255, 70, 100, 150));
      },
      (openedFunc<Cluster>)[&](Cluster * cluster) {
        if (cluster->megaCluster != nullptr) {
          ImGui::Text("MegaCluster: %s", cluster->megaCluster->name.c_str());
        }
        ImGui::Text("Biom: %s", cluster->biom.name.c_str());
        ImGui::Text("Regions: %zu", cluster->regions.size());
        ImGui::Text("States: %zu", cluster->states.size());
        ImGui::Text("Neighbors: %zu", cluster->neighbors.size());
        ImGui::Text("Is land: %s", cluster->isLand ? "true" : "false");
        if (cluster->isLand) {
          ImGui::Text("Has river: %s", cluster->hasRiver ? "true" : "false");
        }

      },
      (titleFunc<Cluster>)[&](Cluster* cluster) {
        return cluster->biom.name + " [" + cluster->name + "] (" +
            std::to_string(cluster->regions.size()) + ")";
      });

  // TODO: fix river edition
  listObjects<River>(mapgen->map->rivers, rivers_selection_mask, "Rivers",
                     (selectedFunc<River>)[&](River* river) {
                       highlightRegions(river->regions, sf::Color(255, 70, 100, 150));
                     },
                     (openedFunc<River>)[&](River * river) {
                       ImGui::Text("Name: %s", river->name.c_str());
                       if (ImGui::BeginTable("River points", 3, ImGuiTableFlags_RowBg)) {
                         ImGui::TableSetupColumn("X");
                         ImGui::TableSetupColumn("Y");
                         ImGui::TableSetupColumn("Action");
                         ImGui::TableHeadersRow();

                         auto& points = *river->points;
                         for (auto point = points.begin(); point != points.end();) {
                           ImGui::PushID(*point);
                           ImGui::TableNextRow();
                           ImGui::TableNextColumn();
                           ImGui::Text("%.2f", (*point)->x);
                           ImGui::TableNextColumn();
                           ImGui::Text("%.2f", (*point)->y);
                           ImGui::TableNextColumn();
                           if (ImGui::SmallButton("Remove")) {
                             point = points.erase(point);
                           } else {
                             ++point;
                           }
                           ImGui::PopID();
                         }
                         ImGui::EndTable();
                       }
                     },
                     (titleFunc<River>)[&](River * river) {
                       auto n = int(river->points->size());
                       char t[100];
                       sprintf(t, "%s [%p]: %d points", river->name.c_str(),
                               river, n);
                       return std::string(t);
                     });

  listObjects<City>(mapgen->map->cities, cities_selection_mask, "Cities",
                    (selectedFunc<City>)[&](City * city) {
                      highlightRegions(city->builtUp, sf::Color(251, 204, 100, 150));
                    },
                    (openedFunc<City>)[&](City * city) {
                      ImGui::Text("Name: %s", city->name.c_str());
                      ImGui::Text("Type: %s", city->typeName.c_str());
                      ImGui::Text("Route demand: %u", mapgen->map->transportDemand.regionLoad(*city->region));

                      ImGui::Text("Population: %d", city->population);
                      ImGui::Text("Urban cells: %zu", city->builtUp.size());
                      if (city->region->fishery > 0.f) ImGui::Text("Fishing: %.0f%%", city->region->fishery * 100.f);
                      ImGui::Text("Wealth: %f", city->wealth);
                    },
                    (titleFunc<City>)[&](City * city) {
                      char t[60];
                      sprintf(t, "%s [%s]", city->name.c_str(),
                              city->typeName.c_str());
                      return std::string(t);
                    });

  listObjects<Location>(
      mapgen->map->locations, location_selection_mask, "Locations",
      (selectedFunc<Location>)[&](Location * city) {
        highlightLocation(city);
      },
      (openedFunc<Location>)[&](Location * city) {
        ImGui::Text("Name: %s", city->name.c_str());
        ImGui::Text("Type: %s", city->typeName.c_str());
        ImGui::Text("Route demand: %u", mapgen->map->transportDemand.regionLoad(*city->region));
      },
      (titleFunc<Location>)[&](Location * city) {
        char t[60];
        sprintf(t, "%s [%s]", city->name.c_str(), city->typeName.c_str());
        return std::string(t);
      });
}

#endif
