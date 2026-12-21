cmake_minimum_required(VERSION 3.28)
project(mapgen VERSION 0.7.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

find_package(SFML 3.1 CONFIG QUIET COMPONENTS Graphics)
if(NOT SFML_FOUND)
  include(FetchContent)
  set(SFML_BUILD_AUDIO OFF)
  set(SFML_BUILD_NETWORK OFF)
  FetchContent_Declare(sfml
    GIT_REPOSITORY https://github.com/SFML/SFML.git
    GIT_TAG 8835b6b955c96fa1ad1278a8dae6f05c4143effc # 3.1.0
    EXCLUDE_FROM_ALL
  )
  FetchContent_MakeAvailable(sfml)
endif()

set(IMGUI_DIR "${PROJECT_SOURCE_DIR}/include/imgui")
set(IMGUI_SFML_FIND_SFML OFF)
add_subdirectory(include/imgui-sfml EXCLUDE_FROM_ALL)

# The pinned engine predates SFML 3. Apply the compatibility changes to a
# build-tree copy so configuring never changes the submodule checkout.
find_package(Git REQUIRED)
set(engine_dir "${PROJECT_BINARY_DIR}/libmapgen-source")
file(COPY include/libmapgen/include include/libmapgen/src DESTINATION "${engine_dir}")
file(REAL_PATH "${PROJECT_BINARY_DIR}" engine_parent_dir)
foreach(patch IN ITEMS libmapgen-sfml3 libmapgen-progress libmapgen-states libmapgen-urban libmapgen-settlements libmapgen-relief libmapgen-transport)
  set(engine_patch "${PROJECT_BINARY_DIR}/${patch}.patch")
  configure_file("cmake/${patch}.patch" "${engine_patch}" COPYONLY)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${engine_parent_dir}"
            "${GIT_EXECUTABLE}" apply --no-index "${engine_patch}"
    WORKING_DIRECTORY "${engine_dir}"
    COMMAND_ERROR_IS_FATAL ANY
  )
endforeach()

file(GLOB voronoi_sources "${engine_dir}/include/Voronoi/src/*.cpp")
add_library(voronoi STATIC ${voronoi_sources})
target_include_directories(voronoi PUBLIC "${engine_dir}/include/Voronoi/include")
target_link_libraries(voronoi PUBLIC SFML::Graphics)

file(GLOB engine_sources "${engine_dir}/src/*.cpp")
list(REMOVE_ITEM engine_sources "${engine_dir}/src/GeneratorFacade.cpp")
add_library(libmapgen STATIC
  src/Settlements.cpp
  src/TransportDemand.cpp
  ${engine_sources}
  "${engine_dir}/include/noiseutils.cpp"
  "${engine_dir}/include/micropather.cpp"
)
target_include_directories(libmapgen PUBLIC "${engine_dir}/include" include)
target_compile_definitions(libmapgen PRIVATE _USE_MATH_DEFINES)
target_link_libraries(libmapgen PUBLIC voronoi)

file(GLOB fmt_sources "include/fmt/src/*.cc")
add_library(fmt STATIC ${fmt_sources})
target_include_directories(fmt PUBLIC include/fmt/include)
target_link_libraries(libmapgen PRIVATE fmt)

if(WIN32)
  target_link_libraries(libmapgen PRIVATE "${PROJECT_SOURCE_DIR}/include/libnoise.lib")
else()
  find_library(LIBNOISE_LIBRARY NAMES noise noise-static REQUIRED)
  target_link_libraries(libmapgen PRIVATE "${LIBNOISE_LIBRARY}")
endif()

add_executable(mapgen
  src/main.cpp
  src/application.cpp
  src/gui.cpp
  src/Walker.cpp
  src/hslColor.cpp
  src/Layers.cpp
  src/TerrainMesh.cpp
  src/RoadMesh.cpp
  src/RiverGeometry.cpp
  src/Tributaries.cpp
  src/Shoreline.cpp
  src/LocalDetail.cpp
  src/Vegetation.cpp
  src/SiteLayout.cpp
  src/LocalMap.cpp
  src/TownLayout.cpp
  src/TownWalls.cpp
  src/Administration.cpp
  src/MapCamera.cpp
  src/Painter.cpp
  src/objectsWindow.cpp
  src/infoWindow.cpp
  src/simulationWindow.cpp
  src/weatherWindow.cpp
  include/SelbaWard/SelbaWard/Spline.cpp
)
target_include_directories(mapgen PRIVATE include)
target_compile_definitions(mapgen PRIVATE _USE_MATH_DEFINES MAPGEN_VERSION="${PROJECT_VERSION}")
find_package(Threads REQUIRED)
target_link_libraries(mapgen PRIVATE libmapgen fmt ImGui-SFML::ImGui-SFML Threads::Threads)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(X11 REQUIRED)
  target_link_libraries(mapgen PRIVATE X11::X11)
endif()
if(NOT WIN32)
  include(backward-cpp/BackwardConfig.cmake)
  target_sources(mapgen PRIVATE backward-cpp/backward.cpp)
  target_link_libraries(mapgen PRIVATE Backward::Backward)
endif()

set(asset_dir "${PROJECT_SOURCE_DIR}/bin")
set_target_properties(mapgen PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${asset_dir}>")
file(COPY font.ttf images DESTINATION "${asset_dir}")
configure_file(src/blur.frag "${asset_dir}/blur.frag" COPYONLY)
configure_file(src/mask.frag "${asset_dir}/mask.frag" COPYONLY)
install(TARGETS mapgen DESTINATION bin)
install(FILES font.ttf src/blur.frag src/mask.frag DESTINATION bin)
install(DIRECTORY images DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
  add_executable(mapgen-local-road-tests
    tests/local-roads.cpp
    src/TerrainMesh.cpp
    src/LocalDetail.cpp
    src/Vegetation.cpp
    src/SiteLayout.cpp
    src/LocalMap.cpp
    src/TownLayout.cpp
    src/TownWalls.cpp
    src/RoadMesh.cpp
    src/RiverGeometry.cpp
    src/Tributaries.cpp
    src/Shoreline.cpp
    src/Layers.cpp
    src/Walker.cpp
  )
  target_link_libraries(mapgen-local-road-tests PRIVATE libmapgen Threads::Threads SFML::Graphics)
  add_test(NAME mapgen-local-roads COMMAND mapgen-local-road-tests)
endif()
