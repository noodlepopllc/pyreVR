#ifndef PYRE_PLAY_H
#define PYRE_PLAY_H
/* pyre_play.h -- what a script's score becomes in a host that has a sound card.

   The audio words build notes in memory and never touch a device, which is the same rule that
   keeps an image format out of the word tables: scripts produce data, programs produce output.
   For a while exactly one program turned those notes into sound, so the code that does it lived
   inside that file. There are now two hosts that play a cue sheet -- the console runner and the
   previewer -- and a show that sounded different depending on which one happened to be running
   would break the only promise a `sfx` cue makes. So the rendering lives here: the same
   chip_render call, the same release tail, the same bytes `--wav-dir` writes.

   Playback is PlaySound on rendered files, which is the fighter's own path. That is ONE channel:
   an event fired while another is still sounding cuts the first off. For a scene that is honest,
   because the script spaces its own cues, and it is what the game has always done.
*/

#include <direct.h>              /* _mkdir, for the bank folder */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "pvr_audio.h"
#include "pyre_words_audio.h"
#include "asset_io.h"            /* PYRE_PATH_MAX */

/* winmm ships no import library in tcc's lib/, the trap pick_file.h documents for comdlg32 --
   -lwinmm would link here and break a fresh clone -- so it is loaded by name. */
typedef void *(*Pv_pyre_playsound)(const char *, void *, unsigned int);
#define PYRE_SND_FILENAME   0x00020000u
#define PYRE_SND_ASYNC      0x00000001u
#define PYRE_SND_NODEFAULT  0x00000002u   /* a missing bank file is silence, never the system beep */

typedef struct {
    char dir[PYRE_PATH_MAX];
    Pv_pyre_playsound playsound;   /* NULL = no winmm, which is the same silence --quiet asks for */
} PyreBank;

/* Where a score stops, in ms: the same sum the audio table's own `score-ms` word reports, so a
   host that lays scores end to end agrees with what a script asserts about them. */
static long pyre_score_end_ms(const PyreScore *one) {
    long end = 0;
    for (int i = 0; i < one->count; i++) {
        long e = (long)((double)one->notes[i].t * 1000.0 + (double)one->notes[i].dur * 1000.0 + 0.5);
        if (e > end) end = e;
    }
    return end;
}

/* Render every non-empty score to DIR/NN.wav and resolve PlaySoundA. Returns 0 when there is
   nothing to play with; the show is then silent in exactly the way a --quiet run is, and a script
   cannot tell the two apart because it decides nothing. */
static int pyre_bank_open(PyreBank *b, const char *dir, const PyreScores *ps) {
    snprintf(b->dir, sizeof b->dir, "%s", dir);
    b->playsound = NULL;

    char path[PYRE_PATH_MAX];
    snprintf(path, sizeof path, "%s", b->dir);
    for (char *q = path; *q; q++)                      /* scratch/pyre_sfx is two folders, so mkdir each */
        if (*q == '/' || *q == '\\') { char sep = *q; *q = 0; _mkdir(path); *q = sep; }
    _mkdir(path);

    HMODULE winmm = LoadLibraryA("winmm.dll");
    if (winmm) b->playsound = (Pv_pyre_playsound)(void *)GetProcAddress(winmm, "PlaySoundA");

    for (int s = 0; s < ps->count; s++) {
        PyreScore *one = &ps->score[s];
        if (!one->count) continue;
        int frames = (int)(pyre_score_end_ms(one) * (AUDIO_RATE / 1000.0)) + AUDIO_RATE / 2;
        float *buf = (float *)malloc((size_t)frames * sizeof(float));
        if (!buf) break;
        Chip chip;
        chip_init(&chip);
        char file[PYRE_PATH_MAX];
        snprintf(file, sizeof file, "%s/%02d.wav", b->dir, s);
        if (chip_render(&chip, one->notes, one->count, buf, frames, AUDIO_RATE))
            wav_write(file, buf, frames, AUDIO_RATE);
        free(buf);
    }
    return b->playsound != NULL;
}

static void pyre_bank_play(const PyreBank *b, int score) {
    if (!b->playsound) return;
    char file[PYRE_PATH_MAX];
    snprintf(file, sizeof file, "%s/%02d.wav", b->dir, score);
    b->playsound(file, NULL, PYRE_SND_FILENAME | PYRE_SND_ASYNC | PYRE_SND_NODEFAULT);
}

/* Silencing a show means stopping the sound that is already playing, not just refusing the next
   one: PlaySound's own way to do that is a null name and no flags. */
static void pyre_bank_stop(const PyreBank *b) {
    if (b->playsound) b->playsound(NULL, NULL, 0);
}

#endif
