# PC backend (experimental)

`./build.sh build linux|windows --source game` compiles the native PC runtime
to `build/linux/gtasa` or `build/windows/gtasa.exe`. It reads IDE/IPL and
streaming IPL placements, IMG archives, DFF meshes and TXD textures directly
from the original installation. No original assets are converted or copied.
Run it with the original game directory as the first argument, for example
`build/linux/gtasa game`. Linux requires SDL2 and OpenGL; Windows uses Win32
and OpenGL. WASD moves the camera, arrow keys look around, Space/Ctrl adjust
height, Shift moves faster, Alt walks, and Escape exits. The input mapping and
heading/blend control come from the same `src/game/pad.cpp` and
`src/game/pedmove_core.cpp` as on DS.

This is an explorable original-asset world, **not yet the full GTA game**.
The PC binary also links the shared animation evaluator/cache and a reader
for original IFP files, but does not yet animate CJ or call the full
`src/game` update loop.
It runs the shared GXT and zone readers against the original installation
and displays the zone name in the window title.
Shared population, vehicle handling, collision and entry/exit rules now have
platform-neutral records and compile for PC, but the executable does not link
or run these systems yet: readers for original peds, vehicles, COL data and a
shared world sector source are still required.
Character model setup/rendering, collision, vehicles, peds, missions, menus,
HUD, audio and saves still use the DS-only runtime. Do not describe this executable or the
web's original-only ZIP as a feature-complete playable port. The next step is
to split those gameplay systems away from their DS asset and GX dependencies,
then link the same shared implementation to this backend.
