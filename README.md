
# PowerVR2-Style Flat 3D Engine & Character Timeline Studio

A zero-dependency, pure **C99** 3D software rasterizer and skinned character/animation studio built to compile in milliseconds with **TinyCC (`tcc`)** on Windows.

Inspired by **Sega Model 1 (*Virtua Fighter*)** flat-shaded polygon aesthetics and **PowerVR2 (Dreamcast)** Tile-Based Deferred Rendering (TBDR), the engine renders 720p scenes into L1-cache-sized `32×32` screen tiles with per-triangle directional sunlight, planar floor shadows, 2-bone Linear Blend Skinning, anatomically constrained joints (per-bone Euler ranges and angular-velocity limits), capsule collision detection, and plain-text pipe-delimited (`|`) asset loading.

---

## 1. Project File Map

```
pyreVR/
├── build.sh          Build script. Run from this folder:  ./build.sh
├── src/              The engine and the editors/tools (C sources and headers)
├── examples/         Games built on the engine (they include src/ headers via -Isrc)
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
| **`src/char_editor.c`** | **Mesh, colour and rig editor.** Turntable, per-part colour/variant/scale, 3D hitbox gizmos. |
| **`src/anim_editor.c`** | **Keyframe and timing editor.** Visual timeline + acceleration curve editor with switchable 8- or 16-slot tracks (`R`), posing clamped by the opened rig's joint limits. |
| **`src/studio_host.h`** | The plumbing both editors share: window, double-buffered GDI DIB (`BitBlt`), menu and file dialogs, frame pacer at `PVR_TARGET_FPS` (30 by default, set in `pvr_engine.h`), camera, stage, pedestal, gizmos, text. |
| **`src/pick_file.h`** | The standard Windows Open / Save As dialog. |
| **`examples/fighter_game.c`** | **Example game — the first game's starting point.** Lives in `examples/` because it is built *on* the engine rather than being part of it; it includes the engine headers by bare name and relies on the build's `-Isrc`. Loads `character.txt` / `anim_clip.txt` / `level.txt` (falling back to the built-in mesh, a 3-key jab clip, and a default courtyard), and layers hit-stop, knockback, pushbox separation, block states, voxel gravity, jumping, ledge step-up, and a sparring AI on top of the engine. |
| **`src/voxel_editor.c`** | **Win32 Voxel Block Builder.** Place and erase blocks in a live 3D viewport, scale the preview dummy, load arena presets, and save/load `level.txt` for use by `fighter_game.exe`. |
| **`src/pyre_vm.h`** | **Scripting Core.** Tokenizer, integer data stack, arity-checked word dispatch. Knows nothing about voxels or meshes: words reach their state through an opaque `ctx`, so a new domain is a new word table, never an edit here. |
| **`src/pyre_run.c`** | **Console Script Runner.** Runs a level build script with no window, decides what the frames it produces become, and exits nonzero when an `assert-` fails. The headless front door for the same operations the GUI editors perform. |
| **`src/pyre_words_world.h`** | **World Word Table.** The voxel/box/stairs/camera words, each a thin wrapper over the same C functions the editor keys call. Registers itself into a `PyreVm` through `ctx`, which is the seam every future domain (meshes, bones, animation) will use. |
| **`src/pvr_image.h`** | **Stored Images.** Header-only PCX and BMP codecs, so a frame or an authored sprite can live on disk and come back byte-identically. PCX is the storage format (8-bit indexed, RLE, no dependencies); BMP exists only to talk to paint programs. Also `pvr_blit`/`pvr_stretch`, which put images into the background and overlay layers. |
| **`src/anim_studio.h`** | **Animation Core.** Everything that turns a `character.txt` and an `anim_clip.txt` into pixels — pose evaluation, easing, the checkered stage, the camera, cell layout and sheet assembly. Shared by the console tool and the windowed viewer, so a frame an AI rendered and a frame a person watched are produced by the same lines. Names no format and opens no file for writing. |
| **`src/anim.c`** | **Headless Animation & Image Tool.** Console, no window: `sheet` writes a contact-sheet grid in either **keyframe mode** (one cell per authored pose) or **sample mode** (evenly spaced interpolated frames), `frame`/`frames` write one pose or a filmstrip, `poses` dumps the keyframes as text, and `convert`/`info`/`compare` cover the image pipeline, including the exit code that turns a PCX into a golden image. |
| **`src/anim_view.c`** | **Animation & Image Viewer.** The same core behind a window: play, scrub, turn the turntable, save the frame on screen. Given a `.pcx` or `.bmp` instead of a clip it becomes an image viewer, which is what makes a PCX — the engine's storage format, which Windows cannot open — inspectable by a person. |
| **`documents/LLM_ANIMATOR_GUIDE.md`** | **Authoring Reference.** The `K\|` line format, the 16-bone hierarchy with sign conventions and anatomical limits, collision-role defaults, and how to read a contact sheet. Written for an AI or human editing `anim_clip.txt` directly. |

---

## 2. Building & Running

Builds require no dependencies beyond the bundled `tcc/` folder. **This folder is git-ignored**, so on a fresh
clone drop a [TinyCC](https://bellard.org/tcc/) Windows build in as `tcc/` (the compiler binary must be
`tcc/tcc.exe`). Then run [`build.sh`](build.sh) from the repo root to compile every target into `bin/`:

```sh
./build.sh
```

Or invoke **TinyCC** directly:

```sh
mkdir -p bin
tcc/tcc.exe -O2 -Isrc src/char_editor.c  src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/char_editor.exe
tcc/tcc.exe -O2 -Isrc src/anim_editor.c  src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/anim_editor.exe
tcc/tcc.exe -O2 -Isrc examples/fighter_game.c src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/fighter_game.exe
tcc/tcc.exe -O2 -Isrc src/voxel_editor.c src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/voxel_editor.exe
tcc/tcc.exe -O2 -Isrc src/anim.c       src/pvr_engine.c src/mannequin.c -o bin/anim.exe
tcc/tcc.exe -O2 -Isrc src/anim_view.c  src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/anim_view.exe
tcc/tcc.exe -O2 -Isrc src/pyre_run.c    src/pvr_engine.c src/mannequin.c -o bin/pyre_run.exe

./bin/char_editor.exe
```

`char_editor`, `anim_editor`, `fighter_game`, and `voxel_editor` read and write `character.txt` / `anim_clip.txt` /
`level.txt` from the current working directory (or `PYRE_DATA`), so launch them from the repo root
unless you have configured that variable. `anim` is a headless console tool — it opens no window and
writes an image instead:

```sh
./bin/anim.exe sheet                            # every authored keyframe -> walk_sheet.pcx
./bin/anim.exe sheet -s -n 16                   # 16 interpolated frames of what actually plays
./bin/anim.exe frame --time 0.25                # the single pose the engine shows at t=0.25s
./bin/anim.exe frames -n 12 --out f_%d.pcx      # a filmstrip
./bin/anim.exe poses                            # the keyframes as text, no image at all
./bin/anim.exe sheet character.txt anim_clip.txt out.pcx
./bin/anim.exe --help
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

`anim_view` is the same renderer behind a window, for the cases where motion is the question rather than a
single frame:

```sh
./bin/anim_view.exe                             # play ./anim_clip.txt on ./character.txt
./bin/anim_view.exe hero.txt fight.txt          # any pair, named on the command line
./bin/anim_view.exe sky.pcx                     # display an image instead (PCX or BMP)

Space play/pause  `.` `,` step one frame  `>` `<` step one cell  K keyframes/time  - speed
A D turn  W S zoom  Up Down height  B save a sheet  P save this frame  Esc quit
```

Saving writes PCX, or BMP with Shift held. A frame saved here is byte-identical to what
`anim frame --time` writes for the same moment, because both call the same code — that is the reason the
viewer and the console tool are one program with two front ends.

---

## 3. Studio Controls (`bin/char_editor.exe`, `bin/anim_editor.exe`)

One window, one job: `char_editor.exe` sculpts the mesh, colours and rig, `anim_editor.exe` poses
keyframes and times them. Files come through the ordinary Windows Open and Save As dialogs under
**File**, or from the command line (`bin/char_editor.exe hero.txt`,
`bin/anim_editor.exe hero.txt walk.txt`). `anim_editor` wants a rig as well as a clip, because the
joint limits it poses against are read from it. `anim_editor` opens paused on a Neutral Standing
Pose (K1).

### Controls in both windows

| Key | Action |
| :--- | :--- |
| `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` | Open, Save, Save As |
| `Esc` | Close the window |
| `Left` / `Right` Arrows | Spin the turntable 360° around the character |
| `Up` / `Down` Arrows | Raise or lower the camera height |

### Keyframes and timing (`anim_editor.exe`)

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

### Mesh, colour and rig (`char_editor.exe`)

| Key | Action |
| :--- | :--- |
| `1` – `8` or `Tab` | Select part group: 1:Head, 2:Torso, 3:Pelvis, 4:Arms, 5:Hands, 6:Legs, 7:Feet, 8:Right-Hand Prop |
| `C` | Cycle color swatch on the selected part |
| `V` | Cycle 3D shape variant on the selected part (0 = Male, 1 = Female, 2 = Heavy; Weapon: None / Sword / Staff / War Hammer) |
| `W` / `S` | Zoom camera in and out |

---

## 4. Example Game (`bin/fighter_game.exe`)

`examples/fighter_game.c` is the engine's worked example and the starting point for the first game — the
reference consumer for the assets authored in the editor. On startup it tries to load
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

## 5. Voxel Block Builder (`bin/voxel_editor.exe`)

Builds the `32x16x32` arena that `fighter_game.exe` loads. Everything is placed on the block grid, and the
HUD always shows the live block and triangle counts.

| Key | Action |
| :--- | :--- |
| `W` `A` `S` `D` | Move the cursor along the ground |
| `Q` / `E` | Lower / raise the cursor (its height clamps to the grid) |
| `Left click` | Place a block at the cursor |
| `Right click` | Erase the block under the cursor |
| `1` – `9` | Pick the material (0 erases) |
| `F` / `Shift + F` | Fill / carve the marked box with the current material |
| `G` | Mark the cursor as a box corner — the selection then draws as a wireframe while you move |
| `H` | Toggle the fill between solid and hollow (shell only) |
| `Shift + G` | Clear the marked corner |
| `O` / `P` | Load / save `level.txt` |

Because the mesher merges coplanar neighbours, a filled region costs the same as one box: an 8x6x8 hollow
building is 192 blocks but 12 triangles, exactly what a single meshed box would emit. `voxel_fill_box` is in
`voxel_world.h`, so a headless tool can fill the same way without the GUI, and so can the wireframe
(`voxel_draw_box_outline`).

---

## 6. Build Scripts (`bin/pyre_run.exe`)

A level can be authored instead of painted. `pyre_run` is a console tool — no window, no GUI
libraries — that runs a small postfix language whose words call the same C functions the editor's
keys call, so a scripted arena and a hand-built one cannot drift apart.

```sh
./bin/pyre_run.exe town.txt                      # build it and report
./bin/pyre_run.exe town.txt --save level.txt     # ... and write the level the game loads
./bin/pyre_run.exe town.txt --bmp "view_%d.bmp"  # ... and write every frame it renders
./bin/pyre_run.exe town.txt --hash               # ... or read the frames and write nothing
./bin/pyre_run.exe -e "0 0 31 31 3 floor count"  # one line, for a quick question
./bin/pyre_run.exe --words                       # the whole vocabulary, with signatures
```

Arguments come first, then the word, so `x y z mat set` reads exactly like `voxel_set(x,y,z,mat)`.
Everything is integers: grid cells for words that address the block grid, millimetres and
milliradians for words that address world space. That keeps every literal in a file exactly
reproducible and lets a script and the engine never disagree about a number.

| Word | Stack | |
| :--- | :--- | :--- |
| `clear` | `( -- )` | empty world |
| `set` | `( x y z mat -- )` | one block |
| `fill-box` | `( ax ay az bx by bz mat hollow -- )` | corners in any order, clipped to the grid |
| `box` / `hollow-box` / `carve` | `( ax ay az bx by bz mat -- )` | solid / shell / remove |
| `floor` | `( x0 z0 x1 z1 mat -- )` | ground plane at `y = 0` |
| `stairs` | `( x y z dir rise mat -- )` | climbable steps; `dir` 0 `+x` 1 `-x` 2 `+z` 3 `-z` |
| `get` / `count` / `tris` | `( x y z -- mat )` `( -- cells)` `( -- tris)` | queries |
| `camera` | `( x_mm y_mm z_mm yaw_mrad pitch_mrad -- )` | pitch positive = looking down |
| `render` | `( -- )` | produce one frame for the host to consume |
| `show` | `( n -- )` | print a value |
| `assert-eq` / `assert-le` | `( a b -- )` `( n limit -- )` | checks; failure means exit code 1 |

The assertions are the point: a script that only describes is documentation, and a script that
asserts is a test. `town.txt` in the repo root builds a walled courtyard and finishes with
`tris 2000 assert-le`, so `sh build.sh && ./bin/pyre_run.exe town.txt` is a check that a
renderer-visible budget regression cannot slip through.

Out-of-range coordinates and out-of-palette materials are errors, not silent no-ops the way they
are in the editor — a build that drops one wall because of a typo and looks fine is the worst
failure a scripted level can have.

### Scripts produce data, programs produce files

A script never names a file format. `render` produces a pixel array and hands it to a frame sink
that the *host* registered; `pyre_run` attaches a BMP writer to that sink for `--bmp`, and a
checksum reader for `--hash`. The same script therefore works under a host that writes PNGs, blits
to a window, or compares frames against a golden image, without a single line of it changing — and
it stays usable in a build that wants no images at all.

That is the general rule for anything that runs this language: words push values into the engine's
own arrays and never touch disk or an encoder, because a format mentioned in a word table is a
format baked into every script written afterwards. `--hash` exists to prove it — it reads the exact
frames `--bmp` writes and reports a fingerprint instead, so two different programs running one
script can be checked against each other without decoding a file.

---

## 7. Stored Images: PCX on Disk, BMP at the Border

Engine art is stored as **PCX** — 8-bit indexed pixels with a palette and a run-length encoding.
It is a deliberately small format: a decoder is a `while` loop and an encoder fits on one screen,
which matters when the project has no dependencies, and it is **lossless on everything this engine
draws**, because flat-shaded scenes, sky gradients and HUD panels are under 256 colours by
construction. A rendered frame of the sample town is 2,764,854 bytes as a BMP and **33,514 bytes**
as a PCX, and decodes back to the identical pixels.

BMP is supported in the other direction only: it is what a paint program can write, so art gets
authored as BMP and converted. `src/pvr_image.h` is header-only, and everything downstream — the
background and overlay layers, the 3D pass, a script's pixel array — sees one decoded thing:
`w`, `h`, and a `w*h` array of `0x00RRGGBB`.

```sh
./bin/anim.exe convert art.bmp sky.pcx      # author a PCX from a paint program's output
./bin/anim.exe convert sky.pcx preview.bmp  # get it back out to look at in any viewer
./bin/anim.exe info sky.pcx                 # dimensions, indexed or truecolour, colour count
./bin/anim.exe compare a.pcx b.pcx          # exit 1 unless the two decode identically
```

`compare` is the reason this is more than a converter. PCX output is deterministic — the palette
is built in first-seen pixel order, so the same pixels always produce the same bytes — which means
a rendered frame can be committed as a **golden image** and checked in CI:

```sh
./bin/pyre_run.exe town.txt --bmp gold/frame_%d.pcx    # once, then committed
./bin/pyre_run.exe town.txt --bmp out/frame_%d.pcx     # every change afterwards
./bin/anim.exe compare gold/frame_0.pcx out/frame_0.pcx
```

A source with more than 256 colours — a photograph, a render with real lighting — cannot be stored
exactly, so it is reduced to a 6x6x6 colour cube, whose worst per-channel error is 25. The tool
says so when it happens, and `--info` reports the colour count so the answer is never guesswork.

To put an image on screen, load it and blit into whichever layer it belongs to:

```c
#include "pvr_image.h"

PvrImage sky, hud;
pvr_image_load("assets/sky.pcx", &sky);      /* or .bmp, the extension picks the codec */
pvr_stretch(pvr_get_background(), &sky, 0, 0, PVR_WIDTH, PVR_HEIGHT, -1);

pvr_image_load("assets/panel.pcx", &hud);
pvr_blit(pvr_get_overlay(), &hud, 16, 16, 0x000000);   /* last argument = colour key */
```

PCX has no alpha channel, so transparency in a UI sprite is a **colour key**: pass the value to
skip and those pixels leave the destination alone. Index 0 is the convention, since a PCX editor
puts the unused entries there. Anything not the key is written opaque, so this composites over the
3D pass with no blending at all, which is what a HUD wants.

**Verified** — every claim above is checked without opening a window (`scratch/probe_img.c`):
lossless round trips including odd widths that need `bpl` padding and runs of values above `0xC0`;
the exact RLE byte count for a row of 320 identical pixels, which proves the 63-per-run cap; a
hand-written PCX decoded to the palette entries it declares; truncated and `0xC0`-containing files
rejected instead of hanging; 8-bit and 32-bit and top-down BMPs decoded from hand-built files;
`BMP -> PCX -> BMP` byte-identical; and the two blits clipping, keying and stretching correctly
against the framebuffer's stride. Both PCX directions were additionally cross-checked against an
independent implementation (Pillow): our files decode to identical pixels under its reader, and a
file it writes decodes identically under ours.

---

## 8. Plain-Text Asset Formats (`|`-Delimited)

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

`anim_editor` edits in either an **8-slot** or **16-slot** track (`R` toggles). Storage is always 16, so a 16-key
clip loads whole in 16-slot mode; loading it in 8-slot mode keeps the first 8 and says so. `fighter_game` and
`anim` always read the full 16.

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

