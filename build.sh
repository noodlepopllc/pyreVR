#!/bin/sh
# pyreVR build script -- run from the repo root:  sh build.sh
# Sources live in src/, executables land in bin/.
#
# NOTE: the apps open their data files (character.txt, anim_clip.txt, level.txt) by bare
# name, which the OS resolves against the CURRENT DIRECTORY, not the executable's folder.
# Launch them from the repo root, e.g.  ./bin/char_editor.exe
set -e

TCC=tcc/tcc.exe
SRC=src
OUT=bin
CFLAGS="-O2 -I$SRC"

mkdir -p "$OUT"

$TCC $CFLAGS "$SRC/char_editor.c"  "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/char_editor.exe"
$TCC $CFLAGS "$SRC/fighter_game.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/fighter_game.exe"
$TCC $CFLAGS "$SRC/render_sheet.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -o "$OUT/render_sheet.exe"
$TCC $CFLAGS "$SRC/voxel_editor.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -luser32 -lgdi32 -o "$OUT/voxel_editor.exe"

# The script runner is console-only: no GDI, no window to steal a headless run. mannequin.c comes
# along because asset_io.h's character loader calls it, and the future rig words need it anyway.
$TCC $CFLAGS "$SRC/pyre_run.c" "$SRC/pvr_engine.c" "$SRC/mannequin.c" -o "$OUT/pyre_run.exe"

# The image converter needs no renderer at all: the codecs in pvr_image.h are self-contained, so
# this is the cheapest target here and the one that runs on a machine with no display.
$TCC $CFLAGS "$SRC/pcxtool.c" -o "$OUT/pcxtool.exe"

echo "Built 6 targets into $OUT/ -- run them from the repo root, e.g. ./bin/char_editor.exe"

