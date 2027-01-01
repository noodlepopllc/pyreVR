#!/bin/sh
# pyreVR build script -- run from the repo root:  sh build.sh
# Engine and tools live in src/, games in examples/, executables land in bin/.
#
# NOTE: the apps open their data files (character.txt, anim_clip.txt, level.txt) by bare
# name, which the OS resolves against the CURRENT DIRECTORY, not the executable's folder.
# Launch them from the repo root, e.g.  ./bin/char_editor.exe
set -e

TCC=tcc/tcc.exe
SRC=src
EX=examples
OUT=bin
CFLAGS="-O2 -I$SRC"

mkdir -p "$OUT"

# The studio is two windows now: one for the mesh, one for the keyframes. They share src/studio_host.h.
$TCC $CFLAGS "$SRC/char_editor.c"  "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/char_editor.exe"
$TCC $CFLAGS "$SRC/anim_editor.c"  "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/anim_editor.exe"

# Games live in examples/, not src/. They include the engine headers by bare name, so the -I$SRC in
# CFLAGS is what lets a source outside src/ still find pvr_engine.h and friends. Same rule as everywhere
# else in this file: run the result from the repo root, since it opens its assets by bare name.
# The fighter is a folder of small files, not one big .c: main (window + match machine), sim, combat,
# ai, stage, render. They share examples/fighter/fighter.h and link together into one executable.
FG="$EX/fighter"
$TCC $CFLAGS "$FG/fighter_main.c" "$FG/fighter_sim.c" "$FG/fighter_combat.c" \
    "$FG/fighter_ai.c" "$FG/fighter_stage.c" "$FG/fighter_render.c" "$FG/fighter_sfx.c" \
    "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/fighter_game.exe"
$TCC $CFLAGS "$SRC/voxel_editor.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/voxel_editor.exe"

# The viewer comes in two halves over one core (src/anim_studio.h): the console one writes images and
# never opens a window, the GUI one shows them. Same poses, so a frame saved from either is identical.
$TCC $CFLAGS "$SRC/anim.c"      "$SRC/pvr_engine.c" "$SRC/mannequin.c" -o "$OUT/anim.exe"
$TCC $CFLAGS "$SRC/anim_view.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/anim_view.exe"

# The script runner is console-only: no GDI, no window to steal a headless run. mannequin.c comes
# along because asset_io.h's character loader calls it, and the future rig words need it anyway.
$TCC $CFLAGS "$SRC/pyre_run.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -o "$OUT/pyre_run.exe"

# The previewer is the same language with a window: the host the portability rule was written for,
# the one that blits instead of writing files. It is the GUI twin of the line above, so it takes
# the same sources plus GDI, and the same mannequin.c for the same reason.
$TCC $CFLAGS "$SRC/pyre_view.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/pyre_view.exe"

# The chip tuner is the audio sibling of anim: console-only, renders a score to a file. The synth
# itself (pvr_audio.h) is header-only, so there is no .c to add for the engine side.
$TCC $CFLAGS "$SRC/sfx.c" -o "$OUT/sfx.exe"

echo "Built 9 targets into $OUT/ -- run them from the repo root, e.g. ./bin/char_editor.exe"

