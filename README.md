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

At **×2** and above, the map shows province colors, borders, and names.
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
