# Nintendo DS / DSi backend

`platform/nds/main.cpp`, `platform/`, `render/`, `assets/`, `hud/`, `mem/`
and the sub-screen renderer in `game/hud/` contain BlocksDS/libnds/GX-specific
code. `backend/math.h` provides libnds math to the shared game code, while
`src/platform/input.h` defines the logical button contract.
`Makefile.blocksds` links them with the remaining shared `src/` gameplay
sources; DS and DSi use the same backend with different profiles. Some game
sources still mix simulation with GX, DS audio or converted-asset access and
must be split before the PC backend can share the complete game loop.

The profile launcher produces SD deliverables under `build/nds/` and
`build/dsi/`; legacy `make` targets keep their original output paths.
