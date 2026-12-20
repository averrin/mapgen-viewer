#include "mapgen/Gui.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui-SFML.h>

#include <algorithm>
#include <stdexcept>

Gui::Gui(sf::RenderWindow& window, const std::filesystem::path& font, float uiScale)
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

bool Gui::capturesKeyboard() const { return ImGui::GetIO().WantCaptureKeyboard; }

bool Gui::capturesMouse() const { return ImGui::GetIO().WantCaptureMouse; }
