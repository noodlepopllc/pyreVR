
# PowerVR2-Style Flat 3D Engine & Character Timeline Studio

A zero-dependency, pure **C99** 3D software rasterizer and skinned character/animation studio built to compile in milliseconds with **TinyCC (`tcc`)** on Windows.

Inspired by **Sega Model 1 (*Virtua Fighter*)** flat-shaded polygon aesthetics and **PowerVR2 (Dreamcast)** Tile-Based Deferred Rendering (TBDR), the engine renders 720p scenes into L1-cache-sized `32×32` screen tiles with per-triangle directional sunlight, planar floor shadows, 2-bone Linear Blend Skinning, anatomically constrained joints (per-bone Euler ranges and angular-velocity limits), capsule collision detection, and plain-text pipe-delimited (`|`) asset loading.

---

## 1. Project File Map

```
pyreVR/
├── build.sh          Build script. Run from this folder:  ./build.sh
├── src/              All C sources and headers
├── documents/        Authoring reference documentation
├── bin/              Compiled executables (created by build.sh, git-ignored)
├── tcc/              Vendored TinyCC toolchain (git-ignored)
├── character.txt     Editor-generated asset files (git-ignored)
├── anim_clip.txt
└── level.txt
```

The three `.txt` assets are resolved as **argument → `PYRE_DATA` → bare name in the current
working directory**. With nothing configured, run the executables from the repo root
(`./bin/char_editor.exe`), not from inside `bin/`. To keep assets somewhere else entirely, point
`PYRE_DATA` at a folder and every read and write follows it:

```sh
PYRE_DATA=../projects/hero_07 ./bin/char_editor.exe   # reads/writes ../projects/hero_07/*.txt
```

No command-line arguments are needed for this, and with `PYRE_DATA` unset behaviour is exactly as
before.

| File | Role |
| :--- | :--- |
| **`src/pvr_engine.h` / `src/pvr_engine.c`** | **Core 3D Renderer.** Zero game knowledge. Handles camera projection, near-plane Z-clipping, `dot(N, L)` flat lighting, planar floor shadows, `32×32` tile binning, and L1 depth/tag rasterization. |
| **`src/mannequin.h` / `src/mannequin.c`** | **Skinned Skeleton & Physics.** 16-bone hierarchy, 2-bone Linear Blend Skinning (LBS), per-bone anatomical range-of-motion and angular-velocity limits, rate-limited pose transitions, 3D segment-to-segment capsule hit/hurtbox detection, and a split between each bone's immutable `default_role` and its live `active_roles`. |
| **`src/humanoid_data.h`** | **Anatomical Low-Poly Base Mesh & Presets.** Procedural ~200-triangle low-poly mesh builder (Male/Female/Heavy variants, weapons, color palette) and built-in starter poses. |
| **`src/asset_io.h`** | **Plain-Text Asset Serializer.** Saves and loads `character.txt` and `anim_clip.txt` using human-readable `|`-delimited lines. |
| **`src/voxel_world.h`** | **Voxel Arena & Terrain.** `32×16×32` block grid with a 9-material palette, face-culled mesh emission, per-block collision lookups, and `level.txt` save/load. |
| **`src/char_editor.c`** | **Win32 Character & Timeline Studio.** Double-buffered GDI window (`BitBlt`), frame pacer at `PVR_TARGET_FPS` (30 by default, set in `pvr_engine.h`), visual timeline + acceleration curve editor with switchable 8- or 16-slot tracks (`R`), and 3D hitbox gizmos. |
| **`src/fighter_game.c`** | **Playable Demo Game.** Loads `character.txt` / `anim_clip.txt` / `level.txt` (falling back to the built-in mesh, a 3-key jab clip, and a default courtyard), and layers hit-stop, knockback, pushbox separation, block states, voxel gravity, jumping, ledge step-up, and a sparring AI on top of the engine. |
| **`src/voxel_editor.c`** | **Win32 Voxel Block Builder.** Place and erase blocks in a live 3D viewport, scale the preview dummy, load arena presets, and save/load `level.txt` for use by `fighter_game.exe`. |
| **`src/render_sheet.c`** | **Headless Animation Contact Sheet.** Console tool (no window) that writes a 24-bit BMP grid from an `anim_clip.txt`, in either **keyframe mode** (one cell per authored pose) or **sample mode** (evenly spaced interpolated frames), for reviewing an animation without opening the editor. |
| **`documents/LLM_ANIMATOR_GUIDE.md`** | **Authoring Reference.** The `K\|` line format, the 16-bone hierarchy with sign conventions and anatomical limits, collision-role defaults, and how to read a contact sheet. Written for an AI or human editing `anim_clip.txt` directly. |

---

## 2. Building & Running

Builds require no dependencies beyond the bundled `tcc/` folder. **This folder is git-ignored**, so on a fresh
clone drop a [TinyCC](https://bellard.org/tcc/) Windows build in as `tcc/` (the compiler binary must be
`tcc/tcc.exe`). Then run [`build.sh`](build.sh) from the repo root to compile all four executables into `bin/`:

```sh
./build.sh
```

Or invoke **TinyCC** directly:

```sh
mkdir -p bin
tcc/tcc.exe -O2 -Isrc src/char_editor.c  src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/char_editor.exe
tcc/tcc.exe -O2 -Isrc src/fighter_game.c src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/fighter_game.exe
tcc/tcc.exe -O2 -Isrc src/voxel_editor.c src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/voxel_editor.exe
tcc/tcc.exe -O2 -Isrc src/render_sheet.c src/pvr_engine.c src/mannequin.c -o bin/render_sheet.exe

./bin/char_editor.exe
```

`char_editor`, `fighter_game`, and `voxel_editor` read and write `character.txt` / `anim_clip.txt` /
`level.txt` from the current working directory (or `PYRE_DATA`), so launch them from the repo root
unless you have configured that variable. `render_sheet` is a headless console tool — it opens no
window and writes a BMP instead:

```sh
./bin/render_sheet.exe                              # every authored keyframe -> walk_sheet.bmp
./bin/render_sheet.exe character.txt anim_clip.txt out.bmp
./bin/render_sheet.exe -s -n 16 character.txt anim_clip.txt out.bmp
./bin/render_sheet.exe --help
```

It has **two modes**, because they answer different questions:

| Mode | Cells show | Use it to catch |
| :--- | :--- | :--- |
| `--keys` (default) | One cell per **authored keyframe**, rendered exactly as keyed | A wrong or broken pose, a bone parked on a joint limit, a frame you meant to delete |
| `--samples` | N evenly spaced **interpolated samples** across the loop | Bad in-betweens, popping, floaty easing, timing that reads wrong in motion |

`-n N` sets the cell count; the grid is always 4 cells wide, so `N=8` gives 4×2 and `N=16` gives 4×4. In
`--keys` mode it defaults to every keyframe in the clip, so a 16-frame animation produces a 4×4 sheet — one
cell per frame, nothing hidden between the keys. In `--samples` mode it defaults to 8.

Sample times are cell-centred (`(i + 0.5) / N × cycle`), so a looping clip never doubles back onto its first
pose. Note that a uniform sample grid straddles keyframes symmetrically, so mirrored cells can land on the
identical pose in a ping-pong clip — that is correct, not a stalled render.

---

## 3. Editor Controls (`bin/char_editor.exe`)

On launch, the editor starts paused in a Neutral Standing Pose (K1) inside **Timeline & Pose Studio** mode. Press `M` at any time to switch between **Timeline & Pose Studio** and **Mesh & Color Editor**.

### Global Controls (Work in Both Modes)

| Key | Action |
| :--- | :--- |
| `M` | Switch between Timeline & Pose Studio and Mesh & Color Editor |
| `Left` / `Right` Arrows | Spin the turntable 360° around the character |
| `Up` / `Down` Arrows | Raise or lower the camera height |
| `P` / `Shift + P` | Save / Load `character.txt` |
| `O` / `Shift + O` | Save / Load `anim_clip.txt` |

### Mode A: Timeline & Pose Studio (`M`)

| Key | Action |
| :--- | :--- |
| `Tab` | Cycle through all 16 bones (`0:Pelvis` → `15:Weapon`). The selected bone shows a gold 3D octahedron marker in the viewport. |
| `N` | Reset the active keyframe (K#) to a clean Neutral Standing Pose |
| `Y` | Cycle and load built-in Preset Poses into K# (Neutral → Fighting Idle → Straight Jab → High Kick → Guard Block) |
| `F` | Cycle the selected bone's Collision Role on K#: `NONE` → `HURTBOX` → `HITBOX(ATK)` (active hitboxes render with a red 3D marker) |
| `W` / `S` | Rotate selected bone Pitch (X) |
| `A` / `D` | Rotate selected bone Yaw (Y) |
| `Q` / `E` | Rotate selected bone Roll (Z) |
| `I` / `K` | Move whole character Forward / Backward (`root_offset.z`) — lunges / backsteps |
| `J` / `L` | Move whole character Left / Right (`root_offset.x`) — sidesteps |
| `U` / `H` | Move whole character Up / Down (`root_offset.y`) — jumps / crouches |
| `Z` | Step backward one keyframe (K#) |
| `X` | Step forward one keyframe (clones current pose into a new keyframe slot; at the slot limit it reports the track is full) |
| `R` | Toggle the track between **8-slot** and **16-slot** mode. Shrinking clamps the track and reports which keyframes it dropped |
| `Backspace` | Delete the currently selected keyframe |
| `[` / `]` | Decrease or increase keyframe duration by exactly one frame (1/30 s), from 2 frames to 1.00 s |
| `G` | Cycle Acceleration Curve (`LINEAR` → `ACCEL(t^2)` → `DECEL` → `SMOOTH`) |
| `T` | Toggle Cancel Window (`[CAN]` Cancellable vs. `[LOCK]` Committed) |
| `Space` | Play / Pause the 30 FPS animation loop |
| `B` | Test Feint / Interrupt Cancel during playback (`[CAN]` frames blend back to K1; `[LOCK]` frames refuse to cancel) |

> **Anatomical joint limits are live while posing.** Every rotation is round-tripped through the rig, so a bone
> stops at its configured range of motion (e.g. the elbow bends only one way, the knee the other). Holding a rotate
> key parks the limb on the stop instead of letting it hyperextend, and the clamped angle is written back into the
> keyframe — what you see in the viewport is exactly what gets saved and played back.

### Mode B: Mesh & Color Editor (`M`)

| Key | Action |
| :--- | :--- |
| `1` – `8` or `Tab` | Select part group: 1:Head, 2:Torso, 3:Pelvis, 4:Arms, 5:Hands, 6:Legs, 7:Feet, 8:Right-Hand Prop |
| `C` | Cycle color swatch on the selected part |
| `V` | Cycle 3D shape variant on the selected part (0 = Male, 1 = Female, 2 = Heavy; Weapon: None / Sword / Staff / War Hammer) |
| `W` / `S` | Zoom camera in and out |

---

## 4. Demo Game (`bin/fighter_game.exe`)

`fighter_game.c` is the reference consumer for the assets authored in the editor. On startup it tries to load
`character.txt`, `anim_clip.txt`, and `level.txt` from the working directory; if any is missing it silently
falls back to the procedural `humanoid_data.h` mesh, a built-in 3-key jab clip, and a default courtyard arena.

| Key | Action |
| :--- | :--- |
| `A` / `D` | Step left / right (neutral state only, and never during hit-stop) |
| `W` | Jump — only while grounded; gravity and voxel support are resolved per frame |
| `J` | Play the active `anim_clip.txt` attack clip |
| `L` | Hold Guard — blocks cleanly, but a `LOCK` frame cannot be cancelled into guard |

Combat model: capsule `HITBOX` vs. `HURTBOX` contact applies **−12 HP** on a clean hit or pure knockback when
guarded, freezes both fighters for 3 frames of hit-stop, and pushes them apart. A shared pushbox keeps fighters
from overlapping, the camera auto-frames the midpoint between them, and a round resets on K.O. or when a fighter
falls more than 1.5 m below the arena floor. Fighters collide with voxel walls, step up single-block ledges, and
are pulled down by gravity. Player 2 runs a simple sparring AI that closes distance, guards against incoming
clips, and answers with its own attack.

Pose transitions are **rate-limited, not teleported**: when a clip ends or a fighter folds into guard, each bone
ramps toward its (joint-clamped) target at its own `max_vel` rather than snapping. A short watchdog guarantees the
blend settles even if a limit would otherwise keep it moving.

---

## 5. Plain-Text Asset Formats (`|`-Delimited)

All three formats are line-oriented: one record per line, fields separated by `|`, and `#` introduces a comment.

### `character.txt`

```text
# Mannequin Skinned Mesh (16 bones, 148 verts, 272 tris)

# B|par|ox|oy|oz|ex|ey|ez|rad|def_role|minx|miny|minz|maxx|maxy|maxz|max_vel
B|-1|0.000|0.960|0.000|0.000|0.200|0.000|0.180|1|-0.450|-0.800|-0.450|0.450|0.800|0.450|7.00

# V|x|y|z|b0|w0|b1|w1
V|0.050|0.920|0.080|0|1.00|0|0.00

# T|i0|i1|i2|hex_color|part_group
T|0|6|7|008A929A|2
```

| Record | Fields |
| :--- | :--- |
| `B` (bone) | `parent` index (`-1` = root), local `offset` xyz, `bone_end` xyz (local capsule axis), `radius`, `default_role` (0 = none, 1 = hurtbox, 2 = hitbox), then the anatomical range of motion: `min` xyz, `max` xyz euler radians, and `max_vel` rad/s |
| `V` (vertex) | bind-space position xyz, primary bone `b0` + weight `w0`, secondary bone `b1` + weight `w1` (2-bone LBS) |
| `T` (triangle) | vertex indices `i0` `i1` `i2`, 8-bit-per-channel hex color, `part_group` (0 = Head … 7 = Right-Hand Prop) |

The 7 limit fields after `default_role` are optional: a 9-field `B|` line still loads and simply keeps the
defaults (±π on every axis, 24 rad/s), so hand-written meshes from before joint limits still parse.

### `anim_clip.txt`

```text
# K|duration|ease|cancellable|root_x|root_y|root_z|roles(16)|rot0(x,y,z)|...|rot15(x,y,z)
K|0.180|3|1|0.000|-0.020|0.000|1,1,1,1,1,0,1,1,0,1,1,0,1,1,0,0|0.020,-0.120,0.000|...
```

One line per keyframe (up to `MAX_TIMELINE_KEYS` = 16). `ease` is `0` = LINEAR, `1` = ACCEL(t²), `2` = DECEL,
`3` = SMOOTH; `cancellable` is `1` for a `[CAN]` frame that accepts a feint cancel, or `0` for a committed
`[LOCK]` frame that refuses one. The `roles` list is 16 comma-separated collision roles applied live when that
frame is active, followed by 16 pipe-separated `(pitch, yaw, roll)` euler triples in radians.

`char_editor` edits in either an **8-slot** or **16-slot** track (`R` toggles). Storage is always 16, so a 16-key
clip loads whole in 16-slot mode; loading it in 8-slot mode keeps the first 8 and says so. `fighter_game` and
`render_sheet` always read the full 16.

### `level.txt`

```text
# pyreVR Voxel Level (block_size=1.00)
S|1.000
V|10|0|10|1
V|11|0|10|1
```

`S` sets the block size in world metres (one line, must appear before the blocks that use it). Each `V` is one
solid voxel as `grid_x|grid_y|grid_z|material` on a `32×16×32` grid, where material indexes the palette:
`1` Cobblestone, `2` Terracotta Brick, `3` Moss/Grass, `4` Timber, `5` Temple Gold, `6` Dark Slate,
`7` Sandstone, `8` Crystal/Water. Empty cells are simply omitted.

### Loading Assets in Your Own Game

```c
#include "pvr_engine.h"
#include "mannequin.h"
#include "asset_io.h"

Mannequin p1;
TimelineKey jab_clip[MAX_TIMELINE_KEYS];
int jab_len = 0;

load_character_txt("character.txt", &p1, (Vec3){-0.8f, 0.0f, 0.0f}, 1.5708f);
load_timeline_txt("anim_clip.txt", jab_clip, &jab_len);
```

