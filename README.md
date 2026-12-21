## If you looking for Unity usage, you can found pre-alpha version [here](https://github.com/averrin/mapgen-unity)

# mapgen

Map generator based on Voronoi Diagram and Perlin noise

![screenshot](https://raw.githubusercontent.com/averrin/mapgen/master/mapgen_screenshot.png)

## Build from sources

Initialize the dependencies after cloning.

```sh
git submodule update --init --recursive
```

The viewer uses [SFML 3.1](https://github.com/SFML/SFML/releases/tag/3.1.0),
[ImGui-SFML 3.0](https://github.com/SFML/imgui-sfml/releases/tag/v3.0), and
[Dear ImGui 1.91.9b docking](https://github.com/ocornut/imgui/tree/v1.91.9b-docking).
CMake uses an installed SFML 3.1 when available and fetches 3.1.0 otherwise.

### Linux

Install CMake 3.28 or newer, Git, a C++17 compiler, and the development libraries
for libnoise, OpenGL, and X11. Building SFML from source also requires XRandR,
Xcursor, Xi, udev, FreeType, and HarfBuzz. On NixOS, enter a shell with the
dependencies.

```sh
nix-shell -p cmake ninja libnoise libglvnd libx11 libxrandr libxcursor libxi udev freetype harfbuzz
```

Build and launch the viewer from the repository root.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./bin/mapgen
```

On a scaled Wayland desktop, `./scripts/run-hidpi` runs MapGen in a private
XWayland window that follows the output's native resolution. It requires
`Xwayland` and `xauth`. The launcher defaults to `MAPGEN_UI_SCALE=2` for the
font atlas and UI. Set `MAPGEN_UI_SCALE` to match a different display scale.

### Windows

Use CMake 3.28 or newer, Git, and a C++17 toolchain. Configure with
`cmake -S . -B build` and build with `cmake --build build --config Release`.
Use a libnoise library and DLL that match your build architecture. Place the
libnoise DLL and any shared SFML DLLs in `bin` next to `mapgen.exe`.

### GUI layout

The map stays visible in the central workspace. MapGen, Objects, Weather, and
Simulation share a dockable sidebar. **Run simulation** creates roads, sea
routes, route markers, and additional landmarks. Press **U** to show or hide
the panels, **R** to generate another map, and **S** to save a map-only PNG
in the working directory. **W** toggles route markers, **A** toggles the
state-area overlay, and **B** enables water blur, which starts off.

Drag the map or use the arrow keys to pan. Scroll over the map to zoom around
the pointer. **+** and **−** zoom around the center, and **Home** fits the map.
The MapGen panel can also switch directly between zoom levels.

- **World** colors the land by country and shows capitals and major routes. The inspector reports
  state-wide population and settlement counts.
- **Regional** shows settlements, landmarks, and local routes. The inspector
  summarizes the selected terrain cluster.
- **Local** shows individual cell boundaries and exposes the selected cell’s
  terrain, climate, and economy data.

Terrain relief uses northwest lighting to shade the existing terrain colors.
**MapGen → Special layers → Terrain relief** toggles the shading.

At **×4** and above, the viewer streams and caches local parcels, streets,
buildings, wells, and vegetation. Neighboring land biomes blend near shared
edges. Trees, shrubs, and grass vary by biome and moisture. **MapGen → Info toggles → Vegetation** controls their visibility.
Parcels vary in size, with finer detail near roads and in towns.
Main roads and route markers follow a shared graph across cell boundaries.
After urban growth, cities divide travel and freight demand among accessible
markets. Population, specialization and route cost determine the load on shared
roads and affect their opacity, crossing choices and roadside settlements.
Local streets inherit the opacity of the main roads that feed them. Each town
uses one street plan across its urban cells. Large cities add secondary streets,
civic squares, markets, and denser street fronts. Ports and fishing villages
build piers along the shore, and forts, mines, farms, inns, caves, and lighthouses
have their own layouts. Slopes and waterways shape the street network.
Capitals and fortified settlements have castles and garrisons. Walls surround
major towns, with gates on their roads and openings where water meets the
perimeter. Wooded routes away from fortifications can hide bandit camps.
At close zoom, short tracks join rural buildings to the road network.
Watermills sit directly against accessible riverbanks, and windmills serve
farms and roads in open country. Rich deposits near roads have small mines.
Grazing country has fenced pastures, and wooded areas have hunting camps.
Livestock and game also contribute to the regional food supply. Busy roads get first choice of bridge sites. Wider crossings
cost more to build, so roads can share a bridge, ford a narrow reach with
gentle banks, or take a short dry route around a river end. Small streams
follow the terrain into rivers,
lakes, and the sea. Rivers end at the drawn shoreline, and
lake shallows and coastal shelves blend into the shore at close zoom. Open the
inspector with **I** and hover over a local feature to see its identity.
Right-click to keep that feature selected while panning.

Visible tiles load first. Panning also fetches detail ahead of the viewport
and limits how much geometry uploads each frame. PNG exports wait for the
visible detail. For a short streaming trace, launch with `MAPGEN_LOCAL_PROFILE=1`.

Run the local road and subdivision regressions with `ctest --test-dir build`.
With an X11 display, run `./build/mapgen-local-road-tests --streaming` for the
cache eviction and map reset checks.

At **×2** and above, the map shows province borders and names.
Use **MapGen → Info toggles → Province colors** to turn on province fills.
The inspector identifies the selected province on land. Select a province
under **Objects → Provinces** to highlight its cells on the map.
The map seed determines whether generation creates two, three, or four countries.

Press **I** to open the inspector and right-click to lock a selection.
Generation and simulation show overall progress and the active stage, with
completed route searches and economy ticks counted as they finish.
Urban growth depends on the food supplied by the countryside and trade,
access to routes, and wealth. The Simulation panel lists the largest city
in each country and counts countries with a city of at least 20,000 residents.
Growing cities can occupy neighboring cells. Hover over the built-up area
with the inspector open, or select the city in **Objects → Cities**.
Fishing villages form near productive coastal and lake waters. Simulation
places inns along roads and farmsteads on fertile land nearby. Their map
markers appear at **×2** and above.

The application and input lifecycle follows
[Hellfrost](https://github.com/averrin/hellfrost/tree/8c010343cabda18a53a23d50e98c9058fe09c361).
The workspace and panel responsibilities follow
[Warlock](https://github.com/averrin/warlock/tree/e8536c4968731ef75335fd838f70485db0abee99).
