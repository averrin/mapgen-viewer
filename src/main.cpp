#include "mapgen/Application.hpp"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
float readUiScale() {
  const char* value = std::getenv("MAPGEN_UI_SCALE");
  if (!value) {
    return 1.f;
  }

  char* end = nullptr;
  const float scale = std::strtof(value, &end);
  if (end == value || *end != '\0' || !std::isfinite(scale) || scale < 0.75f || scale > 3.f) {
    throw std::invalid_argument("MAPGEN_UI_SCALE must be between 0.75 and 3");
  }
  return scale;
}

std::filesystem::path assetDirectory(const char* executable) {
#ifdef _WIN32
  std::wstring path(32768, L'\0');
  const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
  if (size > 0 && size < path.size()) {
    path.resize(size);
    return std::filesystem::path(path).parent_path();
  }
#elif defined(__linux__)
  std::error_code error;
  const auto path = std::filesystem::read_symlink("/proc/self/exe", error);
  if (!error) {
    return path.parent_path();
  }
#endif
  return std::filesystem::canonical(executable).parent_path();
}
}

int main(int argc, char** argv) {
  try {
    const bool fillDisplay = argc > 1 && std::string_view(argv[1]) == "--fill-display";
    Application app(assetDirectory(argc > 0 ? argv[0] : "mapgen"),
                    MAPGEN_VERSION, readUiScale(), fillDisplay);
    app.run();
  } catch (const std::exception& error) {
    std::cerr << "MapGen: " << error.what() << '\n';
    return 1;
  }
}
