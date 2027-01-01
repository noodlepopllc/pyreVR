# pyreVR LLM Animation & Contact-Sheet Guide

You are authoring keyframe animations in **`anim_clip.anim`** for a 16-bone 3D humanoid mannequin (`pyreVR`). After editing `anim_clip.anim`, render a contact sheet with the headless tool (`bin/anim.exe sheet`, run from the repo root) and refine iteratively.

The renderer has **two modes**, and you should use both, because they answer different questions:

```sh
./bin/anim.exe sheet -k                 # KEYS: every authored pose -> walk_sheet.pcx
./bin/anim.exe sheet -s -n 8            # SAMPLES: the motion it plays
```

No paths are needed when you run from the folder holding `character.char` and `anim_clip.anim`. To work
on a project somewhere else, set `PYRE_DATA` instead of passing arguments — it redirects the inputs
*and* the sheet it writes:

```sh
PYRE_DATA=../projects/hero_07 ./bin/anim.exe sheet -k   # reads that folder, writes sheet there
```

Passing `character.char anim_clip.anim out.pcx` positionally still works and overrides the variable.
Output is PCX, which is ~80x smaller than the BMP this tool used to write and is what the engine
stores; name the output `*.bmp` if you want the other one. Two more commands cost nothing and answer
questions a sheet cannot: `anim poses` prints the keyframes as text, which is the fastest way to see
what is actually in the file, and `anim frame --time 0.25 --out f.pcx` renders one moment full-size.
`anim compare a.pcx b.pcx` exits nonzero unless two images decode identically, so a sheet you have
looked at once can be re-checked after every change.

| Mode | Shows | Trust it for |
| :--- | :--- | :--- |
| `--keys` (default) | One cell per keyframe in the file, exactly as authored | Whether the poses you wrote are the poses you meant |
| `--samples` | N evenly spaced **interpolated** poses across the loop | Whether the motion *between* your keys reads correctly |

A sheet that looks right in `--keys` can still play badly, and vice versa. `-n N` sets the cell count; the grid is always 4 cells wide, so 8 cells is a 4x2 (1280x640) sheet and 16 is a 4x4 (1280x1280).

---

## 1. How to Read the Contact Sheet

### Keyframe mode (default)

**One cell per keyframe**, in file order, left to right then top to bottom, 4 cells per row. Cell 1 is `K1`, cell 2 is `K2`, and so on. By default every keyframe in the clip is drawn, so nothing hides between your poses. Use this to judge the poses themselves: joint angles, weight, silhouette, and whether each limb points where you intended.

### Sample mode (`-s`)

**N evenly spaced poses from the animation the engine actually plays**, easing curves and all in-betweens included. Cell `i` sits at the centre of its slice: `t = (i + 0.5) / N * cycle`. Use this to catch what keyframe mode cannot: floaty or abrupt easing, popping between frames, and timing that only reads wrong in motion.

> In sample mode, mirrored cells can come out pixel-identical. A uniform grid straddles keyframes symmetrically and smooth easing is symmetric, so `IDLE + 0.957 * (JAB - IDLE)` equals `JAB + 0.043 * (IDLE - JAB)` exactly. Repeated cells in a there-and-back clip are correct, not a stalled render.

### Both modes

Every cell is the same **3/4 view (`yaw = +36 deg`)**, chosen to reveal stride length, hip sway, torso twist, and limbs clipping through the torso in a single image. Check that the planted foot meets the floor plane (`y = 0`) without sinking or floating.

---

## 2. `anim_clip.anim` Line Format (Pipe-Delimited)

Each keyframe is a single line starting with `K|` containing **24 pipe-separated fields** (`K` counts as field 1):

```text
K|duration|ease|cancellable|root_x|root_y|root_z|r0,r1,...,r15|rx0,ry0,rz0|rx1,ry1,rz1|...|rx15,ry15,rz15
```

1. **`duration` (float):** Seconds to transition from this keyframe to the next keyframe (e.g., `0.240`).
2. **`ease` (int):** Acceleration curve to the next keyframe:
   * `0` = `LINEAR` (constant speed)
   * `1` = `ACCEL` (slow start, fast whip)
   * `2` = `DECEL` (fast burst, soft settle)
   * `3` = `SMOOTH` (S-curve ease-in and ease-out)
3. **`cancellable` (int):** `1` = player can interrupt/cancel during this window; `0` = committed active strike frame.
4. **`root_x`, `root_y`, `root_z` (float):** 3D translation offset applied to the root `Pelvis` in character space (`root_x` = strafe, `root_y` = vertical height bounce/crouch, `root_z` = forward/backward lunge).
5. **`roles` (16 comma-separated ints):** Per-bone collision role for this keyframe (`0` = `NONE`, `1` = `HURTBOX`, `2` = `HITBOX`). The baseline for every bone is `HURTBOX` except the two hands, the two feet, and the weapon, which are `NONE`; nothing defaults to `HITBOX`. So on a neutral frame copy that baseline unchanged, and on an active strike frame change only the one or two bones that should connect.
6. **`rot0` through `rot15` (`rx,ry,rz` in radians):** Local Euler rotations (`Pitch X`, `Yaw Y`, `Roll Z`) for each of the 16 bones relative to the standing neutral bind pose (`0,0,0` = arms and legs straight down).

### Length, limits and malformed lines

* **16 keyframes maximum.** A longer file is not an error, it is silently cut off at 16. The `anim_editor` can also run in an 8-slot track mode, in which case loading a 16-key clip keeps only the first 8 and says so in its banner.
* **Any count from 1 to 16 works.** There is no minimum above one keyframe and no requirement to pad a clip to 4, 8, or 16. A single-key file is valid and renders as a static hold. What you cannot do is exceed 16.
* **A clip with zero keyframes is not valid.** A file with no `K|` line at all fails to load, and the editor says so rather than showing an empty track.
* **`duration` is used exactly as written.** The editor nudges one frame at a time (`1/30` s) between `0.067` and `1.00` s; a file with `5.000` or `0.000` loads unchanged and plays that way. Prefer durations that are whole multiples of `1/30` (`0.133`, `0.167`, `0.200`, ...) so every keyframe lands exactly on a rendered frame.
* **Do not set every `duration` to `0.000`.** One or two zero durations in an otherwise timed clip are harmless, but if no keyframe has a positive duration the animation has no clock at all and playback has nothing to advance on. Give each keyframe a real duration.
* **Bad lines are skipped, not fatal.** A line is dropped if it does not start with `K|`, if its first six fields will not parse as `duration|ease|cancellable|x|y|z`, or if it ends before the rotation data begins. The rest of the file still loads, so a dropped keyframe shows up as a short clip rather than an error — check the keyframe count the renderer prints.
* **Short fields zero-fill.** Fewer than 16 roles means the remaining bones get `NONE`; fewer rotation triples means the remaining bones get the neutral `0,0,0`. Fields never shift into the wrong column.
* **Comments start with `#`** and are ignored, as is any blank line.

---

## 3. 16-Bone Hierarchy, Sign Conventions & Joint Limits

All angles are in **radians** (`1.57 rad` is 90 degrees, `0.52 rad` is 30 degrees).

| Index | Bone Name | Parent | Rotation Sign Conventions | Anatomical Limits (min to max) |
| :--- | :--- | :--- | :--- | :--- |
| **0** | `Pelvis` (Root) | `-1` | `rx > 0`: tilt forward; `ry > 0`: turn left; `rz > 0`: tilt right | `rx`: -0.45 to 0.45, `ry`: -0.80 to 0.80, `rz`: -0.45 to 0.45 |
| **1** | `Torso` | `0` (`Pelvis`) | `rx > 0`: lean chest forward; `ry > 0`: twist chest left | `rx`: -0.45 to 0.75, `ry`: -0.85 to 0.85, `rz`: -0.45 to 0.45 |
| **2** | `Head` | `1` (`Torso`) | `rx < 0`: look up; `rx > 0`: nod down; `ry > 0`: look left | `rx`: -0.65 to 0.65, `ry`: -1.15 to 1.15, `rz`: -0.55 to 0.55 |
| **3** | `L_Shoulder` | `1` (`Torso`) | **`rx < 0`: swing arm FORWARD**; **`rx > 0`: swing arm BACK**; `rz < 0`: raise outward | `rx`: -2.60 to 1.10, `ry`: -1.10 to 1.20, `rz`: -1.40 to 0.35 |
| **4** | `L_Elbow` | `3` (`L_Shoulder`) | **`rx < 0`: bend elbow FORWARD** (1-axis hinge; `0` is straight) | `rx`: -2.45 to 0.00, `ry`: -0.05 to 0.05, `rz`: -0.05 to 0.05 |
| **5** | `L_Hand` | `4` (`L_Elbow`) | Wrist pitch/yaw/roll | `rx`: -0.80 to 0.80, `ry`: -0.50 to 0.50, `rz`: -0.40 to 0.40 |
| **6** | `R_Shoulder` | `1` (`Torso`) | **`rx < 0`: swing arm FORWARD**; **`rx > 0`: swing arm BACK**; `rz > 0`: raise outward | `rx`: -2.60 to 1.10, `ry`: -1.20 to 1.10, `rz`: -0.35 to 1.40 |
| **7** | `R_Elbow` | `6` (`R_Shoulder`) | **`rx < 0`: bend elbow FORWARD** (1-axis hinge; `0` is straight) | `rx`: -2.45 to 0.00, `ry`: -0.05 to 0.05, `rz`: -0.05 to 0.05 |
| **8** | `R_Hand` | `7` (`R_Elbow`) | Wrist pitch/yaw/roll | `rx`: -0.80 to 0.80, `ry`: -0.50 to 0.50, `rz`: -0.40 to 0.40 |
| **9** | `L_Hip` | `0` (`Pelvis`) | **`rx < 0`: swing thigh FORWARD**; **`rx > 0`: swing thigh BACK** | `rx`: -2.10 to 0.85, `ry`: -0.65 to 0.65, `rz`: -0.85 to 0.30 |
| **10** | `L_Knee` | `9` (`L_Hip`) | **`rx > 0`: bend knee BACKWARD** (1-axis hinge; `0` is straight) | `rx`: 0.00 to 2.40, `ry`: -0.05 to 0.05, `rz`: -0.05 to 0.05 |
| **11** | `L_Foot` | `10` (`L_Knee`) | `rx < 0`: flex toes up; `rx > 0`: point toes down | `rx`: -0.75 to 0.85, `ry`: -0.35 to 0.35, `rz`: -0.30 to 0.30 |
| **12** | `R_Hip` | `0` (`Pelvis`) | **`rx < 0`: swing thigh FORWARD**; **`rx > 0`: swing thigh BACK** | `rx`: -2.10 to 0.85, `ry`: -0.65 to 0.65, `rz`: -0.30 to 0.85 |
| **13** | `R_Knee` | `12` (`R_Hip`) | **`rx > 0`: bend knee BACKWARD** (1-axis hinge; `0` is straight) | `rx`: 0.00 to 2.40, `ry`: -0.05 to 0.05, `rz`: -0.05 to 0.05 |
| **14** | `R_Foot` | `13` (`R_Knee`) | `rx < 0`: flex toes up; `rx > 0`: point toes down | `rx`: -0.75 to 0.85, `ry`: -0.35 to 0.35, `rz`: -0.30 to 0.30 |
| **15** | `Weapon` | `8` (`R_Hand`) | Attached prop socket in right hand | `rx`: -3.14 to 3.14, `ry`: -3.14 to 3.14, `rz`: -3.14 to 3.14 |

> **Out-of-range angles are clamped silently. They never raise an error.** Any angle outside the range above is pulled to the nearest limit the moment the pose is applied, while the `K|` line on disk still shows the number you wrote. A `L_Elbow` `rx` of `-3.000` renders as `-2.450` with no warning and no trace in the file. When a limb looks stuck, bent the wrong way, or refuses to reach where you put it, suspect a limit violation before suspecting the renderer.
>
> These values are the defaults compiled into `humanoid_data.h`. They are also stored per character in fields 10-16 of the `B|` lines in `character.char`, so a character loaded from file can differ from this table.

---

## 4. Biomechanical Tips for Natural Walk Cycles

* **4-Key Symmetry (`K1` to `K2` to `K3` to `K4`):**
  * **`K1` (Left Heel Strike):** `L_Hip` forward (`rx = -0.48`), `R_Hip` back (`rx = +0.42`), `root_y` slightly lowered (`-0.045`) because legs are spread wide, `R_Shoulder` forward (`rx = -0.42`), `L_Shoulder` back (`rx = +0.35`).
  * **`K2` (Right Leg Passing):** `L_Hip` vertical (`rx = +0.05`), `R_Hip` lifting forward (`rx = -0.55`) with **`R_Knee` bent (`rx = +1.05`)** so the swinging foot clears the floor, and `root_y` slightly raised (`+0.015`).
  * **`K3` (Right Heel Strike):** Exact mirror of `K1` (swap Left/Right legs and arms, and negate `ry`/`rz` twist).
  * **`K4` (Left Leg Passing):** Exact mirror of `K2` (`L_Knee` bent `rx = +1.05` as left foot swings past).
* **Scaling up to 8 or 16 keys:** The clips above are 4 keys because that is the minimum that reads as a walk. With the track in 16-slot mode (`R` in the editor, or just by writing 16 lines), keep the same period and split each of the four contacts in half: between a **heel strike** and the next **passing** pose, add a **flat-foot / weight-accepted** frame where the supporting leg straightens (`Knee` `rx` near `0.10`) and `root_y` reaches its lowest point, and add a **toe-off** frame where the trailing foot points (`Foot` `rx` positive) as the hip begins to swing forward. Four contacts become eight, and eight become sixteen by the same split. More keys only help if each one is a genuinely different weight position; sixteen keys that are just small interpolations of four will look no better than four.
* **Loops must close:** whatever the key count, the last keyframe transitions back to the first. Pose them as one continuous cycle and render the loop before judging it.
* **Visual Verification Checklist:** In **keyframe mode**, confirm (1) the planted foot touches the floor plane without sinking below `y = 0`, (2) each passing pose shows a clearly bent knee (`rx` around `+1.05`) so the swinging foot clears the ground, and (3) the opposite arm swings forward with each leg. Then re-render in **sample mode** (`-s -n 16`) and confirm the travel between those keys is smooth and the loop has no visible seam.
