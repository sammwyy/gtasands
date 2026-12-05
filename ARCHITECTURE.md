# gtasads architecture

Reference map of the code base so work can start without re-reading every file.
Build/run/test commands and working rules live in `AGENTS.md`; this file is the
"what is where and how does it work" part. Keep it current when a system changes.

## 1. Big picture

```
PC install --C asset_build sync--> game/ --C asset_build convert--> nitrofs/ --ndstool--> build/fat-gtasads.{nds,dsi}
                                                                         |                 build/gtasads.{nds,dsi} + build/gtasads/ (SD)
ARM9 runtime (src/ + platform/nds/): boot -> intro movies -> title -> frontend menu -> loading jobs -> INGAME loop
PC install --engine/original_world.c--> platform/pc/ OpenGL world explorer (no offline asset conversion)
```

- Top screen = main engine, 3D (`render/`). Bottom screen = sub engine, 2D: either the
  software-rendered GTA HUD (`game/hud/`) or the text debug console (`hud/debugui`), SELECT toggles.
- `make build` produces four ROMs: `fat-` embeds NitroFS, unprefixed ROMs use
  `build/gtasads/` on SD. `.nds` is DS, `.dsi` boots DSi mode (16 MB RAM,
  134 MHz ARM9). `build/asset_run` creates isolated melonDS profiles per variant,
  with separate SD roots containing only `gtasads/` (not the asset cache);
  DSi emulation reads DSi BIOS, firmware and NAND dumps from
  `build/emulator/firmware/` or the local melonDS configuration. melonDS needs
  DSi SD emulation enabled even for the embedded NitroFS DSi ROM (`run`); that
  profile has an empty SD root, and its assets still come from the ROM.
- Code is a port of gta-reversed (`third_party/gta-reversed/source/game_sa/`, reference only,
  never compiled). Same class/function names in comments (`CTimeCycle::CalcColoursForPoint`) so
  the original can be found by grep. RenderWare calls are replaced by our GX code + DS formats.
- BlocksDS v1.24.0 is the sole toolchain: the root `Makefile` uses a local SDK
  or the pinned Docker image and `Makefile.blocksds` builds DS/DSi, NitroFS/SD.
  The ARM7 core is `arm7_minimal.elf`, audio uses BlocksDS/libnds channels,
  filesystem access uses a `device_io_t` device named `game:` to route
  read-only asset paths to NitroFS, DSi SD or DLDI FAT, and picolibc keeps
  its own heap above STREAM TLSF. All four ROM variants compile without
  warnings; DSi release SD and embedded reach the game in melonDS 1.1,
  while DEBUG DSi SD marker writes hang due to its SD/MMC emulation bug.
  For FAT lookup caches, `fs::initLookupCache` strips the `game:` device bits
  from `fileno()` and maps to the underlying FAT descriptor before calling
  BlocksDS `fatInitLookupCache`; passing the wrapper descriptor directly
  fails. An unavailable cache falls back to normal reads.

### Target harness

- `build.sh` / `build.cmd` compile `tools/portable/harness.c` as a native C
  launcher (`build/harness`), which reads the strict flat `profiles/*.conf`.
  `./build.sh list` lists targets; `./build.sh nds` is shorthand for build.
  `./build.sh build nds|dsi --source game` writes
  `build/{nds,dsi}/gtasads.{nds,dsi}` and the respective
  `build/{nds,dsi}/gtasads/` SD asset trees. `assets TARGET` runs only asset
  preparation. The profile's `artifact` names the output; `package` describes
  web distribution, not a CLI ZIP action. Existing `make` targets still write
  the legacy paths under `build/` and `nitrofs/`.
- `linux` and `windows` profiles validate original game files without
  converting or copying them. `build linux|windows` compiles the experimental
  PC world explorer to `build/linux/gtasa` or `build/windows/gtasa.exe`.
  It loads original gta.dat/IDE/IPL/IMG/DFF/TXD files at runtime, with SDL2 +
  OpenGL on Linux and Win32 + OpenGL on Windows. The executable currently
  supports world exploration and the shared in-game clock, but not the DS
  player, physics, HUD, missions, audio or save system. It must not be called
  a gameplay-equivalent GTA port. Additional console profiles can be listed
  before a backend exists, but unsupported platforms refuse CLI builds and
  are withheld from the browser selector.
- `build/harness export-web` generates `web/profiles.json` from the same
  profiles for the browser target selector. The installer retains its DS/DSi
  conversion + SD ZIP path and adds original-only Linux/Windows ZIP64 exports
  (paths normalised to lowercase). ZIP export is a web workflow; these PC
  archives have no executable. Those require a streaming file-save browser;
  the original files stay local.
  CLI conversion, profile dispatch, TOML manifest export, emulation setup and
  release ROM verification now run in C; browser I/O/ZIP intentionally uses JS.
  Legacy Node tools remain for optional diagnostics and browser parity tests,
  not production builds.

## 2. Source layout (`src/`, `engine/`, `platform/nds/`, `platform/pc/`)

`Makefile.blocksds` auto-discovers C++ sources under `src/` and
`platform/nds/`. Hardware-specific entry point, filesystem, GX render,
DS-native asset readers, sub-screen HUD, audio I/O and memory allocator
live in `platform/nds/`. The remaining `src/game/` code is not all generic
yet: world streaming, entity draw and other systems still combine game
rules with GX or converted DS formats and need extraction before reuse on
PC. `engine/types.h` isolates common integer types; `src/platform/input.h`
defines logical buttons shared by game code and backends. `src/game/pad.cpp`
and `src/game/pedmove_core.cpp` are compiled on PC and NDS: both targets use
the same input mapping and stick-to-heading/turn/blend calculations. The PC
backend still lacks the full shared player/world update loop. `game/trig.h` and
`game/fx.h` delegate inline operations to `platform/{nds,pc}/backend/math.h`,
keeping hardware-accelerated math calls outside `src/`. `engine/clock.h` is
linked into the DS game and PC explorer. `engine/original_world.c` uses the
shared portable C parsers to read original PC game files without an
asset-conversion step.
The fixed-point animation sampler and LRU cache in `src/game/anim.*` and
`animstore.*` now use neutral skeletons and opaque clips. DANM directory
decoding lives in `platform/nds/assets/anim_source.cpp`, and inlined DS
track accessors retain zero-copy playback. PC links the same evaluator/cache
with a reader for original ANP3/ANPK IFP files and `anim/anim.img` entries;
it builds track descriptors in memory, not converted assets on disk. The
explorer still has no animated character or shared player/world frame loop.
`src/platform/files.h` resolves logical `game:/` reads per backend; shared
GXT loading and `info.zon` zone queries now run on both targets. The PC
explorer uses those same data readers for its current-zone window title,
while NDS retains the registered NitroFS/SD device.
`src/game/peddata.*` and `vehicledata.*` now declare logical population,
road-graph and handling records and keep their selection/query rules shared.
The DPED/DVEH file readers and table caching live in
`platform/nds/game/{peddata,vehicledata}_source.cpp`; their fixed-size
records are checked against DS wire layouts. Water level/intersection math
remains in `src/game/waterlevel.cpp` while GX water drawing is in
`platform/nds/render/water.cpp`. `src/game/pedanim.cpp` uses the neutral
animation skeleton and is linked by both targets, though PC has not yet
connected its character model/renderer or its population/vehicle simulation.
`src/game/skidmarks.cpp` keeps registration, trail geometry and fading state;
`platform/nds/render/skidmarks.cpp` owns GX drawing and the debug option.
The shared state reads elapsed milliseconds through `src/platform/uptime.h`.
PC supplies a monotonic millisecond/frame-clock adapter; NDS uses vblank ticks.
PC window loops submit logical button state to `platform/pc/platform/input.cpp`;
the existing explorer uses this same `input::State` as shared `pad.cpp`.
`src/game/entryexits.cpp` now owns the transition state machine and marker/fade
decisions, with DENX loading in `platform/nds/game/entry_source.cpp`, GX marker
and sub-screen fade in `platform/nds/render/entryexits.cpp`. PC still needs
an original entry/exit data reader and shared world/collision/player backends.
Collision BVH traversal, near-instance streaming, ground/cast/sphere queries
and statistics now live in `src/game/collision.cpp`, using compact logical
records (`collision_types.h`), compile-time math/perf backends, and a
`collision_source` reader. DWLD offsets and wire layout checks live in
`platform/nds/game/collision_source.cpp`; all GX registers for collision
debug drawing are in `platform/nds/render/collision_debug.cpp`. The PC
original-COL reader and PC `world::SectorView` producer are still missing.
DWLD raw offsets are now exposed only by `platform/nds/game/world_file.h`,
not the shared world contract; world loading/rendering still need separation.

| Path | What |
|---|---|
| `platform/nds/main.cpp` | DS AppState machine (TITLE/MENU/LOADING/INGAME), per-frame order (see 3.) |
| `platform/nds/platform/video.*` | screen/VRAM setup, projection constants (`FOV_Y`, `NEAR_PLANE`, `FAR_PLANE`, `TAN_HALF_FOV_*`), per-frame render environment (fog, clear colour, manual translucent sort) applied in vblank, `depth15()` z-buffer helpers, DEBUG `requestCapture()` screenshots |
| `src/platform/input.h`, `platform/nds/platform/input.cpp` | shared logical buttons and DS key/touch polling/edges (`consumeEdges`) |
| `platform/pc/platform/input.cpp` | PC logical button/edge adapter fed by the window loop |
| `src/platform/save.h`, `platform/nds/platform/save.cpp` | neutral mission progress contract; DS-only SD path and versioned binary codec |
| `src/platform/scripts.h`, `platform/nds/platform/scripts.cpp` | prologue availability query; SCM binary validation outside shared missions |
| `src/platform/files.h`, `platform/{nds,pc}/platform/files.cpp` | logical game resource open; DS device or PC original directory |
| `platform/nds/platform/fs.*` | Native `device_io_t` registered as `game:`; forwards reads to NitroFS or SD/DLDI, debug `fsok` marker |
| `platform/nds/platform/timing.*` | timers 0+1, `vblanks()`, `ticks()`, `usSince()`, per-section CPU (`SEC_3D/SIM/HUD`) |
| `src/mem/`, `platform/nds/mem/` | shared allocator interface/TLSF and DS memory regions/allocator |
| `platform/nds/assets/ds_formats.h` | every DS binary layout (mirrors the portable C writers, static_asserts) |
| `platform/nds/assets/pack.*` | DSPK reader (sorted FNV-1a TOC) |
| `platform/nds/assets/texture.*` | DTEX -> VRAM, `tex::Group` (FRONTEND / GAME / WORLD) for bulk unloads |
| `platform/nds/assets/txdfile.*` | loose DTXD read per entry into scratch (never whole) |
| `platform/nds/assets/model.*` | DMDL parsed view (`mdl::Model`, geometries, skin) |
| `platform/nds/assets/anim_source.cpp` | DANM directory and clip reader for shared animation cache |
| `platform/nds/game/peddata_source.cpp`, `platform/nds/game/vehicledata_source.cpp` | DS DPED/DVEH binary readers, streaming tables and cache |
| `platform/nds/game/entry_source.cpp`, `platform/nds/render/entryexits.cpp` | DENX deserialization and GX entry marker/fade |
| `platform/nds/game/collision_source.cpp`, `platform/nds/render/collision_debug.cpp` | DWLD COL wire reader and GX debug visualization; simulation is shared |
| `platform/nds/game/intro.*` | DS-only DVID playback with DMA audio, GX textures and vblank waits |
| `platform/nds/render/water.cpp` | water GX draw; level queries remain in shared game code |
| `platform/nds/render/skidmarks.cpp` | GX trail drawing; registration/fading remain in shared game code |
| `platform/nds/render/renderer.*` | top-screen frame: chase camera, sky, CJ, streamed map (`world::draw`), placeholder ground/boxes (only without world.dwld or REND toggle), weather FX |
| `platform/nds/render/sky.*` | sky polys, sun/moon/stars/clouds/rainbow/flares, fog setup, rain/sand streaks |
| `platform/nds/render/gxlist.*` | packed GX display list builder + DMA `callList` |
| `platform/nds/render/sprite2d.*` | 2D quads on the 3D engine (frontend, loading screen), virtual 640x480 |
| `platform/nds/render/overlay.*` | debug geometry on top of everything with a 1-px dark outline (skeleton, collision), section 6c |
| `game/player.*` | player state snapshot + CClock + controls glue, chase camera, weapon cycling, jump/fight/crouch/combat-roll/swim/underwater-dive/wall-climb/parachute/moving-vehicle-bailout, auto-lock-on + sniper zoom, `CWanted` + `BUSTED`/`WASTED` nearest hospital & police station respawns (`CRestart`) |
| `game/weaponmodel.*` | streamed 3D equipped weapon model (`gta3.dspk`) attached to CJ's `BONE_R_HAND`, visible 3D bullet tracer ribbons, muzzle flashes, physical projectiles (grenade/molotov/RPG rocket + explosions & fire pools), spray/flame cones, lock-on 3D diamond reticle and 3D parachute canopy |
| `game/pedmove.*` | locomotion (PlayerControlZelda, SetRealMoveAnim-style blends), reusable for AI |
| `game/pedmove_core.*` | hardware-independent heading, movement blend and turn shared by PC/NDS |
| `game/pad.*` | CPad-lite (PC keyboard mode mapping) |
| `game/cj.*` | CJ assembly (CClothesBuilder), GX skinning, anim slots, ped light tint |
| `game/anim.*`, `game/animstore.*` | skeleton sampling/blending; target-provided clip streaming and shared LRU |
| `game/timecycle.*` | CTimeCycle/CColourSet port (timecyc.dat) |
| `game/weather.*` | CWeather port |
| `game/streaming.*` | open packs (`g_models` gta3, `g_player`, `g_anim`) |
| `game/world.*` | streamed map: DWLD sector window, map model/texture streaming, GX list compile, culling + draw (section 6b) |
| `game/entryexits.*` | IPL entry/exit table (DENX v3), marker, session-only unlock bit and area transitions with fade/preload |
| `game/missions.*` | Limited translation of stock SCM mission IDs 2 (`INTRO`) and 11 (`INTRO1`), objective radar blip, authored house gate, versioned SD progress |
| `game/scm_vm.*`, `game/scm_host.*`, `game/scm_opcodes_table.inc` | Complete compact GTA SA SCM bytecode VM (6-chunk `main.scm` + `VER2` `script.img` streamed scripts, 44 KB lazy globals, 16/32 KB LRU page cache, 32 threads, all 20 SA param/array/string types, 230+ core opcodes + 5.2 KB ROM metadata table covering all 2,637 stock SA opcodes `0x0000..0x0A4E`) and DS runtime host bridge (peds, vehicles, objects, collectible pickups, red 3D mission spheres, entry-exits, stats, cutscenes, blips, GXT/Mission Passed) |
| `game/cutscene.*` | In-game cinematic timeline: bounded camera shots, fades, captions, skipping and simulation/audio pause; callable from missions |
| `game/vehicledata.*`, `game/vehiclemodel.*`, `game/vehicle.*`, `game/vehphys.cpp`, `game/vehicleint.h`, `game/fx.*` | vehicles (section 6d): logical handling/selection, still-DS-specific model streaming + lit GX lists, shared-intent fixed-point physics, damage / fire / explosion / debris / lights |
| `game/peddata.*`, `game/pedmodel.*`, `game/pedanim.*`, `game/peds.*` | random peds (section 6e): logical zone/path lookup and anim slots, still-DS-specific model streaming, CPopulation / CPopCycle / ped tasks / interactions |
| `game/waterlevel.*`, `game/skidmarks.*` | CWaterLevel (water.dat polygons, level query, flat surfaces), CSkidmarks |
| `game/collision.*` | map collision: per-model COL records streamed from world.dwld, near list, segment cast / ground probe / sphere push, debug overlay (section 6c) |
| `game/loadscreen.*` | CLoadingScreen + resumable init jobs |
| `game/zones.*` | info.zon -> zone GXT names |
| `game/sfx.*`, `game/intro.*` | frontend audio entity (menu beeps, whoosh, loading tune) on `src/audio`; DVID movie player |
| `audio/` | audio engine (section 8b): hardware channels, bank/sound cache, sound manager, stream channel, ped / weapon / weather / vehicle entities, ambience tracks, SD radio, audio zones |
| `game/menu/` | CMenuManager port (PC screens table minus Quit in title/pause) |
| `game/text/` | CText (GXT), CFont |
| `platform/nds/game/hud/` | CHud/CRadar ports on a CPU framebuffer (`subfb`), `hudtex`, `hudfont` |
| `game/debugopts.*` | `dbg::opts` runtime switches edited from the debug UI |
| `platform/nds/hud/hud.*` | bottom-screen owner: GAME (chud) vs DEBUG (console), log ring, DEBUG hudok marker |
| `platform/nds/hud/debugui.*` | touch tabs LOG / PERF / MEM / GAME / REND / SKY / CHTS |
| `platform/pc/` | original-format world reader, Linux SDL2/GL and Windows Win32/GL frontends, interactive free-roam camera (not gameplay parity) |

Other dirs: `tools/` (C/WASM asset pipeline, C target launcher, `hosthud/` host HUD harness, `dldi/`, `dsshot.mjs` optional DEBUG screenshot -> PNG), `profiles/` (build/asset modes), `platform/` (native backends), `game/` (gitignored PC
files), `nitrofs/` (gitignored output), `build/` (ROMs, SD directory, `tmp/` per-variant objects,
isolated emulator profiles, `assets_cache/`, reports, previews).

## 3. DS frame loop (`platform/nds/main.cpp`)

```
timing::frameStart; input::poll
state transitions (title -> menu -> loading -> ingame), SELECT = toggle bottom screen, START = pause menu
video::beginFrame()                 // resets render env: no fog, default clear, auto sort
  menu | loadscreen::draw | renderer::draw (+ cutscene overlay)      -> SEC_3D
INGAME && !menu: cutscene::update; col::update; player::update (60 Hz steps: on foot / car task, veh::step);
                 weather::update; timecycle::update; world::update; veh::update      -> SEC_SIM
                 (while a cutscene plays, only timeline, streaming, weather and timecycle advance)
hud::draw()  (CPU framebuffer in RAM / debug console)                  -> SEC_HUD
timing::frameEnd
video::endFrame()   // glFlush(manual sort?) ; swiWaitForVBlank ; apply fog/clear registers
world::vblank()     // staged map textures -> VRAM while the 3D engine is idle (any state)
vehmdl::vblank()    // staged vehicle textures (asks world::evictTexture when VRAM is full)
hud::present()      // DMA bottom framebuffer to VRAM C inside vblank
```
Rendering happens before the simulation step, so draw uses last frame's sim/timecycle state.
Simulation is fixed-step 60 Hz (one `updateMove` per elapsed vblank, max 4).

## 4. Render engine (top screen)

### Coordinates and ranges
- SA world: x east, y north, z up, metres. GL: x east, y up, z south -> `GL = (x, z, -y)`.
- DS matrices are s20.12 and `v16` vertices are 4.12 (+-8). Never emit absolute SA coords:
  everything is drawn in **player-local** space (origin = player x,y at ground z). Larger things
  use a scale matrix (ground cells: `glScalef(8)`, weather FX: `glScalef(4)`).
- Chase camera (`renderer::draw`): yaw 0 looks north, eye south of CJ on a sphere of
  `player::camDist()` (= `dbg::opts.camDist` shortened by the camera collision) around
  `viewZ() + CAM_LOOK_H`; pitch > 0 looks down. View = `Rx(pitch) Ry(-yaw) T(-eye)`.
  The GL origin is (player x, y, `player::viewZ()`): CJ's feet z, smoothed.
  Camera basis in GL world space: right `(cos y,0,-sin y)`, up `(-sin p sin y, cos p, -sin p cos y)`,
  forward `(-cos p sin y, -sin p, -cos p cos y)` (see `sky::draw`).
- Projection: `gluPerspective(60, 4:3, 0.1, 200)` (`video::` constants; `sprite2d::endFrame`
  restores it). Z-buffering (not W): depth15 = z/w * 0x4000 + 0x3FFF, very non-linear.

### Draw order in `renderer::draw`
1. `sky::draw(view)` - latches fog/clear/manual sort, draws sky polys + sprites with
   constant-depth projections (see 5.), restores the projection.
2. world light (`timecycle::worldLight`, darkened by `WetRoads`) for map/placeholder geometry,
   ped light (`timecycle::pedLight`) -> `cj::setLight`.
3. view matrix, `cj::draw` (first, so the polygon budget never drops CJ; skeleton overlay inside;
   `cj::drawBasis` with the car matrix while CJ is attached to a car), `veh::draw` (own light0),
   `col::drawDebug` (REND collision overlay, before the map so the map budget yields to it),
   light0 = world light, `world::draw` (section 6b), placeholder ground grid + boxes only if there
   is no world, then `sky::drawWeatherFx`.

### GX display lists (CJ)
- Each CJ part is compiled once (`cj.cpp buildPart`) into a packed list: POLY_ATTR, COLOR,
  BEGIN, then per vertex MTX_RESTORE (when the bone slot changes), TEXCOORD, VTX_16.
- Matrix stack slots: bones from slot 30 down (max 16 per part), entity matrix in slot 14,
  `glPushMatrix` uses the bottom. Per frame the CPU only computes `entity*world*invBone` per bone
  and stores it; the list is DMA'd (`gx::callList`, FIFO DMA, waits for other DMA channels).
- `gx::ListBuilder::words()` gives the index of the last parameter -> lists can be patched in place
  (CJ material colours for lighting: `colorAt[]`, then `DC_FlushRange` of the word).
- Skinning = one dominant bone per vertex. After the pose blend, `shoulderBoneRotation` is applied.
- CJ (and the map) are CCW-front like RW (checked on the dffs): `POLY_CULL_BACK`, which halved CJ
  from ~1200 to ~450 drawn polys. Sky/sprites stay `CULL_NONE`.
- Vehicles: slot 11 = view, slot 10 = car body (section 6d).
- Matrix slot 13 holds the view while the map draws (`MATRIX_RESTORE` + `MATRIX_MULT4x3` per
  instance), slot 12 while the collision overlay draws; CJ uses 14..30.
- Lists that write `TEXIMAGE_PARAM`/`PLTT_BASE` themselves (map) must leave both registers at 0 and
  call `glBindTexture(0, 0)` afterwards: libnds caches the bound texture and skips redundant binds.

### Translucency / hardware rules worth remembering
- Polygons with alpha 1..30 or an A3I5/A5I3 texture are translucent: drawn after opaque, do not
  write depth (POLY_ATTR bit 11 off), and a translucent pixel is NOT drawn over a translucent pixel
  with the same polygon ID -> give overlapping sprites different `POLY_ID`s.
- Default translucent order is hardware Y-sort; `video::setManualSort(true)` (renderer does it)
  makes it submission order.
- DISP3DCNT (fog enable), fog table/colour/offset and clear colour are read while the engine
  renders the previous flush -> never toggle them mid-frame; use `video::setFog/setClearColor`
  (written right after the vblank in `endFrame`).
- Fog needs `POLY_FOG` per polygon (ground, boxes, CJ lists have it; sky/sprites do not).
- No additive blending on DS. PC additive sprites are converted by the pipeline
  (`texture.additive`: alpha = max(r,g,b), colour normalised) and drawn with polygon alpha =
  max channel and normalised vertex colour (`sky.cpp additive()`), ~ dst + c over dark skies.
- A triangle with a repeated vertex renders as a 1-px line (skeleton overlay, rain, streaks);
  polygon alpha 0 = wireframe (collision overlay: one polygon per outlined triangle/quad).
- Palettes: `tex::load` pads every palette to 8 colours (4 for PAL4) = the 16 B / 8 B palette
  alignment. libnds 2.0 `vramBlock_examineSpecial` underflows on a free gap smaller than the
  alignment padding and returns an address on top of a live palette (streamed map textures then
  overwrite each other's colours). A texture whose palette can't be allocated fails to load.
- Budget: 2048 polys / 6144 verts per frame. Grove Street spawn: sky ~100 + CJ ~450, map up to
  `dbg::opts.worldPolys` (1800 total), weather FX after it.

## 5. Time cycle, weather and sky

- **Clock** (`player.cpp`, CClock): 60 vblanks = 1 game minute at `dbg::opts.clockRate` 1
  (0 = frozen, 10, 60). `player::clockSeconds()` (0..59), `minutesToday()` (fractional),
  `setClock(h, m)`. New game 12:00, day 1/1.
- **CWeather** (`game/weather.*`): state in `weather::g`. Region from position every 16 frames
  (LA/SF/LV/DESERT/DEFAULT, `findRegion` = original boxes); 64-entry lists per region (bytes,
  verbatim from `Data/Weather.def.h`). `interpolation = (sec/60 + min)/60`; when it wraps (new
  hour) old = new and new = forced type or the next list entry. Derived each frame: rain,
  sandstorm (step_to with time-varying intensity), cloudCoverage, foggyness(SF), extraSunnyness,
  rainbow, sunGlare, heatHaze, wetRoads, wind/windClipped/windDir (gust tables), lightning
  bursts (rainy old+new), traffic light brightness, rain particle strength.
  API: `forceWeather` (next hour), `forceWeatherNow`, `releaseWeather`, `debugFlash`.
- **CTimeCycle** (`game/timecycle.*`): `timecyc.dat` = 23 weathers x 8 samples
  (0,5,6,7,12,19,20,22 h), 52 columns, parsed by a loading job (one weather per slice, PERM
  ~10 KB, parsed once per boot; short lines keep the previous values like the original).
  `Colours` is a flat byte struct + s16 farClip/fogStart so blends are an 8-bit integer loop:
  time blend per weather -> LA smog fades into the clear type with camera altitude -> weather
  blend. Also `vectorToSun()` (one turn per day), below-horizon grey, `dayNightBalance()`,
  `pedLight()` (GetLightingFromCol: avg ambient + street surface light day 15/night 5, times
  amb_obj + 0.75*illumination), `worldLight()`. Lightning flash -> white horizon/fog, full ped light.
  Not ported: timecycle boxes, extra colours, underwater/tunnel, post-FX.
- **Sky** (`render/sky.*`):
  - Constant-depth projection trick: z row = -k * z_eye, w = -z_eye, so every vertex has
    z/w = k (4095/4096 for sky polys, 4094/4096 for sprites): behind all world geometry
    (anything nearer than ~160 m), in front of the clear plane, never far-clipped. Geometry is
    placed 2 units from the eye (sizes in v16 range), perspective makes distance irrelevant.
  - `renderSkyPolys` = CClouds::RenderSkyPolys (top->horizon gradient, horizon band, below-horizon
    grey, ceiling, floor) oriented by the camera heading.
  - Sprites (coronastar/coronamoon/lunar/cloud1 from `models/particle.txd`, ~3 KB VRAM):
    moon (00:00-07:20, phase via the lunar mask drawn in sky colour), R* logo stars (22-06),
    12 low clouds, rainbow, shooting star (0-5 AM, extra sunny), sun core + corona (sizes from
    timecyc x10 values / (farClip*0.95)) and the 26-sprite sun lens flare. Sizes convert from
    CSprite::CalcScreenCoors units with `SPRITE_K = 2*tan(hfov/2)*dist`.
  - Fog: linear fogStart..farClip scaled to the DS view distance `dbg::opts.fogView` (default
    140 m), colour = sky bottom, 32-entry table built in depth15 space only when inputs change.
  - Weather FX: fixed-point (1/256 m) world-space drops in a box wrapping around the camera,
    gravity + wind, motion streaks, ground splashes; sandstorm dust uses the same loop.
    One BEGIN, one polygon ID, <= 72 lines + splashes.
- **Debug SKY tab**: clock (+/-h, rate || x1 x10 x60), weather old>new %, region, forced, pick +
  next hour/now/auto, presets (sun/cld/rain/fog/sand), live weather values, sky colours, fog view
  +/-, ped light, toggles sky/sprites/fog/weather fx/ped light, lightning test.

## 6. Player, camera, animation

- `player::update`: pad -> fixed 60 Hz steps of `updateMove` (aim, PlayerControlZelda via
  `pedmove::control`, sprint energy, weapons, `updateAction` for jump/punch/land state machine,
  root motion from `cj::rootDelta` rotated by heading) + `collide()` (section 6c), then `viewZ`
  smoothing and the camera collision, clock tick, stats, zone lookup. `g.z` = CJ's feet (the
  ped origin of the original is 1 m higher: the old SPAWN_Z 13.5 is the feet at 12.35).
- Camera (keyboard mode): touch drag orbits (yaw/pitch). `followCam` (beta speed spring) swings
  behind CJ while he moves, but only when `camFollows()`: with stick input, only if the stick has
  no backward component (walkUD >= 0); with no input, if |heading - camYaw| < 1.9 rad. Stick back
  makes CJ turn and walk at the camera, which does not spin. Never decide this from CJ's heading
  while the stick is held: the stick is camera-relative, so a turning camera drags the target
  heading and CJ walks in circles (feedback loop).
- Locomotion details: `pedmove.*` (blend = |stick|/60, idle/walk/run/sprint weights,
  phase-synced cycles, run_stop/R). Anim clips: `animstore` streams per clip from DANM v2
  blocks, refcounted, LRU over `budget::ANIM_CACHE_BYTES`; 27 on-foot clips are pinned (~100 KB).
- CJ assembly follows CClothesBuilder: torso clothing dff is the whole torso (+arms/neck),
  textured with player_torso + clothing composite (PlaceTextureOnTopOfTexture); hands share it.
  Outfit presets `cj::setOutfit`, fat/muscle scale bones and pick the motion group.

## 6a. Script mission translation (`game/missions.*`)

- The prior invented three-mission chain is removed. The loading job validates the
  actual `data/script/main.scm` SA header/mission table and script names at mission
  offsets 2 (`INTRO`) and 11 (`INTRO1`) before enabling gameplay. No generic opcode VM
  exists yet: this is a **partial native translation**, not execution of the original
  mission bytecode and not the complete campaign. Unsupported mission 12 (`INTRO2`,
  Ryder) is explicitly marked as such and cannot be completed.
- New games start from the original `INTRO` police drop at Jefferson (2239,-1262)
  at 06:30 with $350, and spawn its BMX at (2246,-1263). The authored Johnson house
  destination advances the prologue. `INTRO1` (Big Smoke) starts at the Johnson house,
  skips unavailable cutscenes to the original funeral bicycle segment at (970,-1108),
  and uses the script's actual bike route via East LS (1644,-1051), Idlewood (1891,-1348),
  back to Grove Street (2494,-1670). Bike destruction/death fails and permits retry;
  after completion, CJ's IPL house and its map icon unlock, as in `INTRO1_18188`.
  NPC companions, enemy pursuit, scripted cutscenes/animation, voice lines, respect
  and all later missions remain unported; the route is **not** full mission parity.
  `QUICKTEST=1` keeps the existing Grove spawn for performance test compatibility.
- `sd:/gtasads_missions.dat` (or `fat:`) stores a 64-byte version-3 CRC32-checksummed
  snapshot (0..2 completed scripts, cash, player position/heading/area, clock,
  health/armour, equipped weapon/ammo) with backwards-compatible v2 reading. The wire
  layout, CRC32 and SD/FAT access belong to `platform/nds/platform/save.cpp`; gameplay
  sees only `save::Progress` and `save::ReadStatus`, and the pause menu's Save action
  writes it directly via `missions::saveNow()`. Invalid saves reset progression.
  Active missions restart from their trigger after reboot; interior stack, full weapon
  slots, SCM globals and script-created entrances are not yet saved.
  `CHTS > WORLD` still overrides access for the current session only.

## 6aa. In-game cinematics (`game/cutscene.*`)

- `cutscene::start` accepts a caller-owned, static array of at most 16 timed
  camera shots (eye, look-at, caption). The bounded timeline interpolates
  both camera vectors per frame and exposes `view()` to `renderer::draw`;
  it uses player-local GL coordinates so world-space SA positions cannot
  overflow DS geometry registers. Top-screen letterbox bars and short fades
  use `sprite2d`; bottom-screen captions use `hudfont` on the RAM framebuffer.
- While active, `main.cpp` advances the timeline but suspends player, vehicle,
  population and mission simulation; world and collision streaming keep
  running. Ambient game audio is suspended and restored; A/B/START skips after
  a short guard period without triggering the pause menu. The normal chase
  camera, HUD and controls return automatically when the shots finish or skip.
  Skipping PROLOG1 also resets the world from interior area 14 to exterior area
  0 before streaming resumes at CJ's restored spawn; otherwise the exterior
  remains invisible after the skip.
  `missions.cpp` starts a short funeral-area camera sequence after the
  Jefferson preload for `INTRO1`, before allowing the BMX objective.
- This is a reusable scene controller, **not** the full `CCutsceneMgr` or
  an SCM VM. On a new game, `jobCutscene` places CJ in the airport interior
  (area 14) and preloads the original `PROLOG1` camera, `csplay` animation,
  cast and taxi. Natural completion returns CJ to the saved spawn, then a
  separate short black loading job changes to exterior area 0, preloads
  collision/world/cast/vehicles and starts `PROLOG3` (~80 s). A skip in either
  scene ends the whole prologue, releases its cast/vehicles and restores the
  saved CJ spawn, HUD, audio and population. Without the optional original
  resources, the new game falls back to PROLOG3 or starts gameplay.
- The eye/target camera tracks (up to 128 keys each) plus horizontal FOV (converted
  to 4:3 vertical FOV) and roll tracks and timed captions come from the original
  `.dat` and `.cut`; GXT captions use the original `INTRO1` mission table in
  `american.gxt`. Camera positions, FOV and roll interpolate with the original cubic
  spline handles, falling back to linear interpolation at invalid/discontinuous
  handles. Following `CCutsceneMgr::SetupCutsceneToStart` (`ms_cutsceneOffset.z += 1.f`),
  all cutscene objects (`csplay`, cast, props and vehicles) share the `+1.0 m` Z offset
  relative to the camera origin without per-ped `lift` bias, and `csplay` evaluates its
  full root track without `IDLE_stance` crossfade drift while the GL/streaming anchor
  follows the active shot target. `PROLOG1` loads the cutscene-specific `csstew`,
  `csbogman` and two `cssuitcase` instances from `models/cutscene.dspk`; `PROLOG3` plays
  Tenpenny, Hernandez and Pulaski using stock ped meshes, plus original `cs9mm`,
  `cshandcuff`, `csmoneystck` and `csgizmo` prop meshes. Rigid props are converted to
  skinned HAnim nodes offline, with their nameless ANPK bone tracks assigned in original
  node order. Actors outside the active camera FOV cone are not posed/submitted, leaving
  DS polygons for the scene backdrop. The original `cstaxi92` and `cscopcarla92` DFF/TXD
  models render through the vehicle model streamer with full 3D root orientation and
  neutral wheel height; wheel/door/body sub-tracks are not applied. Large interior/facade
  shells (`airport_int2`, `airport_front`) fall back to STREAM during GX list compilation
  when exceeding the 128 KB scratch cap and remain eligible to draw when the camera sits
  inside their bounding sphere.
- `tools/portable/ifp.c` converts CUTS.IMG ANPK into streamed DANM. For tracks
  whose root travels farther than the older +/-32 m format, DANM v3 stores
  a per-sequence `transShift`; v2 remains readable. `make sync`
  extracts selected `.cut/.dat/.ifp` from `anim/cuts.img` and the selected
  DFF/TXD files from `models/cutscene.img`, keeping PC binaries out of git.
  The extracted CUTSCENE audio streams for PROLOG1 (track 706, ~22.37 s) and
  PROLOG3 (708, 80 s) become mono ADPCM in `cutscene.dsst`; the converter
  checks the OGG header and realigns offsets when the source CUTSCENE pack
  differs from `TrakLkup.dat`. Both voices start with their respective scene,
  and stop on skip/completion. Current assets occupy ~389 MB / 448 MB.
- Remaining fidelity gaps: prop-to-hand attachments (for later cutscenes that
  use `attach`), cutscene-exclusive cop body meshes, and secondary vehicle/face
  animations are not drawn. Scripted dialogue/actions following PROLOG3 and
  INTRO1a/b are not executed by an SCM VM yet. No complete original campaign is implied.

## 6b. Streamed map (`game/world.*`)

CWorld + CStreaming + CRenderer, heavily reduced. CFileLoader runs offline (section 10): the
runtime only reads `data/world.dwld` (DWLD, `ds_formats.h`).
- **Data in RAM**: header, 8 B/model (draw distance, radius, tobj hours and a
  detail category derived from the name while the model table loads), the WorldTxd table
  (name + txdp parent), `slotOf[model]`. Model names are read (36 B) when a model loads.
- **Sector window**: 50 m sectors within `fogView + 40` m of the current sector's centre
  (re-evaluated only when the player crosses a sector edge, <= 2 sector reads/frame, innermost
  rings first). Instances are 40 B (DWLD v6: per-instance area), rotation rows pre-converted to GL axes on load;
  each sector keeps a bounding sphere. Only a genuine jump by more than a window radius
  discards the obsolete model/texture cache. Crossing a sector while STREAM memory is tight
  never clears the whole world: old slots are evicted gradually, and smaller DMDLs can still
  load even if the largest free block is below 64 KB.
- **Scan** (in `draw`, ~1.7 ms for ~700 instances): sector sphere vs range/frustum, then per
  instance: tobj hour, distance (`d - radius < view && d < drawDist + radius`), linked HD/LOD
  switch at 100 m (linked HD can draw up to the switch even when its IDE draw distance is
  shorter; LOD remains a fallback until the HD actually draws), sphere vs frustum
  (fixed point, 1/16 m), slot state. When the visible array is full, its least important
  entry is replaced instead of discarding subsequently scanned nearby instances. Not-loaded
  models in the camera frustum go to an 8-entry nearest-first want list (nearby HD
  models precede their LOD counterparts while loading; a LOD is requested without
  that delay once its HD is ready but may not draw); off-screen
  models are not loaded until visible. Drawn or visible within 64 m (off-screen
  within 40 m) = protected from LRU; far models skipped by the polygon budget
  can be evicted before foreground ones.
- **Urban detail**: `dbg::opts.worldWires` and `worldClutter` default off (overhead
  wire-only models and loose boxes/bins/rubbish); `worldPoles` defaults on for
  telegraph poles. REND exposes all three toggles and the skipped-instance counts.
  Filtering happens before model requests, and switching a category off releases
  cached model lists and texture references on the next update; unreferenced
  textures remain in the VRAM LRU cache until space is needed. The collision
  near list rebuilds on a toggle and ignores hidden props so they cannot block CJ invisibly; sector
  placements and collision data on disk are unchanged. Names with mixed geometry
  (`scumwires`, `induswire`, `lawnwires`) and structural fences/pylons stay visible.
  In DS SD DEBUG `-O2` A/B runs at a fixed camera, turning off seven wire
  instances in San Fierro reduced map draw from ~9.3 ms to ~8.0 ms and
  resident lists from 516 to 435 KB; in Ganton one filtered wire had no
  measurable effect, while clutter saved ~0.17 ms and poles ~0.24 ms
  additional map draw time in their respective phases. Both scenes stayed
  at ~30 FPS: hardware polygon limits and changing peds/traffic complicate
  comparisons, so these are indicative per-frame timings, not an FPS gain.
- **Model streaming** (`world::update`, ~3 ms budget, 2 starts/frame, including the
  short post-suspend boost): `startLoad` allocates
  the DMDL buffer in STREAM, then reads at most two 16 KiB chunks per update in nearest-visible
  order (READING -> LOADING); a finished read is parsed in that frame only if the budget allows,
  otherwise it stays pending for the next update. Parsing starts with the highest-priority
  completed read. It then queues textures, found in the model TXD
  or its txdp parents
  (4-entry TXD directory cache). At most eight DMDLs may be reading or waiting for textures; each update
  reads up to two queued textures in nearest-visible-instance order, with at most 32 KB staged
  in RAM. Failed allocations defer a load rather than permanently marking a model missing.
  `world::vblank` uploads
  <= 24 KB per vblank, only while `video::textureUploadWindow()` (VCOUNT 192..201: libnds maps the
  banks to LCD during the copy, the 3D engine starts the next frame at ~214; the rest waits a
  vblank), evicting unreferenced textures LRU over `WORLD_TEX_VRAM` (or stale model slots when
  all texture entries are referenced), and records
  TEXIMAGE_PARAM (+repeat) / PLTT_BASE. Once all textures are in, `compile()` builds one GX list.
- **compile()**: walks atomics rather than unique geometries (shared meshes may be instanced
  more than once), bakes each atomic's parented DFF frame transform into the display-list
  vertices (a 128-entry per-atomic position cache avoids transforming shared triangle vertices
  repeatedly). The function is in ITCM; its list buffer remains in SCRATCH/STREAM for DMA.
  Model-wide s16 positions (scale 2^e folded into the instance matrix), per
  material POLY_ATTR (alpha, cull back, fog, light0) + texture registers, triangle list with
  TEXCOORD (shifted per triangle by whole repeats so 12.4 texcoords stay in range) and the
  lighting trick: vertex colour (prelit * material colour) as AMBIENT + constant NORMAL with
  diffuse/specular/emission 0 -> GE outputs prelit * light0, light0 = world light per frame (no
  per-vertex CPU pass for the time of day). Emitted only when the colour changes. ~2.5 KB/model.
  The worst-case list is assembled in `mem::Scratch`; only its actual size is copied to STREAM,
  so building one list no longer requires two large STREAM allocations. Its vertices also
  produce a tighter model-space sphere for frustum culling once the list is ready (used
  only when the original origin-centred radius overestimates the bound by more than 8 m).
- **Draw**: visible instances sorted by foreground distance bands (surface distance
  0-32 m, 32-80 m, 80-120 m, then background), then continuous surface distance,
  recent visibility and projected size. HD models get a small priority over LODs
  within each band; each band draws HD first, then draws LOD only if its matching
  instance was not drawn (e.g. the HD was skipped by the polygon budget).
  Previously drawn instances retain an extra 8 m of band
  hysteresis. When ready pedestrians or NPC drivers are on screen, the map's
  polygon budget yields up to 320 estimated polygons so they can draw after it;
  no reserve is made when there are no eligible actors. A model is skipped when the hardware polygon count +
  tris/2 passes `dbg::opts.worldPolys` (+ `NEW_MARGIN` 192 for instances not drawn last frame,
  reduced to 96 for a LOD backing up a ready but undrawn HD model);
  a separate worst-case full-triangle check reserves 64 of the hardware's 2048 polygon
  slots so a model cannot overflow the GX polygon RAM when backface culling removes few faces.
  The budget drops what looks smallest and the drawn set has hysteresis; movement can
  still drop a previously drawn instance when the fixed 2048-polygon hardware limit is
  reached. The map draws before peds so a changing ped count does not change its
  polygon allowance; peds use the remaining polygon RAM. Drawn set = 2 x 1024-entry
  pointer hash, swapped per draw. GE-bound: each `callList` waits for its DMA
  (~100 us per model).
- **Eviction**: slots LRU (`WORLD_MODEL_SLOTS`, `WORLD_LIST_BYTES`), textures refcounted + LRU.
  DSi holds up to 320 map models and 2 MiB of compiled lists (DS: 192 and 720 KiB);
  DS still needs some model eviction and reloading during longer walks. No preemptive
  eviction just because the largest free STREAM block is below a fixed threshold:
  smaller models can still fit in fragmented memory.
  If texture VRAM cannot make space, upload waits briefly while stale models are evicted;
  after 20 frames it falls back to an untextured model rather than blocking geometry forever.
  An unallocatable GX list releases its source DMDL/texture refs and leaves a failed slot,
  instead of recompiling for ~45 ms every frame. Failed models can be retried after 120 frames
  once STREAM has a contiguous free block large enough for the attempted list.
  `world::suspend()` drops all lists/textures when the pause menu opens (VRAM; the fonts alone are 128 KB and need
  contiguous blocks, partial eviction emptied the map anyway); they stream back with a 3x budget for 90 frames.
  The frontend only uploads the arrow + fonts (the DS layout draws nothing else on the top screen).
- **Near readiness**: `world::nearSectorsPending()` = a sector of the 3x3 block around the player is missing;
  `col::nearPending()` adds the near list (rebuilt as soon as a sector arrives). The teleport hold, the fall hold
  and vehicle placement use it instead of the whole ~180 m window (`col::pending()`), which froze CJ after warps.
- LOD fallback: drawn HDs with a LOD go into a per-frame (model, position) hash, so a LOD checks its HD in O(1).
- **Preload** (loading job): sectors + every model in range around the player, no frustum, until
  idle or 10 s.
- Stats: PERF tab rows 15-18 (collision 19-20), `world:` / `col:` lines in hudok
  (including model reloads, evictions and budget pops), REND tab toggle + poly budget.
  DEBUG flicker logs also record per-frame sector-window, model-read, model-parse/TXD lookup,
  texture-read, list-compile, model-start and vblank-upload times in microseconds, with separate
  FAT seek/data times for the model and texture reads. The world update/draw/scan counters are
  32-bit so frames longer than 65 ms do not wrap.
  Adding `-DGTASADS_GROVESHOT` alongside `-DGTASADS_FLICKERTEST` holds CJ at
  `(2495,-1664)` and captures `gtasads_grove_west.dscr` at frame 180 and
  `gtasads_grove_east.dscr` at frame 290 to check the houses behind Grove Street's fence.
  A DS SD DEBUG run over frames 100-850 measured peaks of 43 ms for `world::update`:
  GX list compile 41 ms, model parse/TXD lookup 20 ms, model chunk reads 16 ms,
  sector loads 12 ms, texture reads 8 ms and texture uploads 0.6 ms.
  These phases are synchronous and can each exceed the nominal 3 ms stream budget;
  the texture upload is not the main source of the stalls. STREAM's largest
  free block reached 7 KiB, so simply increasing cache budgets is unsafe on DS.
  BlocksDS's FAT lookup cache is enabled as separate loading jobs for the large gta3/interior
  packs and world.dwld (up to 16/8/8 KiB respectively; NitroFS needs no FAT cache). With
  melonDS DS SD DEBUG, a 751-frame walking test showed model-seek p95 falling from ~25 ms
  to ~0.27 ms, model-read p95 from ~26 ms to ~3 ms, and more ready/drawn models; world
  update still has synchronous GX compilation peaks. Ped-update peaks also fell from ~80 ms
  to ~14 ms in these runs, consistent with fewer blocking model-pack seeks. The paths cover different in-game
  distances due to frame pacing, and melonDS timings are not a hardware benchmark.
  Faster model loading also increases memory churn; the post-suspend burst now starts at most
  two models per frame, and DS reserves 192 KiB (rather than 256 KiB) for picolibc, adding
  64 KiB to STREAM. In a DS DEBUG four-city travel test with a 24 KiB pressure allocation,
  `kept=1 pressure=1 heapok=1`; this is not a guarantee that every model fits or that the
  2048-polygon budget never drops details. Walk-test reloads/evictions are still high (262/290
  by frame 850 in one run); further eviction/fragmentation improvements need hardware
  profiling and checks for missing foreground models.
  `GTASADS_WORLDTEST` also reserves 24 KB and crosses a nearby sector at frame 1022; its
  `boundary: ... kept=1 pressure=1` line checks that resident models survive the crossing.
- Grove Street numbers: ~110 models / 600 instances in the window, ~70 drawn, ~1600 polys,
  lists ~850 KB, map textures ~200 KB VRAM; draw ~8 ms (scan 1.2) -> 30 fps with the 8 ms HUD.

## 6c. Collision (`game/collision.*`, `render/overlay.*`)

CCollision / CColStore / CWorld::ProcessLineOfSight reduced to an on-foot player + camera.
- **Data** (offline, `tools/portable/worldbuild.c`): the COL of every DWLD model (first definition in the gta3.img
  `.col` archives), model space, 1/128 m s16 ("cu"). Faces re-wound to CCW-front
  (`(c-a)x(b-a)` in COL), unit normal 4.12 per face, degenerate ones dropped, then a BVH (median
  split, <= 6 faces per leaf, 16 B nodes); boxes + spheres kept as they are; per-model radius in
  the index. Full exterior: 6,026 COL models, ~1 million faces, ~28 MB on disk.
  Layout `ds::WorldCol*` (DWLD v6).
- **Runtime**: index resident (12 B/model). `col::update` (before `player::update`) rebuilds a
  near list every 8 frames / 2 m moved / cache change: instances within `GATHER_M` 14 m, their
  transform copied (sectors may be freed by world::update) + a world AABB of the record bbox.
  Records within `STREAM_M` 48 m stream in nearest first (1.5 ms/frame, anything within 14 m
  even past the budget), LRU over `COL_CACHE_BYTES` 192 KB. `pending()` = something near still
  missing or the sector window still loading: the player must not start falling then.
- **Queries** (integer, model space, entry AABB -> model bbox -> BVH -> face bbox): `castSegment`
  (single sided: hits faces it crosses from the front, boxes by slabs, spheres in float),
  `groundAt` (vertical cast), `pushSphere` (faces with |n.z| < 0.6 + boxes + spheres, closest
  point, push out horizontally, Gauss-Seidel per contact). 64-bit divides go through the
  hardware divider (`div64`, libgcc's takes ~1000 cycles). ~0.4 ms/frame for 2 sim steps.
- **Player** (`player.cpp collide()` after every step): the three ms_colModelPed1 spheres
  (0.35 m at feet + 0.8/1.2/1.6) push CJ out of walls; feet follow the highest floor from
  `STEP_UP` 0.5 above down to `SNAP_DOWN` 0.4 below (steps up eased); deeper = fall
  (ACT_GLIDE with FALL_fall, lands on the first floor crossed, FALL_collapse past 12 m/s); no
  floor at all = probe from 60 m above (under the map after a teleport). The floor face's
  tColLighting feeds `timecycle::setSurfaceLight` (pedLight contact brightness). Camera: cast
  from CJ's head to the eye (+0.3 m margin), pulled in at once, eases out. REND `physics` off =
  the old flat SPAWN_Z ground.
- **Overlay** (`render/overlay`): the emitter runs 5x under projections with a constant near
  depth (z row = -k * z_eye, the sky trick at the near end): 4 black passes shifted 1 px, then
  the colour pass nearer still -> on top of the scene with a dark outline. Skeleton (CJ bones)
  and `col::drawDebug` (wireframe faces: green floor / orange wall / magenta ceiling, cyan
  boxes, blue spheres, purple ped spheres, white ground hit) use it; REND: colls, outline,
  range, poly budget (`colPolys`, 5x per face with the outline).

## 6d. Vehicles (`game/vehicledata.*`, `game/vehiclemodel.*`, `game/vehicle.*`, `game/vehphys.cpp`, `audio/aevehicleaudio.*`)

CVehicleModelInfo / cHandlingDataMgr / CAutomobile / CBike / CBoat / CHeli / CPlane / CTrain / CPhysical /
CDamageManager / CAEVehicleAudioEntity, reduced; every IDE type spawns, pool of 8 (`veh::MAX`).
- **Data** (offline, `tools/portable/vehbuild.c`, section `[vehicles]` -> `data/vehicles.dveh` v2, `ds::Veh*`):
  vehicles.ide (parsed like sscanf: commas or blanks, "dodo		dodo" has no comma) + handling.cfg through
  ConvertDataToGameUnits (speeds per 1/50 s step) + the `!` bike / `%` boat / `$` flying lines (VehInfo `ext[15]`,
  `fly[21]`, `extKind`, `hasFlying`) + carcols pairs + surface adhesion (surface.dat / surfinfo.dat) + the water.dat
  polygons (`WaterPoly`, 307) + the 4 tracks*.dat loops (`TrackInfo` / `TrackNode`, 1949 nodes, cumulative length).
  Runtime keeps a 4 B index per vehicle + colour/surface tables; a 380 B VehInfo is read on demand.
- **Classes** (`veh::Class` from the IDE type): AUTOMOBILE (car, mtruck, quad, kart, trailer, RC), BIKE (bike, bmx),
  BOAT (boats + the Skimmer: plane type with boat handling), HELI, PLANE, TRAIN.
- **Models** (`vehmdl`, 4 slots, refcounted; a DMDL read that finds no STREAM block retries every 15 frames, 40
  times, instead of failing the vehicle - same in `pedmodel`; first `world::releaseRam` frees map models not drawn
  this / last frame, also used by collision record loads): vehicle DFFs keep `*_dam` frames (`drop_damage = false` rule,
  ratio 0.25, max 320 tris/geometry). Streamed like map models: DMDL read + textures staged (model TXD, then
  `models/generic/vehicle.txd` as txd parent, 64-entry shared cache), uploaded in `vehmdl::vblank`, then one GX
  list per atomic: DIF_AMB per material (diffuse = colour, ambient 5/8), NORMAL per vertex, light0 = sun
  direction in the ped-light colour (dark for wrecks). Body colour placeholders (60,255,0 / 255,0,175) and the
  four light slots are DIF_AMB words patched in place (`setColours`, only on change). Atomics are classified by
  frame name: chassis, wheel (one geometry drawn at the 4 wheel dummies, scaled to the IDE wheel size, left
  side turned 180 deg), components with `_ok/_dam` under their `*_dummy` hinge (doors, bonnet, boot, bumpers,
  windscreen, wings); children follow their parent. **Animated frames** (`vehmdl::Anim`, up to two per part:
  outer model matrix `animM[m1]` x rotation x inner chain `animM[m2]` x rotation x `below`): forks_front /
  handlebars (steer), wheel_front / wheel_rear (bike wheel spin), moving/static_rotor(2) (heli; moving_* shown
  above 60% rotor speed, static_* below), moving/static_prop(2), rudder, elevator(_l/_r), aileron_l/r. Rotors and
  props are left out of the body bounds. Dummies: wheels (bikes: wheel_front / wheel_rear frames), ped_frontseat
  (driver = mirrored x), engine, exhaust, headlights / taillights / boat_lights (corona positions).
- **Physics** (`game/vehphys.cpp`, fixed point `game/fx.h`: Q8.24 `fx::q` for velocities / axes / offsets /
  coefficients, world positions Q24 in s64; `normalise` divides per component (1/len overflows for force vectors);
  sin/cos Taylor, asin A&S, ln/exp for the flying resistance powers; hardware divider / sqrt). Every force is per
  unit mass (`kTurn` = mass / turnMass); `publish()` writes the float `veh::Vehicle` view after every step, `pull()`
  imports it after a debug edit. One `col::focus()` broad phase per step (the swept box) restricts the wheel line
  casts (`col::castSegmentCu`) and body spheres (`col::sphereContactCu`) to the near instances under the vehicle.
  - AUTOMOBILE: ProcessControlInputs, ApplyGravity, 4 suspension lines, ApplySpringCollisionAlt + Dampening,
    ProcessCarWheelPair / ProcessWheel (surface adhesion, wet roads, traction bias, handbrake, burst tyre grip x0.4
    and the line raised by 0.4 r), cTransmission gears + CalculateDriveAcceleration, air resistance, Apply{Move,Turn}Speed,
    body spheres vs the map (e=0.05 + friction), vehicle vs vehicle sphere pairs.
  - BIKE: the same wheel code on two line pairs 0.22 m either side of the centre line, the lock shrinks with speed
    (SpeedSteer), a roll stabiliser keeps the body upright; the lean (MaxLean x steer x speed) is visual only: body,
    rider (`attachMatrix`) rotate about the ground line.
  - BOAT: 6 hull samples vs `water::levelCu` (buoyancy so the hull floats at percentSubmerged), keel / move / turn
    resistance from the boat handling, ProcessBoatControl thrust + rudder at the prop point, aquaplane lift; on land
    the body spheres carry it. Cars in deep water sink and stall.
  - HELI / PLANE (+ Skimmer): wheels / skids roll free (no drive), rotor / prop spin-up (`v.rotor` 0..1), then
    CVehicle::FlyingControl FLIGHTMODEL_HELI / PLANE ported term by term (thrust + fall-off, side slip, yaw/roll/pitch
    + stabilisers, attack / form lift, hover compensation, ceiling 800 m, turn / speed resistance, speed caps).
  - TRAIN: kinematic on the nearest tracks.dat loop (accel / brake along the track, bogie points give the axes).
  Vehicles > 10 m from the player are frozen (outside the collision near list), resting undriven ones sleep.
  Host harness used while porting: compile `vehphys.cpp` + `fx.cpp` with stubbed col / vehdata / water (flat
  ground or sea), see git history of this section; it reproduced 0-100 km/h ~4.5 s (Greenwood), heli hover/climb,
  Dodo take-off ~130 km/h, Speeder ~180 km/h.
- **Damage**: impulse above mass/1500*25 -> health loss (collisionDamageMult*0.6) + the component at the impact
  point (front: bumper -> bonnet -> windscreen, rear: bumper -> boot, sides: doors, top: windscreen): > 150 =
  `_dam` mesh, accumulated > 2500 = falls off (debris pool). Flipped and still -> health drains. Health < 250:
  engine fire, 5 s burn timer -> BlowUpCar (wreck, panels fly, fireball/smoke, blast on CJ / nearby vehicles).
  Bullets (`veh::bulletHit` from player::fireOne, along the aim, stopped by the map): a wheel sphere in the way
  bursts the tyre (CAutomobile::BurstTyre: pop sound, squashed wheel, less grip), the body loses health.
- **Lights / marks**: at night (20-7 h, engine on) head + tail coronas (glow sprites at the light dummies, mirrored),
  brake lights brighter, a glow pool on the road ahead (CShadows car light, cars / bikes); `dbg::opts.vehLights`.
  Skidmarks (`game/skidmarks`, CSkidmarks: 24 marks x 16 parts, new part every 100 ms, fade 2.5..20 s, colour by
  surface type, <= 140 polys/frame, `dbg::opts.skidmarks`) registered by locked tyres, wheelspin
  or wheels sliding while the body actually moves sideways (>0.08 game units/step). Ordinary
  steering without a sideways drift no longer triggers the skid sound or marks.
- **Water** (`game/waterlevel`): GetWaterLevel over the water.dat polygons (bilinear quads, flat triangles, last-hit
  cache, z = 0 outside the map square), one translucent timecyc-water-coloured quad per polygon clipped to the view
  square (`dbg::opts.water`). In the Grove box there is only a pond at (2310, -1416); the debug spawn moves CJ to
  the nearest water / track.
- **Player** (`player.cpp`, `chooseStyle`): cars: Y -> walk to door -> CAR_open/getin/closedoor -> CAR_sit + Drive_L/R
  (IS_LOW = L variants), exit with getout/close. Bikes / BMX / quads: the IDE anim group's block is opened
  (`cj::setVehicleBlock`, bikes/bikev/bikeh/biked/bmx/choppa/mtb/wayfarer/quad.ifp), jumponL / getoffLHS (quad
  geton_LHS / getoff_LHS) with the root extracted while the origin slides side point <-> seat, riding =
  `<P>Ride` + Left/Right (bicycles: `<P>pedal` while pedalling). Boats / aircraft / trains: walk next to the hull and
  sit at once (Drive_boat(_L/_R) or CAR_sit); exit steps off on a side with ground above the water. RC toys
  (`veh::isRemote`): CJ is hidden while driving (`player::hiddenInVehicle`). Controls: cars/bikes/boats d-pad L/R
  steer, UP/A gas, DOWN/B brake/reverse, R handbrake, L horn; helis/planes A throttle, B descend/brake, d-pad up/down
  pitch (up = nose down), left/right roll, L/R yaw. Camera: Process_FollowCar-ish, aircraft further back + pitch.
- **Audio** (`aeveh`, settings table `audio/aevehiclesettings.inc` from gVehicleAudioSettings): cars get the player
  engine (ID / AC / CRZ sweeps), every other type (bikes, boats, aircraft by rotor speed, trains) the dummy engine
  loops of its banks; BMX none. Horn, skid loop by surface, doors, engine start, crash thumps, ped hit, windscreen,
  part off, tyre burst, explosion, fire loop.
- **Spawn / placement**: `veh::spawnInFront` (debug UI) tries distances / angles in front of CJ for a floor near his
  level under both body ends, no wall / box at body height (`col::pushSphere`) and no vehicle within 5 m; boats / trains
  use `spawnPoint`. A ready model is placed once `groundReady` (floor in the near list) or `!col::nearPending()`;
  `physPlace` probes from 1 m above first (3 m put spawns on shelters / fences). `GTASADS_VEHSPAWNTEST` = car + bike in
  four directions, get in, drive (`gtasads_vehspawn.txt`, `moved` > 0).
- **Debug**: GAME tab rows 15-23: pick within a type `<` `>`, `type<` `type>` (car, bike, bmx, quad, boat, heli,
  plane, train, trailer, rc), spawn / rnd, model id `-10 - + +10 go` (400..611), enter (any type), del all, repair,
  boom, flip, hp250, tyre (burst all), skid on/off, state / susp / damage+burst+lean+rotor / perf rows.
  `GTASADS_VEHTEST` (AGENTS.md; the log line has gas / brake / handbrake / skid and the frame sections).
- **Street traffic**: `peds.dped` v5 also carries compact vehicle path nodes/links from `data/Paths/nodes*.dat`
  within the world bounds + 60 m (`tools/portable/pedbuild.c`, `peddata::roadNode/roadLink`). Water nodes
  are excluded; switched-off and roadblock nodes from the PC file are retained in the graph but excluded
  from random traffic spawn/routes (the SCM mission road switches are not implemented). `cargrp.dat` groups (18 civilian, 10 gang, dealers)
  are resolved against `vehicles.ide` at build time; each traffic spawn samples its own `info.zon` zone,
  gang strength and the weekday/time `popcycle.dat` row. Only cars/trucks are eligible (no bike riders yet).
  `veh::update` attempts an offscreen spawn 22..65 m away every 90 frames, searching road
  nodes within 72 m; if that yields none, a distant visible road beyond 48 m can seed
  traffic where every road is already in view. Up to two traffic cars leave two pool slots
  free. Removing a traffic car clears its NPC driver flag so freed slots cannot
  permanently block future spawns. `veh::step` steers each
  NPC driver along connected links in the normal fixed-point physics inside the 10 m collision range;
  outside it moves along the route kinematically. Drivers look ahead to the next link and slow before
  bends and vehicles ahead; NPC skid audio requires actual wheel slip, not merely a transient wheel state. A driver car
  despawns after 120 frames offscreen and >48 m away (or beyond 80 m); unseen
  new spawns have at most 360 frames to enter view. Empty, unclaimed cars
  despawn only when both offscreen and >45 m away; any car entered by
  CJ is marked player-owned and never distance-despawned. `peds::initStep` retains an already resident
  civilian ped model and samples `CAR_sit` / `CAR_Lsit` once during loading. `peds::draw` draws that skinned
  model at the vehicle's `ped_frontseat` dummy with `veh::attachMatrix` for up to two visible drivers within
  35 m, charged against the ped polygon budget; no pose evaluation or new model streaming occurs per frame.
  Drivers have no independent ped AI/collision; carjacking/traffic lights and full CCarCtrl routing are
  still absent. The DEBUG hudok markers include a `veh:` line with active/traffic/spawned/removed counts
  and `peds:` reports `drivers`.
- **Cost** (DEBUG -Og, melonDS, Greenwood + a second awake car): `veh::step` ~2 ms per call (was 3.5 ms in soft
  float), ~1 ms of it collision queries (`step=..us(qN)` in the vehtest log). Still 15-25 fps while driving: see the
  roadmap in AGENTS.md.
- Not done: see AGENTS.md roadmap (vehicles).

## 6e. Peds (`game/peddata.*`, `game/pedmodel.*`, `game/pedanim.*`, `game/peds.*`)

CPopulation / CPopCycle / the ped part of CStreaming / CPed + street tasks, reduced; pool of `budget::MAX_PEDS` 12.
- **Data** (offline, `tools/portable/pedbuild.c`, section `[peds]` -> `data/peds.dped` v5, `ds::Ped*`): peds.ide (12 B
  resident record per model, names read on demand), pedstats, pedgrp.dat (57 ePopcyclePedGroup lines), popcycle.dat
  rows (read on demand), the walkcycle groups of animgrp.dat (index 0 = man; missing clips fall back to it at
  runtime), info.zon zones touching the exterior world with main.scm's new-game zone setup (SET_ZONE_POPULATION_TYPE /
  GANG_STRENGTH / DEALER_STRENGTH / POPULATION_RACE found by scanning the script for the opcodes with an inline label,
  first dense run only = the start-up thread; Ganton = GANGLAND + Grove 25). The global
  paths have 37,650 ped nodes / 80,686 links and 30,587 road nodes / 62,936 links, sorted by
  50 m cells. Node `firstLink` is 32 bits; node IDs still fit 16 bits, but ped tasks keep
  their IDs in signed 32-bit fields. A 5x5-cell window for each graph performs at most one
  file read per frame (also one per resumable loading-screen step), splitting metadata,
  nodes and links across frames; all other nodes/links stay on disk. Empty or not-yet-loaded
  cells yield no spawn candidates. Road spawns iterate local
  cells rather than the entire graph. No global node/link arrays are resident.
- **Models** (`pedmodel`, 6 slots, refcounted, LRU reuse): DMDL (wedge decimation to ~270 tris: clustering averaged
  UVs across islands, qem stalls at ~700) + TXD staged, uploaded in `peds::vblank` (map textures evicted when VRAM is
  full), compiled into lists of <= 24 dominant bones each (`SEG_BONES`, usually 1 segment); per draw a segment stores
  entity * world * invBone per bone in slots 30-k (entity 6, view 5) and DMAs its list. Texture registers in the list
  (+ repeat: RW UVs pass 1.0), COLOR words tinted by the ped light (patched on change). Only a compact skeleton stays.
  The feet lift is the lowest skinned vertex in IDLE_stance: a ped DFF's bind pose is neither upright nor
  pelvis-relative like CJ's parts (raw vertices gave 0.46 m instead of 0.97 and sank the legs).
- **Anim** (`pedanim`): cj.cpp's association rules per ped (4 slots keyed by name hash, blend-out, root extraction),
  driven by `pedmove::setRealMoveAnim` through a bound PoseApi. Poses are evaluated only for drawn peds (every frame
  < 10 m, every 2nd/3rd/4th further), cached per ped (40 bones). `anim::blendWorld` has a one-slot path and a Newton
  normalise (~0.9 ms per 32-bone pose in DEBUG; CJ got faster too).
- **Population** (`peds.cpp`): CPopCycle::Update every second (zone from `peddata::zoneAt`, weekday/weekend, 2 h slot,
  UpdatePercentages -> civ / gang / cop / dealer counts, `dbg::opts.pedDensity`), CStreaming::StreamZoneModels every
  1.5 s (the zone's two strongest gangs, a cop while one may spawn, civilians via PickPedMIToStreamInForCurrentZone,
  one civ swapped every 20 s), FindNewPedType + AddToPopulation every 6 frames (random point on a path link: on screen
  27.5..33 m, off screen 10..16.5 m = PC distances x0.65; spawn points with a different population/race/gang
  zone are rejected; gangs spawn 2-3 with followers), ManagePed (off screen past
  35.5 m, not needed 4 s outside 16 m and off screen, dead after 30 s offscreen). Visible peds are retained
  even at longer distances; the camera-frustum check is shared with vehicle population. Loading job `jobPeds`: tables,
  the first models, GeneratePedsAtStartOfGame.
- **Drawing**: before the map is submitted, visible ready pedestrian models and
  up to two visible NPC drivers reserve their estimated GX polygons (capped at
  320 and the configured ped budget). Ped draw then chooses the nearest models
  that fit; a large model that does not fit no longer blocks smaller peds behind it.
- **Tasks**: wander (path graph, lane offset, pauses, side-steps peds / CJ), follow (gang formation), flee (panic sprint
  along nearby links selected away from the threat, walls near CJ), attack (melee FightA_1..3 combo + FIGHTIDLE,
  or gang / cop guns: Gun_stand, aim chance by distance,
  map line of sight), HIT_* reactions, KO_* knock-downs + getup / getup_front, death (KO_shot_* / KO_skid_* / KO_spin_*),
  EV_dive / EV_step out of a car's way, DUCK_cower, handsup. Events: CJ's gunshots (civilians flee / cower, hostile gangs
  kill-or-flee as a group, a cop nearby gives a star), aimed at (hands up / flee; hostile gangs kill-or-flee),
  acquaintances (Ballas + Vagos hate CJ, Grove respect him, gangs fight each other within 10 m, cops chase while
  wanted), damage response by ped type + temper/fear, gang mates join, witnesses of a death flee. AI LOD: peds off
  screen and away from CJ think every 2nd / 4th frame.
- **Acquaintance scanner / group decisions** (CPedIntelligence seeing range, GangMbr.ped + RANDOM.grp from
  `data/Decision`): every 2..4 s (`scanT`) a group leader checks CJ within the seeing range (gangs 40 m x0.65 = 26 m,
  others 10 m, cops 30 m), in front and in line of sight (collision cast when near). The group answers the hate event
  with TASK_NONE 500 : KILL_THREATS_BASIC 200 (`ignoreT` holds the whole group until the next scan), gunshots /
  aiming 50:50 kill / flee (`respondAsGroup`). An attacker whose target stays out of sight for 5 s (`lostT`), is
  > 40 m away or has chased 50 s (CTaskComplexSeekEntity) gives up and ignores CJ for 15-30 s; cops are excluded.
  At most two peds strike CJ in melee at once (the others square up in FIGHTIDLE), an AI combo chains to the next
  move with 60% odds, 0.7-2 s pauses. CJ always gets up: floor kicks no longer reset the down timer (240 steps cap)
  and a non-fatal hit does not abort the getup. `GTASADS_PEDTEST` ends with an escape run (the attacker loses CJ).
- **Melee** (`game/melee.h`, melee.dat UNARMED_1 for CJ and the peds): FightA_1/2/3 (+ FightA_G on a body on the
  floor), strike at the move's hit frame, a press during a move queues the next one at its chain frame, damage
  6/9/15/25 (peds x attackStrength). Victims (peds and CJ, CTaskSimpleBeHit): HitA_n of the attacker's move from the
  front, HIT_L/back/R otherwise, the 3rd move knocks down (KO_skid_* + getup / getup_front), FLOOR_hit(_f) when kicked
  down, KO_* death. CJ: `player::meleeHitBy` (ACT_BEHIT / ACT_DOWN / ACT_GETUP / ACT_DEAD, controls locked) with his
  PAIN_A_CARL generic low / high / death voice; `player::isDown()` makes peds kick.
- **Interactions**: `player.cpp` calls `peds::meleeHit` at each move's hit frame (`peds::downedInFront` picks the kick),
  `peds::bulletHit` before `veh::bulletHit` (headshots x3), `peds::gunShot`, `peds::pushPlayer` in collide();
  `veh::pushPed(.., skip, &hit)` per ped (CPed::KillPedWithCar by speed), `peds::explosion` from BlowUpCar. CJ takes ped
  damage through `player::takeDamage` (armour first); CWanted chaos (`player::registerCrime`, ReportCrimeNow multipliers,
  stars at 50/180/550/1200/2400/4600, -1/s without a cop within 18 m, cleared on WASTED). Dead peds drop their money
  (walk over the body). Ped voices PAIN_A_MALE / FEMALE (generic, death, panic), punch / bullet impact sounds, footsteps
  for peds within 13 m.
- **Debug**: REND rows 15-22 (on/off, density, ped poly budget `dbg::opts.pedPolys` 500, spawn, kill all, zone/models,
  drawn/posed, nearest ped task), `peds:` line in hudok, `GTASADS_PEDTEST` (AGENTS.md). Screenshots show peds flat:
  their textures land in VRAM D, which the capture borrows during that very frame.
- **Cost** (DEBUG -Og, Ganton noon, 8-9 peds): update ~1.6-2 ms, draw ~0.8 ms + ~0.9 ms per pose; 27-29 fps at the spawn.
  `GTASADS_WORLDTEST` checks paths and traffic after SF -> LV -> northern LV -> countryside teleports:
  each populated test area recovered with visible geometry and nearby graph nodes; peds and traffic
  spawned in all four. The path streamer peaked at 8.5 ms for one SD read, then ~0.2 ms idle;
  heap validation passed. During a teleport the new path cells and ped models take several frames
  to arrive; sparse countryside without pedestrian nodes only spawns road traffic.

## 7. Bottom screen

- `game/hud/subfb.*`: 96 KB RAM backbuffer DMA'd to sub BG3 (B16 bitmap, VRAM C) in vblank.
  CPU never writes VRAM mid-frame (no tearing). Debug console printf is the only exception.
- `chud.*` (CHud): clock, money, wanted stars, weapon icon/ammo, bars, zone/vehicle names.
  Dirty-region drawing: the radar repaints when `radar::signature()` changes (0.5 m position, ~0.35 deg heading,
  range, blips, tile loads, fps once per second; `radar::update()` eases the range and streams tiles every frame),
  stat blocks repaint on a hash change, `subfb::present()` skips the 96 KB DMA when nothing drew (HUD standing still
  ~0.1 ms instead of ~8.7 ms). The frontend bottom screen (`CMenuManager::drawBottom`) is cached the same way by screen /
  map position / tile loads; `invalidateBottom()` when the menu takes the framebuffer back.
  (note: clockRate x60 changes the clock every frame -> HUD ~24 ms/frame while testing).
- `radar.*` (CRadar): pre-baked RGB15 tiles from `models/radar.dsrt`, two pools around the player,
  max 12 KB reads/frame, texel-space inner loop.
- `hudtex`, `hudfont` (CFont on the framebuffer). `tools/hosthud/` compiles the HUD sources on the
  host with an nds.h stub (`shim.cpp`) and dumps PPMs (`./hosthud [frames] [out.ppm]`,
  `./hosthud shots <prefix>`). Glyph quads are 32*sw wide but advance prop*sw: right-anchored text
  must account for the overhang (`hudfont::print RIGHT`).
- The mission title/objective and cutscene captions use `STYLE_GOTHIC` (`font1`, also used
  by the main menu's bottom-screen text). Mission lines shrink to fit the 128 px
  right-hand HUD column; captions wrap into up to four bottom-aligned lines
  above the skip prompt.
- `chud::initStep()` is a loading job; `hud::setGameActive()` gates drawing to INGAME;
  `chud::invalidate()` forces a full repaint. `hud::log` keeps a 32-line ring (14 replayed when
  the console is re-initialised on switching back to DEBUG).
- `hud/debugui.*`: tabs LOG PRF MEM GME RND SKY CHT (3 letters + gap, active in yellow): LOG, PRF (fps/cpu/
  sections/polys/loco/map/col/audio/ped/vehicle cost), MEM (regions, tags, VRAM, caches, vehicle/ped models), GME
  (read-only CJ / current vehicle / population state), RND (`dbg::opts` render/sim switches, poly budgets), SKY
  (section 5 state + sky switches). Every action lives in CHT only (no duplicates across tabs). Pages are composed
  into a RAM text buffer every 3rd frame (or on a tap / tab change) and only changed cells are printed: the old
  direct printing blanked and reprinted rows every frame (flicker) and left another tab's text in rows a page
  skipped. `GTASADS_DBGUITEST` dumps every tab / category to `gtasads_dbgui.txt`.
- CHT: bottom category selector CJ / VEH / PEDS / TIME / WRLD / WARP; each category is one list filling rows
  1..21 (`item()` assigns rows; the page arrows on row 22 appear only when a list overflows), touch actions (vehicle picker by type/model, wanted 0..5, money, movement speed, weather,
  clock, population, simulation switches). WARP lists 14 direct-tap exterior locations across
  Los Santos, San Fierro, Las Venturas, countryside and desert; coordinates were checked against
  the baked world collision. `player::teleport` detaches CJ from vehicles, resets motion and camera
  position, then holds simulation until the collision around CJ (`col::nearPending`) has streamed and the
  ground can be probed (300-frame fallback). `dbg::opts.playerSpeedQ` scales CJ's on-foot root displacement
  in quarters (default 4 = x1), without changing vehicle or ped motion.

## 8. Frontend, loading, intro, audio

- Frontend = CMenuManager port (`game/menu/`), PC `aScreens` minus Quit in title/pause, virtual 640x480 through
  sprite2d. Menu textures are GROUP_FRONTEND, freed on Start Game, reloaded on pause.
- DS frontend draws large, scrollable options on the top screen; the bottom software framebuffer
  shows the panorama/title/control hints on black at boot and a north-up regional map around CJ
  (4 m/pixel, using the existing streamed radar.dsrt tile pool, no global-map allocation) with a small control strip
  while paused. The map submenu supports D-pad/touch panning, L/R legend pages with radar icon sprites
  on the top screen, and X for a full overview read in 4 KB slices into a temporary ~66 KB paletted image.
  `map_points` extracts all exterior IPL entrances (service icons or a generic property icon) to
  `data/map_points.dpoi` v2 (s16 x/y + icon type); radar loads these during HUD init and draws
  them on both map views. The legend lists only types present in the current view, with labels
  resolved from the active GXT (`LG_*` keys from CRadar::GetBlipName), never fixed translations.
  IPL service and generic property icons are hidden until the CHTS WORLD unlock-all-interiors switch.
  `data/entry_exits.denx` v3 contains 376 IPL `enex` records (`tools/portable/enexbuild.c`,
  64 B per record); the loading job reads it into STREAM once per boot. The current
  area is separate from the `enex` destination area, with reciprocal named links and
  an origin record for returning from reused interior layouts. Unpaired area-changing
  or distant warps get a session-only reverse marker at the destination. The entry/exit marker
  uses the original oriented rectangle and height; on arrival, the destination marker
  remains hidden until CJ moves 3.5 m away. CJ turns toward a nearby hinged door,
  walks and plays `Walk_DoorPartial`; separate doors rotate around the verified hinge
  on the world-up axis, away from CJ, synchronized with his partial-door clip.
  The `DOOR_LHinge_O` clip animates a door bone, not CJ's skeleton. A door without
  a separate hinged object uses CJ's clip and no object rotation. When walls pull
  the chase camera closer than 1.35 m, CJ is hidden to leave a clear view.
  The scene then fades
  to black while the area, sectors, display lists, textures and COL records are switched
  and preloaded before fading back in. If destination streaming/collision/ground cannot
  become ready, the transition returns CJ to the source under black instead of
  dropping him into an unloaded scene. `world::setArea` filters instances to the active
  area plus area 13, and map models/TXDs/COL come from both gta3 and gta_int packs.
  No SCM-created enex or save state yet (`TODO.md`).
  The overview is freed on exiting the map; resuming invalidates the dirty-region HUD before it draws again.
  The top screen has no background art or control footer. Spaces in both font
  renderers advance the cursor without drawing the atlas's nonblank space cell. Menu art is
  decoded from fronten2.txd only at boot and released on game start; pause forces
  the bottom screen to GAME mode (SELECT is disabled until the menu closes).
- DS settings only expose D-pad camera follow and touch-look sensitivity in Controls
  (joypad buttons are fixed), radio/SFX volume plus station selection in Audio, and
  software screen brightness, minimap legend and subtitles in Display. Obsolete PC
  settings screens keep empty enum slots to preserve frontend screen IDs. Brightness
  uses libnds `setBrightness(3, level)` for both engines in vblank (−8..+8; this
  changes pixels, not the console's backlight). The SFX slider feeds
  `aesound::setEffectsVolume` via `audio::service` and its preview sound is unpausable.
  The in-game minimap draws the extracted service icons and, when the legend is on,
  shows nearby icon names from GXT in a compact panel next to the radar; its pages
  cycle automatically because L/R are gameplay controls (the pause map still uses
  manual L/R pagination).
- Loading screen (`loadscreen.cpp`): resumable jobs with a 10 ms/frame budget, order:
  free frontend, splash, loading tune, open gta3 + sparse TOC index, player/anim packs, ped anim
  block, CJ (part per slice), player init, weather init, timecyc (weather per slice), sky
  textures (+ first timecycle update), HUD init, zones, radar prefetch, world (open + preload),
  collision (index + records around CJ, then `player::placeOnGround`), mem report.
  **New heavy init work must be a job.**
- Intro: DVID (pal8 256x256 @10 fps + PCM16) on a bitmap BG (libnds `soundPlaySample`, before
  the audio engine starts). Frontend SFX: `game/sfx` on the engine below.

## 8b. Audio (`src/audio/`, CAudioEngine & co)

- **Hardware** (`aehardware`, CAEAudioHardware): BlocksDS/libnds `soundPlaySampleChannel`
  and `soundCaptureStart` over the native ARM7 core. Channels 0..13 = sound
  manager, 14 = stream; channel lifetime is tracked from the sample duration
  because BlocksDS doesn't expose calico's `soundGetActiveChannels`. DSND
  IMA-ADPCM plays natively; loops restart at `1 + loopStart/8` words (the mixer saves the ADPCM
  state there). Volumes use the hardware 7-bit scale converted from the
  engine's linear 11-bit volume (`aesound::volumeFromDb`, quarter-dB table).
  The DS DEBUG audio test captured a 1.25-second stereo WAV with peaks near
  -15 dBFS and no clipped samples; capture halves its requested length if
  STREAM cannot hold both stereo buffers after the world has loaded.
- **Bank loader** (`aebankloader`, CAEBankLoader): per *sound*, not per bank slot. `banks.dsbl`
  + pak bank tables resident (PERM), pak files stay open, bank offset tables in a 16-entry LRU.
  `find(bank, id)` = resident handle or -1 + a queued read (EnsureSoundBankIsLoaded returning
  false); `service()` reads the queue under a time budget. LRU over `AUDIO_CACHE_BYTES` 256 KB,
  entries played by a channel (refs) or pinned never go. In game ~55-140 KB.
- **Sound manager** (`aesoundmanager`, CAESoundManager/CAESound): 32 virtual sounds (`Params` =
  tSoundPlayParams: bank, id, pos, dB, rolloff, speed, variance, flags, owner, event, update
  callback). Per frame: owner `update(sound, playPosMs)` (REQUEST_UPDATES; -1 once at the end),
  CalculateVolume (volume - headroom + `gSoundDistAttenuationTable` (`aeattenuation.inc`) +
  directional mike), pan from the camera basis (FRONT_END: x -1..1). Channels go to the loudest
  (uncancellable keep theirs, frontend beeps first); a lost loop restarts later, a one-shot can only
  start within 100 ms (ADPCM can't be entered mid-stream). START_PERCENTAGE on loops = a start
  delay. Pool full -> the quietest one-shot is stolen. Mix: effects fader (menu SFX volume) +
  `MIX_GAIN_DB` 12 + a sum-of-gains limiter (gun fire). Paused (pause menu): non-UNPAUSABLE
  sounds go silent.
- **Listener**: `audio::service` builds it from the chase camera (SA axes) every frame;
  GetPositionRelativeToCamera's 0.5 m forward offset.
- **Entities**: `aepedaudio` (HandleFootstepEvent by surface from `data/surfaud.dat` -> FEET
  banks, landing / collapse, punch swing, CJ pain PAIN_A_CARL boxing / high fall), `aeweaponaudio`
  (PlayGunSounds table per gun, reload A/B), `aeweatheraudio` (city noise L/R, wind gusts, rain
  twin loops `aetwinloop` + drops, thunder after CWeather's WhenToPlayLightningSound). Raised from
  `player.cpp` (PlayFootSteps: lead cycle phase crossing 1/15 and 1/2+1/15 with > 0.5 cycle weight;
  ACT_LAND; ACT_PUNCH phase 0.2; fireOne / reload) and `weather.cpp`.
- **Stream** (`aestream`, CAEStreamingChannel): one mono track from `audio/streams/*.dsst`,
  software IMA-ADPCM into a 16 KB PCM16 ring (the mixer's ADPCM can't loop a ring); play position
  from the CPU timer and the channel timer. The predicted rate applies the same 1000..65000 Hz clamp as `aehw::setFreq`
  (a paused 11 kHz radio asked for 689 Hz, drifted and crackled after the pause menu). ~16k samples/s for ambience; the SD radio uses 11.025k.
  Resumes the last ambience track. DSST v2 (radio only) has 20-byte entries pointing to decoder
  checkpoints every 8192 samples, allowing direct entry mid-song with <8192 samples of decode.
  Its 16 KB PCM ring is reserved during audio loading and retained across track
  changes, so entering a car cannot fail to allocate it after the world fills
  and fragments the DS heap.
- **Ambience** (`aeambience`, CAEAmbienceTrackManager): sandstorm -> track 167, else the active
  audio zone's track (`audiozones`, `data/maps/audiozon.ipl`, all interiors so far); fades
  -0.4 dB/frame out, starts at -34 dB, +1 dB/frame in. Yields the stream channel to
  vehicle radio; no water tracks.
- **Radio** (`aeradio`, CAERadioTrackManager subset): L tap while driving cycles 11 original
  stations + OFF; hold L to sound the horn (after the tap window), so a station
  change never triggers it. On foot L still cycles weapons. The radio stream
  starts at -2 dB before the menu music fader instead of -8 dB. Radio-only
  PCM gets a 1.5x gain below 18,000 with a soft knee above it, keeping decoded
  samples below full scale even at maximum menu volume; ambience and cutscenes
  retain their original levels. Music IDs/order come from
  `third_party/gta-reversed/source/game_sa/Audio/Config/RadioStreamsPC.h`. A common
  unpaused real-time counter advances even outside a car, so retuning joins the current
  song rather than restarting it. The 60-second / five-game-hour auto-retune window uses
  `player::gameMinutesPassed` (CClock, one game minute per second); the song timeline uses
  real vblanks, not accelerated CClock time. The station remains on each vehicle, and
  missing SD packs fall back to ambience. This is currently a music-only schedule:
  the original randomized DJ banter, adverts, idents and mission-dependent WCTR
  selection are not sequenced, although all original station tracks are converted.
  `audio::initGameStep` loads one station directory per loading-screen slice.
  While paused, selecting Radio Volume or Radio Station in Sound Options
  previews that station at the current music-fader level, even on foot; it
  stops on leaving either option, and normal gameplay radio resumes from
  the shared station timeline rather than retaining the preview's playhead.
  DEBUG 3D screenshots that overwrite VRAM D are opt-in, preventing those
  captures from corrupting pause-menu textures during normal debugging.
  Debug CHTS > VEH page 2 has an Always Radio toggle and station selector; when
  enabled on foot, L tap cycles radio instead of weapons, without spawning a car.
- **SD radio assets**: `radio_streams` in `resources.toml` converts the full CH/CO/CR/DS/
  HC/MH/MR/NJ/RE/RG/TK packs to `build/radio/gtasads/audio/streams/` with DSST v2
  checkpoints. Its `audio/radio_config/TrakLkup.dat` must belong to the same
  source streams: the stock `audio/CONFIG/TrakLkup.dat` may have different
  offsets. Explicit `make radio-sync` and `make radio-assets` are separate from the
  normal ROM build (the 448 MB NitroFS budget stays unchanged); `make stage-sd` copies
  them into `build/gtasads/` when present. At runtime `fs::radioRoot()` opens the
  packs from `sd:/gtasads/` or `fat:/gtasads/`, even with an embedded game ROM.
  User Tracks are excluded from both the menu cycle and the radio pack list.
- Loading job `jobAudio` (`audio::initGameStep`: surfaud, audio zones, preload). `EventVol.dat`
  (`[audio_config]` copy section) gives GetDefaultVolume per event.
- Cost: ~0.4 ms/frame idle (4 ambient loops), ~0.6 rain, ~0.9 under M4 fire; soft-float bound.
- Debug: PERF rows 21-22, MEM rows 17-18, `aud:` line in hudok / coltest; `GTASADS_AUDTEST`
  (AGENTS.md) records the mixer with the capture units to WAVs (`tools/audwav.mjs`).
  `GTASADS_RADIOTEST` enables Always Radio, retunes twice and records the track,
  streaming cost and mixer output. In a DEBUG DS SD run with the full 259 MB
  radio packs, stream service was usually ~0.5-0.7 ms, with occasional ~4.8 ms
  SD read spikes, no underruns; 2-second capture peak -15.9 dBFS, RMS -30 dBFS,
  clipping 0. DEBUG on-foot scene FPS was ~17-20 with radio and ~19-20 off,
  not a controlled release-build performance comparison.

## 9. Memory (`src/mem/`)

- Regions carved once from the heap (`budget.h`): SYS (picolibc malloc/new), SCRATCH (LIFO
  `mem::Scratch` RAII, spills to STREAM), PERM (bump, never freed), STREAM (TLSF, everything else).
- Every allocation is tagged (`mem::alloc(n, TAG_x)`): sys text model tex anim audio radar hud
  pack world col ped temp. `mem::summary/stats/check`. `mem::Pool<T>` (CPool port) for fixed-count objects.
- Temp file reads go to scratch. Static BSS ~130 KB; DS STREAM is about 2.6 MB with
  this build, while DSi gets the extra 12 MB. In a DS DEBUG city travel run STREAM
  reached ~2.5 MB used, PERM 238/256 KB and SYS 86/192 KB.
- PERM is never freed: allocate there only once per boot (guard with a pointer, e.g. timecycle).
- `mem::init` uses BlocksDS `reduceHeapSize()` to reserve SCRATCH, PERM and STREAM,
  leaving a separate 192 KB picolibc heap for stdio/FAT/libstdc++. `tlsf.cpp`
  is portable and passed a 400k-op host stress test (git history); keep it portable.
- Pool budgets for peds/vehicles/objects are already declared in `budget.h`, plus the world ones
  (`WORLD_*`: 192 model slots, 720 KB lists, 320 texture entries, 280 KB map VRAM (rest: vehicles), 96 sectors),
  collision `COL_CACHE_BYTES` 192 KB / `COL_NEAR_MAX` 48 (tag `col`).
- `tex::` slots: 384 (PERM), most of them map textures.

## 10. Asset pipeline (`tools/`)

- `make assets` and `make build` use `build/asset_build`, compiled from
  `tools/portable/asset_build.c` and the same portable C converters as WASM.
  `resources.toml` defines conversion rules; `build/asset_manifest` exports
  a path-free, byte-compatible `web/resources.json` for both CLI and browser.
  The Makefiles and CLI regenerate it when the source changes.
  `make sync SOURCE=/path/to/GTA` stages originals under `game/`, or
  `make assets SOURCE=/path/to/GTA` builds directly from the original install.
  CLI builds produce ROM and asset directories rather than ZIPs; the browser
  exports the SD ZIP. `make sync` stages selected original cutscene IMG entries
  as loose files while the direct build can extract them without staging.
  The independent `radio_streams` section is SD-only.
  C reads large IMG and audio files by range, accepts linked radio files,
  and converts every enabled non-radio section without a scripting-language converter.
  A local full game install produced 391 outputs (~389 MiB) and a validated
  392-entry ROM/SD ZIP, with the SD-only radio stations excluded. The generated
  assets, staged with the code-only DS ROM in an isolated melonDS SD profile,
  booted through the menu and intro to controllable CJ in gameplay.
  The Node browser smoke test also completed a local synthetic original-folder
  conversion and SD ZIP in headless Chromium; an actual Windows selection
  still needs user confirmation. Native C/WASM and the existing output agree
  byte-for-byte for
  world, peds, vehicles, entrances, radar, loose assets, text and all IMG
  entries, including seven DFFs checked against frozen reference conversions.
  MPEG and audio have decoder differences: native Vorbis output matches
  size/structure but differs slightly from browser/WASM bytes for full tracks.
  The C orchestration has a section-level stat-based cache and enforces
  `global.budget_mb` from `resources.toml`; `--force` bypasses the cache.
  It does not prune obsolete outputs or provide per-entry caching. The
  optional legacy Node CLI still supports `list`, `info` and `preview` using
  the same IMG/TXD/DFF/COL C parsers and
  native TXD decoder; PNG previews are written under `build/preview/`.
  The Node suite under `tools/tests/` checks frozen reference outputs and
  native/WASM/browser equivalence. No Makefile asset build, browser
  conversion or Pages deployment invokes the retired tooling. `build/asset_run`
  launches isolated emulator profiles from Makefiles.
  `tools/portable/` contains the C11 conversion core (`make -f tools/portable/Makefile native|wasm`);
  `build/libgtasads_assets.so` exposes the same functions to native callers.
  `build/assets_data_cli` is an incremental native orchestration entry point:
  `build/assets_data_cli GTA_FOLDER OUTPUT_DIR [world|peds|vehicles|entry_exits|map_points ...]`
  writes the five generated `data/` assets using the same C conversions as WASM,
  without overwriting existing outputs. It accepts `--bounds X0 Y0 X1 Y1`,
  `--sector N`, and `--no-lods`; the caller supplies the destination directory.
  With no sections it generates all five. `build/asset_build` now handles
  the remaining CLI sections; the browser still uses JS for ZIP export. The data-only native
  binary does not read `web/resources.json`. Its five outputs match
  the current locally built assets byte for byte on the real game directory.
  The native core covers DSPK, DTEX/TXD, IMG indexing, radar, ADPCM, map points, COL, IFP, DFF/DMDL conversion
  (cluster, QEM and wedge decimation, including skinned/rigid models), IDE and IPL text/binary
  records. Browser `img_worker.mjs` reads original IMG entries by range, resolves the
  same `resources.json` rules, runs TXD/DFF/COL/IFP conversion through the unified
  WASM module, and writes the same DSPK format via C callbacks. A mixed
  real-entry sample package matched frozen reference bytes. The pipeline also covers
  native ENEX-to-DENX parsing/packing (`build/enex_cli` for explicit IPL
  paths), autonomous `enexbuild.c` from gta.dat/IPLs
  (`build/enexbuild_cli` and `entrance_worker.mjs`), and
  DENX-to-DPOI map points. A real DENX/DPOI matched native C/WASM and reference bytes.
  The native core also parses COL archives for DWLD collision BVHs, IPL instance planning
  (LOD links, bounds and model filtering), gta.dat section parsing, main/interior IMG
  source lookup, model/TXD parent-table planning, sector bucketing and DWLD binary packing.
  `worldbuild.c` now orchestrates those readers and writers from original files,
  including all COL archives and both IMG files. The autonomous
  `build/worldbuild_cli` accepts the original folder; the browser uses synchronous
  range callbacks in `web/world_worker.mjs` so it need not load the entire
  IMG archives. The complete 35,708,100-byte DWLD matched the frozen reference;
  a bounded real world also matched native C and WASM byte for byte.
  The core also covers
  audio name/lookup tables, Ogg/Vorbis stream metadata and portable
  stb_vorbis v1.22 decoding (`vendor/stb_vorbis.c`, pinned to
  `1ee679ca2ef753a528db5ba6801e1067b40481b8`, locally patched to
  validate stream offsets before pointer arithmetic; vendored SHA-256
  `54fd6a64c05e7267e8950178b9bbe30f4387c921c1bc45f456be5389a698c54e`).
  Native CLI and browser share C encrypted-stream decryption,
  stb_vorbis decoding, stereo-to-mono conversion and DSND encoding. Small PCM
  differences from `ffmpeg` are accepted in media reference tests.
  The C core uses an integer 48-tap/512-phase windowed-sinc FIR kernel
  (`tools/generate_resample_table.mjs` produces its lookup table) to downsample
  to the DS rate without browser-dependent resampling. MPEG-1/MP2 decoding
  uses MIT-licensed `pl_mpeg.h` (pinned to
  `c871f2be022ece7ef4f64230b4fb8e1fb9eb6023`, SHA-256
  `3a8cb30c83c2a1147719c30fe0c8b93da2987aa43140077c575b39aaa75fc2c9`)
  for native/WASM movie conversion. The C route scales YUV frames, builds a
  median-cut 256-colour palette, downsamples decoded audio with the shared FIR
  and packs DVID; comparison with `ffmpeg` allows codec rounding differences.
  The core also covers DSND/DSBK/DSST/DSFX/DSBL audio packing (including native
  `build/audio_pack_cli` for DSFX) and
  encrypted-stream decryption, plus DVEH IDE/handling/special/colour/surface/water/train
  parsing and serialization (`build/veh_cli` from explicit source paths).
  `vehbuild.c` also assembles DVEH from an original folder through
  case-insensitive file callbacks; `build/vehbuild_cli` and browser
  `vehicle_worker.mjs` both use it. A real DVEH matched native/WASM
  byte for byte. The core also contains
  DPED IDE/stats/animation-group/ped+car group/zone/path parsing and graph packing, SCM zone
  population setup, popcycle text parsing and rescaling, model/stat/group tables and
  binary packing. `pedbuild.c` assembles DPED autonomously from the original
  installation; `build/pedbuild_cli` and browser `ped_worker.mjs`
  use this same path. The full 1,543,790-byte DPED matches
  frozen reference bytes, and a bounded real-world DPED matches native C/WASM byte
  for byte. Tests retain frozen hashes for matching non-multimedia formats.
  The CLI and browser both stream DSPK through the portable C writer.
  DFF sphere radii also use the portable reader during DWLD generation.
  `web/` hosts browser-side WASM integration, a streaming ZIP32/ZIP64 writer
  (ZIP64 for original-only PC exports),
  a path-free `resources.json` exported from `resources.toml` by native C, browser
  section/rule resolution checked against frozen rule selections, source-rate Web Audio
  PCM16 rounding/mixing checked against a real `ffmpeg` decode, and
  `web/streams.mjs` for C/WASM decryption, Vorbis decoding, FIR/ADPCM and DSND
  encoding (with browser-local Web Audio as a fallback), and `web/movies.mjs` for native/WASM
  MPEG-to-DVID conversion. The installer can now create the ZIP from the
  original GTA SA folder alone: `index.html`/`style.css` center the folder
  selector and ZIP action, with manual options collapsed, a current-task
  progress bar (indeterminate when no item count is available), and a second
  bar for the overall conversion stages and streamed ZIP entries. If a Windows
  directory picker omits `data/handling.cfg`, `folder.mjs` queries that file
  handle directly; a manual file picker is offered only when it remains missing.
  Workers read IMG archives by range, convert
  world, peds, vehicles, ENEX/DPOI, radar, loose assets and intro movies;
  SFX banks and encrypted Vorbis tracks are read by range and packed by the
  same C/WASM core. Existing `gtasads/` files may be combined with locally
  generated missing sections. `showSaveFilePicker` opens on the initial
  click, before asynchronous conversion, and ZIP output is streamed. A
  synthetic original-folder-only install produced a 30-entry ROM/SD ZIP in
  Chromium. Real-source SFX, loose TXD and radar were compared byte for byte
  against native conversion; Vorbis track structures and sizes agree, but
  native/WASM decoder rounding yields small byte differences. A complete local
  game folder also ran through the installer in Chromium: 16,172 gta3
  entries, SFX, streams, cutscene audio, models, world, movies and copied data
  yielded 392 ZIP entries and 408,640,138 bytes with a local SD ROM. That
  verification discarded ZIP writes after checking their sizes and central
  directory names; it did not persist game-derived files or upload them.
  Browser modules export these functions. `build/asset_mirror` verifies the
  latest release's code-only ROM SHA-256 and stages same-origin copies in
  `web/roms/` so a browser can read them; direct GitHub asset URLs do not
  allow cross-origin reads. Neither ROM mirror nor ZIP may include original
  GTA assets. `.github/workflows/pages.yml` builds the browser converters
  with a pinned Emscripten toolchain and deploys `web/` as a Pages artifact on
  main updates or manual dispatches from main after publishing a release
  (`gh workflow run pages.yml --ref main`). When a code-only ROM release exists,
  the workflow verifies its SHA-256 digest and mirrors it into the artifact;
  without a release the installer accepts a local SD ROM instead. Generated
  `.wasm`, module wrappers and mirrored ROMs are ignored by Git and cannot
  be served by a source-branch-only Pages deployment.
- `resources.toml`: `[global]`, `[defaults.<handler>]`, sections (`kind` = img/files/copy/sfx/
  streams/...) with `[[section.rule]]` (`match`, `match_ide`, `match_texture`, `remove`, handler
  overrides). Resolution: defaults -> section -> rules -> global multipliers.
- Readers/converters (`tools/portable/`): IMG, TXD (D3D8/9, DXT, PAL8...), DFF,
  COL, IFP (ANP3/ANPK), audio, video, world, peds and vehicles. `texture.c`/`dtex.c`
  implement mip selection, median-cut palettes and DS texture formats;
  `dmdl.c`/`cluster.c`/`qem.c` implement s16 mesh packing/decimation.
  `web/` orchestrates those same native C functions through WASM, and
  CLI builds call the shared C implementations directly via `build/asset_build`.
- Output formats (details in `ds_formats.h`): DSPK packs (`models/gta3.dspk`, `gta_int.dspk`,
  `player.dspk`, `anim/anim.dspk`) with original entry names; loose files keep lowercased paths;
  `data/**` and `text/*.gxt` verbatim (runtime must lowercase paths read from data files),
  `data/world.dwld` (map placement + collision, sections 6b / 6c);
  `audio/sfx/*.dsfx` + `banks.dsbl`, `audio/streams/*.dsst` (DSND, IMA-ADPCM).
- DSPK: entry names are the original ones (`infernus.dff`), payload in DS format (DMDL, DTXD,
  DCOL, DANM); `.ipl/.dat` inside IMGs copied raw. TOC sorted by FNV-1a(lowercase name),
  16 B/entry in RAM (gta3 = 256 KB, hence the sparse index). DSND = DS IMA-ADPCM (4-byte header,
  nibbles low first) or PCM8/16. `banks.dsbl` maps global bank id -> pak/index.
- World (`kind = "world"`, `tools/portable/worldbuild.c`): gta.dat -> IDE objs/tobj/anim/txdp, IPL inst
  + binary `<ipl>_stream<N>.ipl` from gta3.img and gta_int.img (lod indices point into the text IPL),
  all IPL areas retained, LODs retained (`lods = true`, 100 m linked HD/LOD switching), no `bounds` crop
  (all exterior San Andreas + IPL interiors); only sectors around the player are resident. Ped/traffic
  paths also cover the exterior through a separate streamed DPED v5 graph (section 6e).
  ~50,769 instances, ~12,796 models, ~14,280 sectors and ~34 MB DWLD v6; quaternion
  negated + CMatrix::SetRotate like LoadObjectInstance; model radius from the dff spheres; the
  models' COL records (section 6c) appended after the instances. Render radii include
  each atomic's transformed geometry sphere, including its parent frame chain.
  Not cached per entry (~50 s for the full world; a dff parse per referenced model).
- Map models (rule `match_ide = "data/maps/**/*.ide"`): ratio 0.25 clustering with `min_area 0.85`
  (target grows until 85% of the surface survives) and `max_shift 0.5` m (grow the target
  rather than moving building corners too far, but stop at the existing `max_tris`/area
  output so the polygon budget is not raised without bound); mostly-horizontal geometry (`is_flat`,
  ground/roads/bridge decks) uses `decimate_wedge` instead (`ground_qem`): quadric half-edge
  collapses on the welded mesh, borders locked, seams only collapse wedge-to-wedge, folds rejected
  -> no holes/cracks (clustering kept the area with folded tris and showed the sky through).
  Textures 32 px, ground-ish names (`*road*`, `*pave*`, ...) 64 px. `match_ide` accepts globs.
- Decimation: vertex clustering by default (fast, moves seam verts); `model.decimate = "qem"`
  (player_img) = quadric half-edge collapses with open-edge/UV-seam verts locked and same-bone
  collapses only, so runtime-assembled CJ parts stay crack-free.
- CJ shoulders: after the pose blend `CPed::ShoulderBoneRotation` (bones 301/302 are the deltoids:
  upper-arm matrix with half the twist vs the clavicle). Skipping it = boxy shoulders.
- Intro converter note: ffmpeg's rawvideo pal8 output appends a 1024 B palette per frame; the
  converter detects the stride (slicing at W*H drifts 4 rows/frame).
- `tex4x4` is not used yet.
- Pipeline outputs: `build/assets_cache/` (safe to delete), `build/assets_report.json` (per-entry
  errors), `build/assets_manifest.json` (stale outputs pruned on full builds), `build/preview/`.
- Changing a binary layout: edit the writer AND `ds_formats.h`, bump that format's version.
- Known gaps: 2dfx, night vertex colours, second UV set, material effects, COL face groups and
  shadow meshes, IFP beats; GXT/FXP/SCM copied raw; no tex4x4; DSPK ignores hash collisions;
  `las.ifp` (ANPK) unsupported. Disabled by default: speech paks; radio requires a separate SD build.
- The source install is modded: `data/timecyc.dat` is a modded timecycle (both it and
  `_timecyc.dat` differ from stock); runtime uses `timecyc.dat` like the game.

## 11. Optimisation strategies used everywhere

- Fixed point in hot paths (4.12 / 20.12 libnds types); floats remain in gameplay, camera
  and audio. Positive distance roots in player/peds/audio use BlocksDS `hw_sqrtf` (not in IRQ
  handlers), and movement/camera angles use the libnds 4.12 sine/cosine table. A DS emulator
  microbenchmark found ~9x faster roots with no difference across 256 nonnegative inputs and
  ~12x faster trigonometry with at most 0.00027 absolute error over 1024 angles; measure on
  hardware before treating either ratio as definitive. Frequent movement/vehicle headings use
  `trig::atan2` (BlocksDS `atan2_f32`, falling back to `atan2f` if nonzero inputs quantize
  to zero); CJ's Euler extraction retains float precision and pedestrian AI retains its
  more accurate polynomial. Byte-array integer lerps blend tables.
- Build once, replay many: GX display lists DMA'd per frame; CPU only touches matrices.
- Patch instead of rebuild: change a few list words (CJ colours) only when the value changes.
- Recompute on change: fog table, HUD blocks (hash), radar only region every frame.
- Never block a frame: loading jobs with a time budget; streaming reads capped per frame.
- Small resident sets: sparse TOC indexes + page LRU, per-entry TXD reads, pinned clip sets.
- Hardware tricks instead of CPU work: constant-depth sky projection, GE lines, hardware fog,
  manual translucent sort, vblank-latched registers.
- Measure: PERF tab (cpu, sections, polys), DEBUG `hudok` marker for headless numbers.

## 12. Porting map (gta-reversed `source/game_sa/`)

Streaming.cpp/StreamingInfo (model streaming), FileLoader.cpp (gta.dat, IDE, IPL), IplStore,
TxdStore, Models/ (ModelInfo), Collision/ (incl. ColourSet), Animation/ (AnimManager),
Audio/ (AEBankLoader, AESoundManager, AEPed/Weapon/WeatherAudioEntity, AmbienceTrackManager,
AudioZones), Renderer.cpp, World.cpp, Entity/, Pools/, Camera.cpp,
Hud.cpp, Radar.cpp, TimeCycle.cpp, Weather.cpp, Clouds.cpp, Coronas.cpp, Clock.cpp, Skidmarks.cpp, WaterLevel.cpp,
`app/app_light.cpp` (lighting setup), Scripts/ (SCM VM), Core/. Vehicles: Automobile.cpp, Bike.cpp, Boat.cpp, Heli.cpp, Plane.cpp, Train.cpp, Vehicle.cpp (ProcessWheel, FlyingControl, ProcessBoatControl), Physical.cpp, cTransmission.cpp, cHandlingDataMgr.cpp,
Audio/Entities/AEVehicleAudioEntity.cpp (section 6d). Ported so far: Clock (in player),
TimeCycle, Weather, Clouds (sky polys + Render), Coronas (sun only), Hud, Radar, MenuManager,
LoadingScreen, Text/Font, ClothesBuilder (CJ), parts of Ped/PlayerPed control, FileLoader
(LoadObjectTypes/LoadObjectInstance/LoadCollisionFile, offline in `worldbuild.c`), a CStreaming/CRenderer
subset (world.cpp), CCollision line/sphere tests + CTempColModels ped spheres (collision.cpp), CPopulation /
CPopCycle / ped tasks / CWanted chaos (section 6e: Population.cpp, PopCycle.cpp, PathFind.cpp, Tasks/TaskTypes/*, Wanted.cpp).
