/* fighter_sfx.c -- the game's sounds, played from the files pyre_run rendered.
 *
 * fighter_sfx.pyre describes the bank; `pyre_run fighter_sfx.pyre --wav-dir assets/sfx`
 * renders it to one .wav per event, numbered by section (see fighter_sfx.h). This file only
 * finds those files and asks Windows to play them: no mixer, no buffers, no callback, and
 * the sound card is somebody else's problem. The overlap-capable mixer (src/pvr_play.h) is
 * still there, tested and unused, for whoever needs two sounds at once -- a music track.
 */
#include "fighter.h"

/* winmm ships no import library in tcc's lib/ -- the exact trap pick_file.h documents for
   comdlg32, where -lwinmm would link here and break a fresh clone -- so it is loaded by
   name and PlaySoundA resolved by hand. Only three of its flags are needed. */
typedef int (WINAPI *Pv_Fn_playsound)(const char *sound, void *mod, unsigned flags);
#define PV_ASYNC      0x00000001u
#define PV_NODEFAULT  0x00000002u   /* a missing file is silence, never the system beep */
#define PV_FILENAME   0x00020000u

static struct {
    Pv_Fn_playsound play;
    char path[SFX_COUNT][PYRE_PATH_MAX];
    int  have[SFX_COUNT];
} sx;

static void sfx_fail(const char *msg) {
    /* A GUI-subsystem binary has no stdout to warn into; the one log line goes to a file, the
       same way pick_file.h reports dialog errors. */
    FILE *log = fopen("fighter_sfx.txt", "w");
    if (log) { fputs(msg, log); fclose(log); }
}

void sfx_load(const char *bank_dir) {
    HMODULE winmm = LoadLibraryA("winmm.dll");
    if (winmm) sx.play = (Pv_Fn_playsound)(void *)GetProcAddress(winmm, "PlaySoundA");

    int missing = 0, first = -1;
    for (int i = 0; i < SFX_COUNT; i++) {
        snprintf(sx.path[i], PYRE_PATH_MAX, "%s/%02d.wav", bank_dir, i);
        FILE *f = fopen(sx.path[i], "rb");
        sx.have[i] = (f != NULL);
        if (f) fclose(f);
        else { missing++; if (first < 0) first = i; }
    }

    if (!sx.play) {
        sfx_fail("winmm.dll: PlaySoundA not found -- the game will be silent\n");
    } else if (missing == SFX_COUNT) {
        char msg[PYRE_PATH_MAX + 96];
        snprintf(msg, sizeof msg,
                 "no sounds in %s/NN.wav -- render the bank first: "
                 "bin/pyre_run.exe fighter_sfx.pyre --wav-dir assets/sfx\n", bank_dir);
        sfx_fail(msg);
    } else if (missing) {
        char msg[256];
        snprintf(msg, sizeof msg,
                 "%d of the game's %d sounds are missing (first: %02d.wav in %s) -- "
                 "regenerate them with pyre_run --wav-dir\n", missing, SFX_COUNT, first, bank_dir);
        sfx_fail(msg);
    }
}

void sfx_play(int id) {
    if (!sx.play || id < 0 || id >= SFX_COUNT || !sx.have[id]) return;
    sx.play(sx.path[id], NULL, PV_FILENAME | PV_ASYNC | PV_NODEFAULT);
}
