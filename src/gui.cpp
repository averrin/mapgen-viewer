#include "mapgen/Gui.hpp"
#include "mapgen/MapDensity.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui-SFML.h>

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <string_view>

namespace {
void registerDensitySettings(MapDensity& density) {
  ImGuiSettingsHandler handler;
  handler.TypeName = "MapGen";
  handler.TypeHash = ImHashStr(handler.TypeName);
  handler.UserData = &density;
  handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler* settings, const char* name) -> void* {
    return std::string_view(name) == "Density" ? settings->UserData : nullptr;
  };
  handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
    const std::string_view input(line);
    const auto equals = input.find('=');
    if (equals == std::string_view::npos) return;
    int amount = 0;
    const auto end = input.data() + input.size();
    const auto parsed = std::from_chars(input.data() + equals + 1, end, amount);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return;
    auto& value = *static_cast<MapDensity*>(entry);
    amount = std::clamp(amount, 0, MapDensity::maximum);
    const auto key = input.substr(0, equals);
    if (key == "Travelers") value.travelers = amount;
    else if (key == "Boats") value.boats = amount;
    else if (key == "Vegetation") value.vegetation = amount;
  };
  handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* settings, ImGuiTextBuffer* out) {
    const auto& value = *static_cast<const MapDensity*>(settings->UserData);
    out->appendf("[MapGen][Density]\nTravelers=%d\nBoats=%d\nVegetation=%d\n\n",
                 value.travelers, value.boats, value.vegetation);
  };
  ImGui::AddSettingsHandler(&handler);
}
}

Gui::Gui(sf::RenderWindow& window, const std::filesystem::path& font, float uiScale, MapDensity& density)
    : window(window), scale(uiScale) {
  if (!ImGui::SFML::Init(window, false)) {
    ImGui::SFML::Shutdown();
    throw std::runtime_error("Could not initialize ImGui-SFML");
  }

  auto& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  if (scale != 1.f) {
    io.IniFilename = "imgui-hidpi.ini";
  }
  registerDensitySettings(density);
  if (!io.Fonts->AddFontFromFileTTF(font.string().c_str(), 15.f * scale) ||
      !ImGui::SFML::UpdateFontTexture()) {
    ImGui::SFML::Shutdown();
    throw std::runtime_error("Could not load the MapGen GUI font");
  }

  ImGui::StyleColorsDark();
  auto& style = ImGui::GetStyle();
  style.WindowPadding = {10.f, 8.f};
  style.FrameRounding = 3.f;
  style.TabRounding = 3.f;
  style.ScaleAllSizes(scale);
  window.resetGLStates();
}

Gui::~Gui() {
  // SFML can still use the ImGui-owned cursor while closing the window.
  window.close();
  ImGui::SFML::Shutdown();
}

void Gui::processEvent(const sf::Event& event) {
  ImGui::SFML::ProcessEvent(window, event);
}

void Gui::beginFrame(sf::Time elapsed) { ImGui::SFML::Update(window, elapsed); }

void Gui::drawWorkspace(bool visible) {
  const ImGuiID workspace = ImGui::GetID("MapGen Workspace");
  const auto* viewport = ImGui::GetMainViewport();
  constexpr ImGuiDockNodeFlags flags = ImGuiDockNodeFlags_PassthruCentralNode |
                                      ImGuiDockNodeFlags_NoDockingOverCentralNode;

  if (visible && !ImGui::DockBuilderGetNode(workspace)) {
    ImGui::DockBuilderAddNode(workspace, flags | ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(workspace, viewport->WorkSize);
    const float panelWidth = std::clamp(330.f * scale / std::max(viewport->WorkSize.x, 1.f), 0.24f, 0.43f);
    const auto sidebar =
        ImGui::DockBuilderSplitNode(workspace, ImGuiDir_Right, panelWidth, nullptr, nullptr);
    for (const char* title : {"MapGen", "Objects", "Weather", "Simulation", "Region info"}) {
      ImGui::DockBuilderDockWindow(title, sidebar);
    }
    ImGui::DockBuilderFinish(workspace);
  }

  ImGui::DockSpaceOverViewport(workspace, viewport,
      visible ? flags : flags | ImGuiDockNodeFlags_KeepAliveOnly);
}

void Gui::render() { ImGui::SFML::Render(window); }
void Gui::settingsChanged() { ImGui::MarkIniSettingsDirty(); }

bool Gui::capturesKeyboard() const { return ImGui::GetIO().WantCaptureKeyboard; }

bool Gui::capturesMouse() const { return ImGui::GetIO().WantCaptureMouse; }
