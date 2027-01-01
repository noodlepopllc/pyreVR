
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
├── character.char     Editor-generated asset files (git-ignored)
├── anim_clip.anim
└── level.world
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
| **`src/asset_io.h`** | **Plain-Text Asset Serializer.** Saves and loads `character.char` and `anim_clip.anim` using human-readable `|`-delimited lines. |
| **`src/voxel_world.h`** | **Voxel Arena & Terrain.** `32×16×32` block grid with a 9-material palette, face-culled mesh emission, per-block collision lookups, and `level.world` save/load. |
| **`src/prop_mesh.h`** | **Grouped Mesh Objects.** A prop is a *template* — vertices, per-vertex colours and the triangles they make, in the prop's own millimetres around its own origin — plus a list of *places*, each one a position and a yaw and nothing else. A table is five boxes in one template, so it is one object with one transform: moving it moves all five because there is no second transform to keep in step. Header-only and deliberately **beside** the voxel grid rather than in it (a 76 cm table is 78 thousand cells otherwise, and a chair turned 30° is not a staircase of cells); triangles go to the rasteriser the way a voxel face does, so the depth buffer decides what is in front. Colour is either one of the level's eight materials — a prop's timber *is* the level's timber — or an explicit `$RRGGBB`. Visual only: nothing here writes a cell, so you can walk through a table. |
| **`src/char_editor.c`** | **Mesh, colour and rig editor.** Turntable, per-part colour/variant/scale, 3D hitbox gizmos. |
| **`src/anim_editor.c`** | **Keyframe and timing editor.** Visual timeline + acceleration curve editor with switchable 8- or 16-slot tracks (`R`), posing clamped by the opened rig's joint limits. |
| **`src/studio_host.h`** | The plumbing both editors share: window, double-buffered GDI DIB (`BitBlt`), menu and file dialogs, frame pacer at `PVR_TARGET_FPS` (30 by default, set in `pvr_engine.h`), camera, stage, pedestal, gizmos, text. |
| **`src/pick_file.h`** | The standard Windows Open / Save As dialog. |
| **`examples/fighter/`** | **The first game — a best-of-3 fighting game.** Lives in `examples/` because it is built *on* the engine rather than being part of it; its files include the engine headers by bare name and rely on the build's `-Isrc`. A folder of small files instead of one big one: `fighter_main.c` (window + title/round/match state machine), `fighter_sim.c` (one body: clips, poses, gravity), `fighter_combat.c` (pushbox, hitboxes, round end), `fighter_ai.c` (the CPU brain), `fighter_stage.c` (fallback arena), `fighter_render.c` (health bars, round pips, banners, timer), sharing `fighter.h`, plus `fighter_sfx.c` (plays the game's sounds from `assets/sfx/NN.wav`, rendered from `fighter_sfx.pyre` — see [chip sound](#9-chip-sound-binsfxexe)). Loads `character.char` / `anim_clip.anim` / `level.world` (falling back to the built-in mesh, a 3-key jab clip, and a default courtyard), and layers rounds, a 60 s countdown, hit-stop, knockback, block states, voxel gravity, ledge step-up, and a sparring AI on top of the engine. |
| **`src/voxel_editor.c`** | **Win32 Voxel Block Builder.** Place and erase blocks in a live 3D viewport, scale the preview dummy, load arena presets, and save/load `level.world` for use by `fighter_game.exe`. |
| **`src/pyre_vm.h`** | **Scripting Core.** Tokenizer, integer data stack, arity-checked word dispatch. Knows nothing about voxels or meshes: words reach their state through an opaque `ctx` (and second, third and fourth slots, `ctx2`/`ctx3`/`ctx4`, so a host can run its tables side by side), so a new domain is a new word table, never an edit here. Quoted tokens are string literals: the text lives in the core's table and a negative handle goes on the stack, so the stack stays integer-only even where paths do. Words have two tenses: what a word does *now*, and what it *means* when an `at` block schedules it — `py_reg2` registers both, `py_cue` gives a word already registered by another table its scheduled tense, so `camera` stays one word with one meaning in either tense. Inside a block a word with no scheduled meaning is an error rather than a fall-through: a script that looks scheduled but is not is worse than one that says it cannot be. Its own words — `CONSTANT`, `show`, the asserts — are registered by `py_init` into every host, because self-testing belongs to the language and not to any domain; `at`'s counterpart `end` needs no word, since the dispatcher is what knows a block has closed. |
| **`src/pyre_run.c`** | **Console Script Runner.** Runs a build, music or scene script with no window, decides what the frames, scores and cues it produces become — a level file, images, one wav, a folder of wavs, a cue sheet played on a fixed clock — and exits nonzero when an `assert-` fails. For a script of `at` blocks it owns the clock: one fixed step per frame, cues performed as the step reaches them, one second of tail past the last, and the sound card open only when nothing is asking for frames (`--quiet` declines it outright). The headless front door for the same operations the GUI editors perform. |
| **`src/pyre_view.c`** | **Script Previewer.** The same language with a window: it loads any `.pyre` and plays it — frames blitted to the screen through the frame sink the console fills with a BMP writer, cues performed on a wall clock instead of the runner's fixed steps, the score's stings played from the bank the audio words rendered. Which kind of script it is does not matter: a build gets its rendered frames, a tune gets an audition laid end to end with the same seam `--wav` uses, a scene gets its cue sheet. `Space` replays, `Esc` quits, `M` mutes, `File>Open` loads another. It exists to make the portability claim a thing you can run: a script says what happens, the host decides what it costs to watch. |
| **`src/pyre_play.h`** | **What a score becomes, for a host that plays it.** Renders each score of a score list to a bank of wav files and sounds them one at a time through `PlaySound`, which it resolves out of `winmm.dll` at runtime — the `comdlg32` rule `pick_file.h` documents, applied to a sound card that may not exist. `pyre_run` and `pyre_view` call the same two functions, so a `sfx` cue cannot mean one thing in a console and another in a window. |
| **`src/pyre_docs.h`** | **The document tables a host registers.** The `PyreFileKind` entries behind `load`/`save`/`new` — `.world`, `.char`, `.anim` — bound to whichever character, clip and level the host happens to be editing. Shared for the same reason as the header above: `"x.world" load` has to mean the same bytes in either program. |
| **`src/pyre_words_world.h`** | **World Word Table.** The voxel/box/stairs/prop/camera words, each a thin wrapper over the same C functions the editor keys call, plus the two words that *author* a prop (`group`, `add-box`) and the two that name and place one (`prop`, `place`). Registers itself into a `PyreVm` through `ctx`, which is the seam every future domain (meshes, bones, animation) will use. |
| **`src/pyre_words_file.h`** | **Document Word Table.** `load`/`save`/`new` — the words that read and write whole files, dispatched on the path's extension through a `PyreFileKind` map the *host* registered (`.world`/`.char`/`.anim` for `pyre_run`). The one table that touches disk, and still the one that names no format: it knows suffixes and function pointers, never file layouts. |
| **`src/pyre_words_audio.h`** | **Audio Word Table.** The `note`/`slide`/`adsr`/`gain` words that build chip-synth scores — plural, since a `score-next` opens the next one and one file can be a game's whole sound bank — each word a validating wrapper over `pvr_audio.h`'s `ChipNote`. Same rule as the world table: words append to the host's memory and never render or write — the host's `--wav` calls the synth, or its game feeds the notes to the mixer. |
| **`src/pyre_words_scene.h`** | **Timeline Word Table.** `at` blocks that *record* statements instead of running them: a cue sheet the host performs on its own clock, so a script of them decides nothing — no branches, no loops, no variables, no reading of time, and an `at` that rewinds is refused. Cues load a `.world`, place a `.char`, move and turn it, play or run a `.anim`, fire a score, and stretch an image onto the layer behind or in front of the 3D — every one applied through the engine's own functions when the clock arrives, the same calls the editors' keys make. Entity ids are the order of `char` cues, sound cues are score indices, so both name something the rest of the system already names. Rig, clip and level files are read at interpretation, so playback cannot discover it cannot act; images are the exception, read as their cue fires. |
| **`src/pvr_play.h`** | **Realtime Playback.** A software mixer — pre-rendered clips summed through the synth's own soft knee into a ring of `waveOut` buffers — for a host that needs several sounds at once, e.g. background music under the game's effects. Tested headless (`pvr_play_mix` is pure); no app uses it yet. `winmm.dll` is loaded at runtime because tcc ships no `winmm.def` — the same `comdlg32` rule `pick_file.h` documents. The fighter itself needs only `PlaySound`; see [chip sound](#9-chip-sound-binsfxexe). |
| **`src/pvr_image.h`** | **Stored Images.** Header-only PCX and BMP codecs, so a frame or an authored sprite can live on disk and come back byte-identically. PCX is the storage format (8-bit indexed, RLE, no dependencies); BMP exists only to talk to paint programs. Also `pvr_blit`/`pvr_stretch`, which put images into the background and overlay layers. |
| **`src/pvr_audio.h`** | **Sound Engine.** Header-only chip synth: four voices, each one signal generator — sine, square, sawtooth, triangle, or the SID 6581 15-bit noise register — through its own linear ADSR envelope, mixed into a soft-clip shaper. Oscillators use 32-bit phase accumulators like the real chips; a noise voice's frequency is its clock rate. Renders offline through a small score format; a WAV writer closes the file. The audio sibling of `pvr_image.h`. |
| **`src/anim_studio.h`** | **Animation Core.** Everything that turns a `character.char` and an `anim_clip.anim` into pixels — pose evaluation, easing, the checkered stage, the camera, cell layout and sheet assembly. Shared by the console tool and the windowed viewer, so a frame an AI rendered and a frame a person watched are produced by the same lines. Names no format and opens no file for writing. |
| **`src/anim.c`** | **Headless Animation & Image Tool.** Console, no window: `sheet` writes a contact-sheet grid in either **keyframe mode** (one cell per authored pose) or **sample mode** (evenly spaced interpolated frames), `frame`/`frames` write one pose or a filmstrip, `poses` dumps the keyframes as text, and `convert`/`info`/`compare` cover the image pipeline, including the exit code that turns a PCX into a golden image. |
| **`src/anim_view.c`** | **Animation & Image Viewer.** The same core behind a window: play, scrub, turn the turntable, save the frame on screen. Given a `.pcx` or `.bmp` instead of a clip it becomes an image viewer, which is what makes a PCX — the engine's storage format, which Windows cannot open — inspectable by a person. |
| **`documents/LLM_ANIMATOR_GUIDE.md`** | **Authoring Reference.** The `K\|` line format, the 16-bone hierarchy with sign conventions and anatomical limits, collision-role defaults, and how to read a contact sheet. Written for an AI or human editing `anim_clip.anim` directly. |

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
tcc/tcc.exe -O2 -Isrc examples/fighter/fighter_main.c examples/fighter/fighter_sim.c examples/fighter/fighter_combat.c examples/fighter/fighter_ai.c examples/fighter/fighter_stage.c examples/fighter/fighter_render.c src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/fighter_game.exe
tcc/tcc.exe -O2 -Isrc src/voxel_editor.c src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/voxel_editor.exe
tcc/tcc.exe -O2 -Isrc src/anim.c       src/pvr_engine.c src/mannequin.c -o bin/anim.exe
tcc/tcc.exe -O2 -Isrc src/anim_view.c  src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/anim_view.exe
tcc/tcc.exe -O2 -Isrc src/pyre_run.c    src/pvr_engine.c src/mannequin.c -o bin/pyre_run.exe
tcc/tcc.exe -O2 -Isrc src/pyre_view.c   src/pvr_engine.c src/mannequin.c -luser32 -lgdi32 -o bin/pyre_view.exe
tcc/tcc.exe -O2 -Isrc src/sfx.c -o bin/sfx.exe

./bin/char_editor.exe
```

`char_editor`, `anim_editor`, `fighter_game`, and `voxel_editor` read and write `character.char` / `anim_clip.anim` /
`level.world` from the current working directory (or `PYRE_DATA`), so launch them from the repo root
unless you have configured that variable. `anim` is a headless console tool — it opens no window and
writes an image instead:

```sh
./bin/anim.exe sheet                            # every authored keyframe -> walk_sheet.pcx
./bin/anim.exe sheet -s -n 16                   # 16 interpolated frames of what actually plays
./bin/anim.exe frame --time 0.25                # the single pose the engine shows at t=0.25s
./bin/anim.exe frames -n 12 --out f_%d.pcx      # a filmstrip
./bin/anim.exe poses                            # the keyframes as text, no image at all
./bin/anim.exe sheet character.char anim_clip.anim out.pcx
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
./bin/anim_view.exe                             # play ./anim_clip.anim on ./character.char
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

The game lives in `examples/fighter/` as several small files — one per job — sharing `fighter.h`, instead of
one large source. It is the reference consumer for the assets authored in the editor. On startup it tries to
load `character.char`, `anim_clip.anim`, and `level.world` from the working directory; if any is missing it silently
falls back to the procedural `humanoid_data.h` mesh, a built-in 3-key jab clip, and a default courtyard arena.

The match structure is a best of three. `fighter_main.c` walks
`TITLE → ROUND_INTRO → FIGHT → ROUND_END → (next round | MATCH_OVER)`: every round starts with a "ROUND n / FIGHT!"
card, runs on a 60-second countdown, and ends on K.O. (HP ≤ 0), ring-out (more than 1.5 m below the arena floor),
or time up (the fighter with more HP takes the round; equal HP is a draw, which replays the same round). The
health bars carry round-win pips, and the first fighter to take two rounds gets the match screen, from which
`J` returns to the title.

| Key | Action |
| :--- | :--- |
| `J` | On the title screen: start the match. On the match-over screen: return to the title |
| `A` / `D` | Step left / right (neutral state only, and never during hit-stop) |
| `W` | Jump — only while grounded; gravity and voxel support are resolved per frame |
| `J` | Play the active `anim_clip.anim` attack clip |
| `L` | Hold Guard — blocks cleanly, but a `LOCK` frame cannot be cancelled into guard |

Combat model: capsule `HITBOX` vs. `HURTBOX` contact applies **−12 HP** on a clean hit or pure knockback when
guarded, freezes both fighters for 3 frames of hit-stop, and pushes them apart. A shared pushbox keeps fighters
from overlapping and the camera auto-frames the midpoint between them. Fighters collide with voxel walls, step up
single-block ledges, and are pulled down by gravity. The CPU fighter runs a simple sparring AI that closes
distance, guards against incoming clips, and answers with its own attack.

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
| `O` / `P` | Load / save `level.world` |

Because the mesher merges coplanar neighbours, a filled region costs the same as one box: an 8x6x8 hollow
building is 192 blocks but 12 triangles, exactly what a single meshed box would emit. `voxel_fill_box` is in
`voxel_world.h`, so a headless tool can fill the same way without the GUI, and so can the wireframe
(`voxel_draw_box_outline`).

---

## 6. Build Scripts (`bin/pyre_run.exe`)

A level can be authored instead of painted, and a tune composed instead of coded. `pyre_run` is a
console tool — no window, no GUI libraries — that runs a small postfix language whose words call
the same C functions the editor's keys call, so a scripted arena and a hand-built one cannot drift
apart. The audio word table registers into the same machine: one language, two domains, and the
scripts never meet.

```sh
./bin/pyre_run.exe town.txt                      # build it and report
./bin/pyre_run.exe town.txt --save level.world     # ... and write the level the game loads
./bin/pyre_run.exe town.txt --bmp "view_%d.bmp"  # ... and write every frame it renders
./bin/pyre_run.exe town.txt --hash               # ... or read the frames and write nothing
./bin/pyre_run.exe jingle.pyre --wav jingle.wav  # render the score a music script builds
./bin/pyre_run.exe fighter_sfx.pyre --wav bank.wav # audition a whole sound bank, one sting per gap
./bin/pyre_run.exe fighter_sfx.pyre --wav-dir assets/sfx  # ... and as the game's sound files
./bin/pyre_run.exe formats.pyre          # load/save/new on all three document formats, as asserts
./bin/pyre_run.exe props.pyre            # author furniture and place it in a yard, then assert it
./bin/pyre_run.exe scene.pyre            # play a scene: cues recorded by at-blocks, on a fixed clock
./bin/pyre_run.exe showcase.pyre         # every subsystem, in one six-second show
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
| `drop` | `( n -- )` | discard a value the script is not asking for — the id a template got named by |
| `assert-eq` / `assert-le` | `( a b -- )` `( n limit -- )` | checks; failure means exit code 1 |

The assertions are the point: a script that only describes is documentation, and a script that
asserts is a test. `town.txt` in the repo root builds a walled courtyard and finishes with
`tris 2000 assert-le`, so `sh build.sh && ./bin/pyre_run.exe town.txt` is a check that a
renderer-visible budget regression cannot slip through.

Out-of-range coordinates and out-of-palette materials are errors, not silent no-ops the way they
are in the editor — a build that drops one wall because of a typo and looks fine is the worst
failure a scripted level can have.

### Props: grouped mesh objects

A table is not one box. It is a top and four legs, and what makes it *one thing* rather than five
things is that all five pass through a single transform — so moving the table moves its legs, and
there is nothing to keep in step because there is nothing that could get out of step. That is what
the language offers: `group` opens a template, `add-box` appends a box to it in the template's own
millimetres, `prop "name"` closes it and hands back an id, and a `"name"` with no group open looks
one up — which is how a single template ends up being forty chairs.

```pyre
group
    40   0   40 100 720 100 4 add-box     # four legs, standing on the template's own origin
    660  0   40 720 720 100 4 add-box
    40   0  660 100 720 720 4 add-box
    660  0  660 720 720 720 4 add-box
    0  720   0  760 760  760 4 add-box    # the top: 76 cm up, 4 cm thick, the level's timber
"table" prop drop                         # commit the group; the id is not wanted
"table" prop CONSTANT TABLE               # a name with no group open looks the template up
0 1000 12000 0 TABLE place                # and here it stands, on the yard's surface
```

| Word | Stack | |
| :--- | :--- | :--- |
| `group` | `( -- )` | open a template — the same act `clear` is for a level, so a second `group` before the first is finished is a script that forgot what it was building |
| `add-box` | `( ax ay az bx by bz colour -- )` | append a box, in the template's own millimetres; a zero-thickness extent is a plane, which is how a leaf or a poster is drawn |
| `add-tri` | `( ax ay az bx by bz cx cy cz colour -- )` | one triangle, for the part of a prop that is not a box |
| `prop` | `( name -- id )` | with a group open, name it; without one, look it up |
| `place` | `( x_mm y_mm z_mm yaw_mrad id -- )` | put one down — position and yaw, and nothing else. The scene table gives the same word a scheduled tense, so a prop can arrive on a cue sheet too |
| `props` / `placed` | `( -- count )` | templates defined, places given |
| `prop-tri-count` / `prop-tris` | `( -- tris)` | as authored, and as the rasteriser counted for the frame just rendered |
| `clear-level` | `( -- )` | empty the *cells*, keeping the props: `new "x.world"` creates an empty level, not an empty run |

A colour is either one of the level's eight materials — so a prop's timber *is* the level's timber
and a palette change recolours the furniture with it — or an explicit `$RRGGBB` for the green a
level's eight do not include. `0` is air and an error: a prop drawn in nothing is a prop that
disappears when the palette is edited.

The units are millimetres and milliradians, the same namespace `camera` uses and the same the
scene's `move` and `turn` use, so a place and a camera can point at each other and one number means
one distance everywhere. That is also why furniture stands *on* a floor rather than in it: the yard
above is a solid metre of cobble, so its surface is at `y = 1000`, and a place at `y = 0` is a table
buried in the ground.

### Grid coordinates and clock headings

Placing things is easier said in cells than in millimetres, and a heading is easier said as a clock
hour than as a milliradian. These words are not a second coordinate system: each one converts to the
millimetre word it stands for and makes the identical engine call, so a scene authored on the grid
and the same scene authored in millimetres render byte-for-byte the same frame — the fingerprint of a
`place-cell` timeline and its `place` twin come out equal, cue for cue. The conversion is all there
is to them; traditional coordinates are untouched.

- **A cell is a metre.** One step of the block grid is `1000` mm, so `place-cell`, `camera-cell` and
  `move-cell` take grid cells exactly where `place`, `camera` and `move` take millimetres, and simply
  multiply by `1000` before the call. The cell grid is the ground; the camera floats in the same
  space in cells now too.
- **`o'clock` is a heading.** `12` is straight ahead (`0°`, down `+z`), and every hour turns another
  `30°` to the right — `3` faces `+x`, `6` is behind, `9` faces `-x`. It leaves a yaw in milliradians
  for any word that takes one: `... 3 o'clock Q place` sets Q facing right. The engine's yaw already
  grows the same way a clock hand does, so an hour is `hour × 30000` mrad with nothing to look up.
- **`look-at` aims the camera.** Give it an eye in millimetres and a target in cells; it works out
  the yaw and pitch, so a camera that frames a doorway is `look-at`, not a yaw you measured by hand.
  A target straight under the eye looks straight down, guarded so it never divides by zero.

| Word | Stack | |
| :--- | :--- | :--- |
| `place-cell` | `( cx cy cz yaw_mrad id -- )` | `place`, with the position in cells. Yaw stays in milliradians (or comes from `o'clock`) |
| `camera-cell` | `( cx cy cz yaw_mrad pitch_mrad -- )` | `camera`, with the position in cells |
| `move-cell` | `( id cx cy cz -- )` | `move`, with the position in cells (scheduled tense, like `move`) |
| `look-at` | `( x_mm y_mm z_mm cx cy cz -- )` | aim from an eye in millimetres at a target in cells |
| `o'clock` | `( hour -- yaw_mrad )` | a clock hour as a yaw: `12` = 0°, `3` = 90°, each hour `30°` |

Each of these has both tenses, so it reads the same in a build script and inside an `at` block.
Everything is still whole integers — `place-cell 2 5 3 ...` lands on a cell corner, and half a cell is
written in millimetres (`place 2500 ...`), because the stack carries integers and `2.5` is not a
number pyre has.

Props live beside the voxel grid, not in it. A table would otherwise be 78 thousand cells of timber
to store and mesh for five planks, and a chair turned thirty degrees is not a staircase of cells.
The triangles go to the rasteriser the way a voxel face does, so a prop behind a wall is hidden by
it and a prop in front draws over it, with no ordering bookkeeping in the script or the renderer,
and the mesher's face-culling — the thing that makes a solid voxel region cost one box — has no
bearing on them either way. They travel inside the `.world` file, in `P|`/`PV|`/`PT|` records per
template and one `PI|` record per place, so a level with a table in it is still one file; a file
with no `P|` lines loads exactly as it did before props existed.

They are **visual** in this version: nothing here writes a cell, so you can walk through a table.
Making one solid means either baking its boxes into the grid — geometry in two places, free to
disagree — or giving the physics an orientated box it does not have yet. `props.pyre` in the repo
root authors a table, a chair and a plant in a pot, places five of them in a walled yard, and
finishes with the asserts that make the whole thing a test: `props 3 assert-eq`,
`placed 5 assert-eq`, `count 720 assert-eq` — the grid's cell count, unmoved by any of it.

### Sound effects and music

The audio words build a score for the [chip synth](#9-chip-sound-binsfxexe) a line at a time. The
units follow the same scaled-integer rule: milliseconds for every time, hertz for every pitch, and
milli-units (0..1000) for gains and the sustain level. `adsr` and `gain` set the sound that the
FOLLOWING notes capture, so a script reads like an arrangement — pick the instrument, write its
notes — and the five generator names (`sine`, `square`, `sawtooth`, `triangle`, `noise`) are bound
by the table itself, which is why `--words` doubles as the reference.

| Word | Stack | |
| :--- | :--- | :--- |
| `note` | `( t_ms dur_ms voice hz wave -- )` | one note on one of the four voices |
| `slide` | `( t_ms dur_ms voice hz hz_to wave -- )` | a note whose pitch sweeps across it — lasers, jumps, explosions |
| `adsr` | `( a_ms d_ms s_milli r_ms -- )` | the envelope following notes capture |
| `gain` | `( milli -- )` | the volume following notes capture |
| `midi-hz` | `( midi -- hz )` | equal temperament at the C boundary, so a tune can be written in notes |
| `notes` / `score-ms` | `( -- count )` `( -- end_ms )` | what the score is, for `assert-eq` to make the script a test |
| `score-clear` | `( -- )` | forget the score |
| `scores` / `score-next` | `( -- count )` `( -- )` | close this score and open the next — one file, many pieces; the order is the host's enum, and `scores N assert-eq` keeps them honest |

`jingle.pyre` in the repo root is the worked example: the coin/jump/laser/explosion set and a
four-voice C-G-Am-F tune, 47 notes, closing with `notes 47 assert-eq` so the count itself is
checked. It renders with `./bin/pyre_run.exe jingle.pyre --wav jingle.wav`.

`fighter_sfx.pyre` is the multi-score kind: the game's whole sound bank — thirteen one-second
stings, one per event, in the order of `examples/fighter/fighter_sfx.h`'s enum — closing with
`scores 13 assert-eq`. Every sting starts at `t = 0`, because a score is now something the game
places in time rather than a timeline it follows. Run it with no flags for the checks, with
`--wav bank.wav` for an audition reel, or with `--wav-dir assets/sfx` to write `NN.wav` per
sting — which is what the fighter actually plays.

### Documents: `load`, `save`, `new`

A quoted path is a value — `"level.world"` is a string the stack can hold, `show` can print, and
hand to a word. Three words take one, and the path's **extension is the format**: `.world` levels,
`.char` rigs, `.anim` clips.

| Word | Stack | | 
| :--- | :--- | :--- |
| `load` | `( path -- )` | read the file into the state the build words edit — the same loaders the editors use |
| `save` | `( path -- )` | write the current state out, byte-for-byte what the editors' Save writes |
| `new` | `( path -- )` | create the host's default document of that kind *and* write it — an empty level, the stock fighter, an empty clip |

The words name no format; they name a path, and the *host* registered the extension-to-handler
map. `bin/pyre_run.exe` registers all three kinds over exactly the state `floor`/`set`/`note`
edit, so a level loaded from a file and a level built word by word are the same level. An unknown
extension fails loudly, listing what the host can read — the one error in the language that
includes the answer.

```bash
./bin/pyre_run.exe -e '"level.world" new  4 4 2 1 set  "level.world" save'
./bin/pyre_run.exe formats.pyre   # all three formats, every claim asserted, exit 0 = true
```

### Scenes: `at` blocks on the host's clock

A script cannot make decisions — there are no branches, no loops, no variables, and no way to read
the clock. So the clock belongs to the **host**, and a script that wants to happen *in time* says
so in the one form available to it: an `at` block, which **records** its statements instead of
running them.

```python
0 at
    "arena.world" world                       # the arena, with frame one
    "character.char" char                     # a body, placed as the cue fires
    0 -3000 0 4000 move                       # ... at the field's edge
    0 900 turn                                # facing down the +x axis
    0 "sky.pcx" 0 0 1280 720 -1 image         # a sky, behind the 3D
    0 sfx                                     # the sting, on the same frame
end

1500 at  0 "anim_clip.anim" play  end         # the repo's own clip, looping
3500 at  0 12000 2000 12000 move  0 0 turn  end
5000 at  0 1250 turn  1 "title.pcx" 400 560 480 120 0 image  1 sfx  end
```

The host steps a fixed clock — one step per rendered frame, never wall time — and performs each
cue whose time has arrived by calling the same engine functions the editors' keys call. `scene.pyre`
in the repo root is the worked show above; `--bmp`/`--hash` write or fingerprint its 182 frames, and
a run with neither opens the sound card and plays the cues as they come.

| Word | Stack | |
| :--- | :--- | :--- |
| `at` | `( t_ms -- )` | open a block: what follows is scheduled, until `end` |
| `world` | `( path -- )` | load `.world` into the level the build words edit |
| `char` | `( path -- id )` | place a `.char` rig; the id is its number in cue order |
| `move` | `( id x_mm y_mm z_mm -- )` | put a body somewhere on the stage |
| `turn` | `( id yaw_mrad -- )` | point it somewhere |
| `play` | `( id clip_path -- )` | run a `.anim` on a body, looping |
| `clip` | `( id clip_path -- )` | run a `.anim` once and hold its last pose |
| `sfx` | `( score -- )` | fire one score of this run's bank |
| `image` | `( layer path x y w h colorkey -- )` | stretch an image onto layer 0 (behind the 3D) or 1 (in front) |
| `camera` | `( x_mm y_mm z_mm yaw_mrad pitch_mrad -- )` | the world table's word, here in its scheduled tense |
| `place` | `( x_mm y_mm z_mm yaw_mrad id -- )` | the world table's word again: a prop that walks in is one cue, not a script that redraws |
| `scenes` / `cues` | `( -- count )` | what the script has recorded, for an assert to pin |

Three rules keep the declarative part honest, and each is an error with a line number rather than
a behaviour: an `at` whose time is already past (`the scene is already at or past this time` — a
scene is *written* in time order), an `at` inside an `at`, and any word inside a block that has no
scheduled meaning. The last one matters most: running `render` early because it appeared inside a
block would give a script the *look* of timing without the fact of it, so setup that genuinely
belongs at the start is written above the first block, where it plainly runs at the start. `char`
is both tenses at once — a build step when written above the blocks, a cue when written inside one —
which is why it is registered `py_reg2` with the two meanings side by side, and why `camera` needed
no new word at all, only its scheduled tense attached to the one the world table registered. The
scheduled `char` is the one worth naming, because it is the whole difference between a rig and a
body: loading one builds its bones into memory the renderer walks past, and the cue is what turns it
on at its time — which is why the count below includes a `char` among the statements.

A scene is therefore a test like any other script. `scene.pyre` ends with `scenes 1 assert-eq` and
`cues 11 assert-eq` — eleven recorded statements, counted, one of them a body being set down on the
stage — and because the clock is fixed rather than measured, `--hash` returns the same fingerprint
every run: the show is reproducible in the exact sense that a build script is.

`showcase.pyre` in the repo root is the same machinery asked to need everything at once: two bodies,
one of them climbing a three-column stair, since that is the one shape a voxel rig can be and a box
never will be; six props, two of them built from triangles; five scores fired by the cue sheet that
moves the bodies; three camera cuts; and a level on disk before frame one. It earned its place the
way a test earns it: `scene.pyre` passed with a `char` cue that loaded a rig and never placed a
body, and every assert in it was true. An assert can see a cell, a triangle or a note; there is
nothing a script can say that sees the figure missing from the frame.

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

The file words are the rule's one amendment, and they keep its letter: they name no format either.
What they name is a path, the extension carries the format, and the extension-to-handler map is
something the host registered — a table that dispatches on suffixes through function pointers and
has never heard of pipe-delimited voxels or `K|` keyframe lines, exactly like the tables that never
touch disk. What changed is the promise scripts make: `"walk.anim" load` means the same document
in every host that registered `.anim`, which is a stronger claim than a stack value's, and worth
the exception.

### The host that blits: the previewer (`bin/pyre_view.exe`)

The sentence above about a host that "blits to a window" is `bin/pyre_view.exe`: the same language,
the same four word tables, the same `py_run_file`, and a window. `render` hands its pixel array to a
sink that copies it into the back buffer, and the frame reaches the screen in one `BitBlt`.

```sh
./bin/pyre_view.exe                    # play scene.pyre
./bin/pyre_view.exe showcase.pyre      # play that show instead, with its five stings
./bin/pyre_view.exe jingle.pyre        # a tune with no frames in it gets an audition
./bin/pyre_view.exe props.pyre         # a build, and the frame it rendered
./bin/pyre_view.exe --quiet show.pyre  # no sound card, for a machine with none
```

Two clocks, deliberately. `pyre_run` steps a scene a fixed 33 ms per frame, because the frames it
writes must not depend on how busy the machine is — that is what makes a fingerprint a fingerprint,
and it is the right choice for a test. It is the wrong one for a person: 191 fixed steps finish in
3.4 seconds here, so a six-second show arrives in three and every sting lands before the picture it
belongs to. The previewer advances by elapsed real time and draws whichever frame the moment happens
to be. What fires, when, and what each cue does is identical in both hosts; the only thing a slow
machine can change in this one is how many of the frames in between reach the screen. Verified by
photographing the window at 2 700 ms and 5 300 ms into `showcase.pyre` and matching each shot against
the frames `--bmp` writes: 2 673 ms and 5 280 ms, which is where the wall clock says they belong.

Replaying is not re-running the script. A `group` twice is twelve templates, a `place` cue appends,
`score-next` twice doubles the bank, and the cue sheet doubles with them. So the player snapshots
what the setup did above the first block and restores it on every `Space` — which is also why a body
placed at `0 0 0` is on the stage at frame one and a body placed by a cue is not.

What the two hosts share lives in two headers rather than in either of them: `pyre_play.h` is what a
`sfx` cue sounds like, and `pyre_docs.h` is what `"x.world" load` loads. That is the point of the
split — a word that meant one thing in a console and another thing in a window would be two words
wearing one name, which is the bug this language exists to avoid.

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

### `character.char`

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

### `anim_clip.anim`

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

### `level.world`

```text
# pyreVR Voxel Level (block_size=1.00)
S|1.000
V|10|0|10|1
V|11|0|10|1
P|table|120|60
PV|40|0|40|01000004
PT|0|1|2
PI|table|0|1000|12000|0
```

`S` sets the block size in world metres (one line, must appear before the blocks that use it). Each `V` is one
solid voxel as `grid_x|grid_y|grid_z|material` on a `32×16×32` grid, where material indexes the palette:
`1` Cobblestone, `2` Terracotta Brick, `3` Moss/Grass, `4` Timber, `5` Temple Gold, `6` Dark Slate,
`7` Sandstone, `8` Crystal/Water. Empty cells are simply omitted.

The `P` lines are the level's [props](#props-grouped-mesh-objects), and they follow the blocks rather than
interleaving with them, so a level with furniture in it is still one file and an old file is still a valid new
one. `P` is one template as `name|verts|tris`; the `PV` and `PT` lines under it are its vertices
(`x|y|z|colour`, millimetres around the template's own origin) and its triangles (three vertex indices), and the
counts in `P` are checked against the records that follow — a template that does not fill out its own header is
dropped rather than kept half-built, because half a chair renders and looks intentional. A colour is
`01000000|i` for palette material `i` — the same timber as the level's `V|...|4` blocks, so a palette change
recolours the furniture with it — or `00RRGGBB` for an explicit colour. `PI` is one place as
`name|x_mm|y_mm|z_mm|yaw_mrad`: it names a template rather than pointing at an index, so a hand-edited level
stays readable, and a place that names nothing is skipped instead of guessed at.

### Loading Assets in Your Own Game

```c
#include "pvr_engine.h"
#include "mannequin.h"
#include "asset_io.h"

Mannequin p1;
TimelineKey jab_clip[MAX_TIMELINE_KEYS];
int jab_len = 0;

load_character_txt("character.char", &p1, (Vec3){-0.8f, 0.0f, 0.0f}, 1.5708f);
load_timeline_txt("anim_clip.anim", jab_clip, &jab_len);
```

---

## 9. Chip Sound (`bin/sfx.exe`)

The sound engine (`src/pvr_audio.h`) is deliberately 1980s: **four voices**, and each voice is one
signal generator — sine, square, sawtooth, triangle, or the SID 6581's 15-bit noise shift register —
through its own linear **ADSR** envelope (attack/decay in seconds, sustain a held level, release in
seconds). The four voices sum into a soft-clip shaper, and the master drives *into* that knee: chords
strain like a pushed arcade board instead of clipping hard. Oscillators are 32-bit phase accumulators,
exactly like the chips' wavetables, and a noise voice's frequency is its LFSR **clock rate** — low
settings rumble, high ones hiss. No filters, no samples, no effects.

v1 renders **offline**, the way `anim` renders frames: `sfx demo` writes `sfx_demo.wav`, a self-test
score of a waveform tour (each generator alone, so a bad one stands out), four menu SFX (coin, jump,
laser, explosion — the last three are pitch glides), and a four-voice C-G-Am-F attract jingle. Peaks
are reported per segment in thousandths of full scale, so a synth regression is visible without ears.
`sfx tone` renders one note with every envelope number on the command line — the probe for "this decay
sounds wrong":

```sh
./bin/sfx.exe demo                            # waveform tour + SFX + jingle -> sfx_demo.wav
./bin/sfx.exe tone --wave square --hz 440     # one note, default ADSR -> sfx_tone.wav
./bin/sfx.exe tone --wave saw --hz 220 --hz-to 880 --secs 0.4 --a 0.01 --d 0.1 --s 0.5 --r 0.2
```

Renders are deterministic — the same command writes byte-identical bytes — and unlike the PCX that
`anim` writes, Windows plays `.wav` natively, so output is double-click listenable. The score format
(`ChipNote`: start, length, voice, wave, hz, optional glide, gain, envelope) is the seam everything
else reuses: `sfx.c` hands it to the synth directly, and the [audio word table](#sound-effects-and-music)
appends to it one script line at a time, so `jingle.pyre --wav jingle.wav` and a C table compose the
exact same bytes.

### The fighter hears its own script

`fighter_game.exe`'s sounds are files, and the files come from a script. The bank is
[`fighter_sfx.pyre`](fighter_sfx.pyre); one command renders it —

```sh
./bin/pyre_run.exe fighter_sfx.pyre --wav-dir assets/sfx    # 00.wav .. 12.wav, one per event
```

— and `NN.wav` is event `NN` of `examples/fighter/fighter_sfx.h`'s enum, the same section
numbering the bank's `scores 13 assert-eq` pins. At runtime an event is a call to `PlaySound`
(`fighter_sfx.c`), which is the least that can go wrong: no mixer, no buffers, no callback, and
the sound card is somebody else's problem. One sound plays at a time — a second event cuts the
first, the way one arcade cabinet's single speaker did — and for overlaps `src/pvr_play.h` is
the tested mixer waiting for whoever writes the music track. Like the other assets the game
plays, the wavs are content that lives in the repo, regenerable from their source script.

The stings sound from the same call sites as the events themselves — `sfx_play(SFX_HIT)` from
the frame a hitbox connects, the jump from inside the physics that launched it, the KO from the
round-end decision — so the sound and the thing it describes share one trigger and cannot drift.
Editing the game's sound is editing the script and re-running the command above; nothing
recompiles. A missing or half-rendered bank leaves the game playing in silence with the reason
in `fighter_sfx.txt` — sounds are content, and content is allowed to be absent.

