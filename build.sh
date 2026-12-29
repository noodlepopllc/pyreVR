#!/bin/sh
tcc/tcc.exe -O2 char_editor.c pvr_engine.c mannequin.c -luser32 -lgdi32 -o char_editor.exe
tcc/tcc.exe -O2 fighter_game.c pvr_engine.c mannequin.c -luser32 -lgdi32 -o fighter_game.exe

