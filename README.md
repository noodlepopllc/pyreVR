
# PowerVR2-Style Flat 3D Engine & Character Timeline Studio

A zero-dependency, pure **C99** 3D software rasterizer and skinned character/animation studio built to compile in milliseconds with **TinyCC (`tcc`)** on Windows.

Inspired by **Sega Model 1 (*Virtua Fighter*)** flat-shaded polygon aesthetics and **PowerVR2 (Dreamcast)** Tile-Based Deferred Rendering (TBDR), the engine renders 720p scenes into L1-cache-sized `32×32` screen tiles with per-triangle directional sunlight, planar floor shadows, 2-bone Linear Blend Skinning, capsule collision detection, and plain-text pipe-delimited (`|`) asset loading.

---

## 1. Project File Map

| File | Role |
| :--- | :--- |
| **`pvr_engine.h` / `pvr_engine.c`** | **Core 3D Renderer.** Zero game knowledge. Handles camera projection, near-plane Z-clipping, `dot(N, L)` flat lighting, planar floor shadows, `32×32` tile binning, and L1 depth/tag rasterization. |
| **`mannequin.h` / `mannequin.c`** | **Skinned Skeleton & Physics.** 16-bone hierarchy, 2-bone Linear Blend Skinning (LBS), smooth pose interpolation, and 3D segment-to-segment capsule hit/hurtbox detection. |
| **`humanoid_data.h`** | **Anatomical Low-Poly Base Mesh & Presets.** Procedural ~200-triangle low-poly mesh builder (Male/Female/Heavy variants, weapons, color palette) and built-in starter poses. |
| **`asset_io.h`** | **Plain-Text Asset Serializer.** Saves and loads `character.txt` and `anim_clip.txt` using human-readable `|`-delimited lines. |
| **`char_editor.c`** | **Win32 Character & Timeline Studio.** Double-buffered GDI window (`BitBlt`), 30 FPS frame pacer (`33.33 ms`), visual 8-keyframe timeline + acceleration curve editor, and 3D hitbox gizmos. |

---

## 2. Building & Running

Compile with **TinyCC (`tcc`)**:
```sh
tcc -O2 char_editor.c pvr_engine.c mannequin.c -luser32 -lgdi32 -o char_editor.exe
./char_editor.exe
Use code with caution.

3. Editor Controls (char_editor.exe)

On launch, the editor starts paused in a Neutral Standing Pose (K1) inside Timeline & Pose Studio mode. Press [M] at any time to switch between Timeline & Pose Studio and Mesh & Color Editor.

Global Controls (Work in Both Modes)


Key	Action
M
	Switch between Timeline & Pose Studio and Mesh & Color Editor
Left / Right Arrows
	Spin the turntable 360° around the character
Up / Down Arrows
	Raise or lower the camera height
P / Shift + P
	Save / Load character.txt
O / Shift + O
	Save / Load anim_clip.txt


Mode A: Timeline & Pose Studio ([M])


Key	Action
Tab
	Cycle through all 16 bones (0:Pelvis → 15:Weapon). The selected bone shows a gold 3D octahedron marker in the viewport.
N
	Reset the active keyframe (K#) to a clean Neutral Standing Pose
Y
	Cycle and load built-in Preset Poses into K# (Neutral → Fighting Idle → Straight Jab → High Kick → Guard Block)
F
	Cycle the selected bone's Collision Role on K#: NONE → HURTBOX → HITBOX(ATK) (active hitboxes render with a red 3D marker)
W / S
	Rotate selected bone Pitch (X)
A / D
	Rotate selected bone Yaw (Y)
Q / E
	Rotate selected bone Roll (Z)
I / K
	Move whole character Forward / Backward (root_offset.z) (lunges/backsteps)
J / L
	Move whole character Left / Right (root_offset.x) (sidesteps)
U / H
	Move whole character Up / Down (root_offset.y) (jumps/crouches)
Z
	Step backward one keyframe (K#)
X
	Step forward one keyframe (clones current pose into a new keyframe slot up to K8)
Backspace
	Delete the currently selected keyframe
[ / ]
	Decrease or increase keyframe duration (0.06s to 1.00s)
G
	Cycle Acceleration Curve (LINEAR → ACCEL(t^2) → DECEL → SMOOTH)
T
	Toggle Cancel Window ([CAN] Cancellable vs. [LOCK] Committed)
Space
	Play / Pause the 30 FPS animation loop
B
	Test Feint / Interrupt Cancel during playback ([CAN] frames blend back to K1; [LOCK] frames refuse to cancel)


Mode B: Mesh & Color Editor ([M])


Key	Action
1 – 8 or Tab
	Select part group: 1:Head, 2:Torso, 3:Pelvis, 4:Arms, 5:Hands, 6:Legs, 7:Feet, 8:Right-Hand Prop
C
	Cycle color swatch on the selected part
V
	Cycle 3D shape variant on the selected part (0 = Male, 1 = Female, 2 = Heavy; Weapon: None / Sword / Staff / War Hammer)
W / S
	Zoom camera in and out


4. Plain-Text Asset Formats (|-Delimited)


character.txt

text
# B|parent|off_x|off_y|off_z|end_x|end_y|end_z|radius|role
B|-1|0.000|0.960|0.000|0.000|0.200|0.000|0.180|1
# V|x|y|z|b0|w0|b1|w1
V|0.050|0.920|0.080|0|1.00|0|0.00
# T|i0|i1|i2|hex_color|part_group
T|0|6|7|008A929A|2
Use code with caution.

anim_clip.txt

text
# K|duration|ease|cancellable|root_x|root_y|root_z|roles(16)|rot0(x,y,z)|...|rot15(x,y,z)
K|0.180|3|1|0.000|-0.020|0.000|1,1,1,1,1,0,1,1,0,1,1,0,1,1,0,0|0.020,-0.120,0.000|...
Use code with caution.

Loading Assets in Your Own Game

c
#include "pvr_engine.h"
#include "mannequin.h"
#include "asset_io.h"

Mannequin p1;
TimelineKey jab_clip[MAX_TIMELINE_KEYS];
int jab_len = 0;

load_character_txt("character.txt", &p1, (Vec3){-0.8f, 0.0f, 0.0f}, 1.5708f);
load_timeline_txt("anim_clip.txt", jab_clip, &jab_len);
Use code with caution.

