# librayman64

Rayman from *Rayman 2: The Great Escape* (N64) packaged as a drop-in library, the way
[libsm64](https://github.com/libsm64/libsm64) packages Mario from *Super Mario 64* and `libjim64` packages
Earthworm Jim.

Rayman runs on Rayman 2's own recompiled code (N64Recomp of the US ROM; recomp project in `recomp/`, generated C in
`gen/`). That includes:
- movement and physics, the whole action state machine (walk/run, jump, helicopter, strafe, the charged and
  normal fist shot, hurt, death);
- animation, his mesh and textures;
- his sound effects through the game's own audio engine.

The host supplies only collision, input and a camera direction, then draws the triangles it gets back.

No game data ships here. The user's own ROM is loaded at runtime (`ray64_global_init`), together with an 8 MB state
image the library boots from. `tools/setup.py` makes that image, `ray64-state.bin`, from your ROM: the Woods of
Light learn level with the powers unlocked (fist upgrades, helicopter, charged shot), 15/24 hp.

## Download (no build needed)

The [Releases](https://github.com/groovyguy99/librayman64/releases) page has a ready-made Windows x64 build:
`ray64.dll`, `ray64.lib`, `include/libray64.h` and `ray_statemaker.exe`. All you need with it is your own Rayman 2: The Great Escape (USA) ROM.

1. Make the state image from your ROM once: `ray_statemaker.exe "Rayman 2 - The Great Escape (USA).z64" ray64-state.bin`. It checks that the ROM is the
   unmodified US release (any byte order) and boots it to make the image.
2. Link `ray64.lib` (or load `ray64.dll`) in your game, include `libray64.h` and pass the ROM and `ray64-state.bin` to `ray64_global_init`.

No compiler, Python or Visual C++ redistributable is needed. To build it yourself instead, see Build below.

## API (include/libray64.h)
| libsm64 | librayman64 |
|---|---|
| `sm64_global_init(rom, texture_out)` | `ray64_global_init(rom, size, state_image, size, atlas_out)` (+ `ray64_register_debug_print_function`) |
| `sm64_static_surfaces_load` | `ray64_static_surfaces_load(surfaces, n)` **or** live callbacks `ray64_set_collision(&Ray64Collision{find_floor, find_ceiling, resolve_walls, find_water}, user)` |
| `sm64_mario_create(x,y,z)` | `ray64_rayman_create(x,y,z)` / `ray64_rayman_delete` |
| `sm64_mario_tick(id, inputs, state, geometry)` | `ray64_rayman_tick(id, &Ray64Inputs, &Ray64State, &Ray64GeometryBuffers)` (30 Hz) |
| `sm64_set_mario_position/health` | `ray64_rayman_set_position`, `ray64_rayman_set_health` |
| attack volumes (host-side hit tests) | `ray64_get_attacks(id, out, max)` gives live fist shots as position/radius/handle |
| `sm64_audio_tick` | `ray64_audio_tick(queued, desired, out)`: 22050 Hz stereo; `ray64_set_volume`, `ray64_set_music_volume` (music muted by default) |
| texture atlas | 1024x1024 RGBA atlas + `ray64_texture_count/info` for native N64-style texture pages |

Rayman keeps his regular white gloves. `ray64_set_golden_fist(1)` turns on Rayman 2's gold Golden Fist gloves
instead (the game picks between the two through a material variant selector at 0x800C8DB2).

Coordinates are y-up. Rayman is about 2.2 units tall, and `Ray64State` gives position, velocity, facing, hp/max,
the action/state id and flags.

Buttons use the N64 layout:
- A: jump; hold it in the air for the helicopter.
- B: fist shot; hold to charge.
- Z: strafe.
- L/R: look.

The stick is camera-relative, set with `cam_look_x/z`.

### How it works
- Rayman stays inside Rayman 2's own level, near its spawn point, and the host's position is added as an offset
  (a virtual origin). This keeps the game's sector visibility, which draws him, and its camera happy anywhere in
  the host world. When he drifts more than 4 units, he, the camera and his fists are shifted back and the shift
  goes into the offset.
- Collision: each frame the game's top-level IPO collision walk for Rayman is replaced by one GEO object that the
  library builds from the host's floor/wall/ceiling answers. The game's real sphere-vs-triangle code runs on it.
- Drawing: the library captures Rayman's display list (plus the always-object fist sprite, turned into a
  billboard) and turns it into triangles in host coordinates.

## Build
You need Windows, Python 3, git and Visual Studio 2022 or newer with "Desktop development with C++" and
"C++ Clang tools for Windows".

1. `python tools/setup.py "path/to/Rayman 2 - The Great Escape (USA).z64"` (once; any byte order).
   It checks the ROM (USA), builds N64Recomp, generates `gen/`, runs `build.bat`, and then runs the state maker:
   `build/ray_statemaker.exe` boots the game with nothing drawn, answers the Controller Pak notice, presses Start
   at the title, and from the main menu takes Rayman to the Woods of Light learn level through the game's own level
   change. It presses A through Murfy's talk, gives the powers, loads the level once more (Rayman takes his powers
   as a level loads) and, once he has stood there for 300 frames, saves `ray64-state.bin`. This takes about a
   minute and gives the same image every time.
2. `build.bat` rebuilds `build/ray64.dll`, `build/ray64.lib` and the probes after a change.
3. Check: `build/ray64_test.exe recomp/roms/rayman2.us.z64 ray64-state.bin 600` should print Rayman's position
   and end with `done`.

- Regenerating `gen/` after a change to the override list: `python tools/gen_recomp.py recomp/RecompiledFuncs gen`.
  Functions in its `OVERRIDES` list are renamed `ray64_orig_<name>`, and the library supplies its own `<name>`.
- `tools/statemaker/` is the state maker: a small threaded libultra layer with an in-memory Controller Pak
  (`sm_runtime.c`) and the steps for this game (`ray_statemaker.c`). `SM_LOG=1` prints its progress.
- `build_dbg.bat` builds RelWithDebInfo `ray64_test` / `tele_probe`; a crash prints a symbolized stack
  (`tests/crash_handler.h`).

Smoke tests (run with `build` on PATH):
- `build/ray64_test.exe recomp/roms/rayman2.us.z64 ray64-state.bin 600`: walk + jump, prints positions.
- `build/moves_probe.exe` (MOVES letter script) and `build/atk_probe.exe`: fist volumes and set_health.
- `COL=1 TELE="0 0 0" build/tele_probe.exe`: teleport + walk under host collision. Rayman must keep 319 triangles.

## Example host
The example host integration is in `src/jim/rayman_player.cpp`:
- **K** or **D-pad Left** turns the character wheel (Banjo → Jim → Rayman). It takes effect 0.7 s after the last
  turn. **J** still toggles Jim directly, and `TOOIE_RAY=1` starts as Rayman.
- Scale is 80 (`TOOIE_RAY_SCALE`), which makes Rayman about as tall as Banjo.
- Tooie collision answers his floor/wall queries.
- His fists defeat Tooie enemies (enemy array 0x80136EE0 → func_800FFAB0, one hit per fist), and he answers
  Tooie's attack query like Banjo's claw swipe.
- Each honeycomb Banjo's body loses takes Rayman hp. At 0 he plays Rayman 2's death, then stands up with full hp.
- His sounds play through SDL.
- Logs: `TOOIE_RAY_LOG=1`, `TOOIE_RAY_SHOTLOG=1`. Test hook: `TOOIE_RAY_TEST_HURT=<frame>`
  (`TOOIE_RAY_TEST_HURT_EVERY=<n>`).

## Limits
- One Rayman per process (the whole Rayman 2 runtime is one 8 MB RDRAM image).
- Swimming, hanging/climbing on ledges, purple lums, and the moves that need level objects are not driven by the
  host. The host collision exposes only floor, walls, ceiling and water height.
- Rayman 2's own level characters in the state image are parked far below the level and not updated (one of them,
  a lum above the start point, caught Rayman on every standing jump). Set RAY64_KEEP_LEVEL=1 to keep them.

## Rendering notes
- Rayman's body-part lists are chained inside his own display-list buffer and the last one has no end command.
  The converter stops every nested list at the end of what the game wrote this frame; before this it ran on into
  the next object's list and drew level pieces while he helicoptered.
- See-through parts (the helicopter hair: one blurred disc quad that replaces the ponytail) are not in his own
  list. The game queues them in the sorted transparent list (write pointer 0x800C8C30) and draws them after all
  objects. The library notes which of his child objects (type 8, drawn by 800AAA48) drew nothing, finds their
  entries in that list (G_MTX ... G_DL part) and converts them too. Their texture alpha follows brightness, since
  the game blends them additively and hosts usually draw Rayman with an alpha test.
- Debug: RAY64_DEFERLOG=1 logs deferred parts and their entries; RAY64_DLLOG=1 logs every G_DL.
- Music is muted by default (Rayman 2's level music would play under the host's).

## Not in this repository

This repository holds source only. No game data is included, so you need your own copy of the game:

- The ROM is not included.
- The generated C code is not included. `tools/setup.py` makes it from your ROM with N64Recomp and the configs in
  `recomp/`.
- The 8 MB state image is not included. It is a snapshot of the game's memory, so `tools/setup.py` makes
  `ray64-state.bin` from your ROM.
- Builds and the test dumps (textures, sounds, screenshots) are not included.
