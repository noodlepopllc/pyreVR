/* pyre_words_audio.h -- the sound word table: a chip-synth score built a line at a time.
 *
 * The audio sibling of pyre_words_world.h. Every word is a thin wrapper: take the script's
 * arguments, validate, append a ChipNote to the host's score. No word renders anything or touches
 * disk -- a `note` line adds a note, and the HOST decides whether the score becomes a .wav, a
 * streaming buffer, or nothing. A format mentioned in a word table is a format baked into every
 * script, so none is mentioned here.
 *
 * UNITS, declared in each signature and never mixed inside one word:
 *   milliseconds -- every time: note starts, lengths, envelope ramps
 *   hertz        -- every pitch; a noise voice's hertz is its LFSR clock rate
 *   milli-units  -- gains and the sustain level, 0..1000, because the stack is integer-only
 * Pitch may also arrive as a MIDI note number through midi-hz, which does the equal-temperament
 * maths at the C boundary the same way a world word un-scales millimetres.
 *
 * Like the world table, out-of-range arguments are a hard ERROR with a line number. A score that
 * silently drops a note because a voice index had a typo is a jingle missing its bass line.
 *
 * State lives in a PyreScores list owned by the host and reached through vm->ctx2. Register this
 * AFTER py_reg_world: py_reg_world calls py_init, which zeroes the machine, so registering first
 * would simply be erased. A host with no world at all calls py_init itself before this -- the
 * core's own words (CONSTANT, show, asserts) come free from py_init, which is what lets a host
 * that only wants sound run a script that still asserts.
 */

#ifndef PYRE_WORDS_AUDIO_H
#define PYRE_WORDS_AUDIO_H

#include "pyre_vm.h"
#include "pvr_audio.h"

#define PYRE_SCORE_MAX  1024
#define PYRE_SCORES_MAX 16

/* The score under construction, plus the two ambient settings a note captures when it is
   appended: the envelope (adsr) and the voice gain (gain). Setting them per section is how a
   script reads like an arrangement -- set the sound, write its notes, set the next sound. */
typedef struct {
    ChipNote notes[PYRE_SCORE_MAX];
    int      count;
    AdsrSpec env;
    float    gain;
} PyreScore;

/* A script is one host's worth of music, and a game host wants more than one piece: a sting per
   event. `score-next` closes the current score and opens the next, so one file is one set of
   sounds, and the script's trailing `scores N assert-eq` pins its shape the way town.txt pins
   its cell count. The HOST assigns meaning to the order -- the order is documented at the top
   of the script and mirrored by an enum in the host, and the assert is what keeps them honest. */
typedef struct {
    PyreScore score[PYRE_SCORES_MAX];
    int       count;               /* at least 1 from registration onwards */
} PyreScores;

static PyreScores *pss_of(PyreVm *vm) { return (PyreScores *)vm->ctx2; }

/* Words always act on the score under construction, which is the last one opened. */
static PyreScore *ps_of(PyreVm *vm) { PyreScores *s = pss_of(vm); return &s->score[s->count - 1]; }

/* The five generators as script names, bound straight into the machine's name table so a script
   reads "square note", not "1 note". Same numbers as pvr_audio.h's enum, one file away. */
static void ps_bind(PyreVm *vm, const char *name, long value) {
    if (vm->name_count >= PYRE_MAX_NAMES) { py_err(vm, "too many names"); return; }
    PyreName *n = &vm->names[vm->name_count++];
    snprintf(n->name, PYRE_NAME_MAX, "%s", name);
    n->value = value;
}

/* ---------------- the one validating appender every note word funnels through ---------------- */

static int ps_add(PyreVm *vm, long t, long dur, long voice, long hz, long hz_to, long wave) {
    PyreScore *ps = ps_of(vm);
    if (ps->count >= PYRE_SCORE_MAX) { py_err(vm, "score is full"); return 0; }
    if (t < 0 || t > 3600000)   { py_err_v(vm, "note start outside 0..3600000 ms", t); return 0; }
    if (dur < 1 || dur > 60000) { py_err_v(vm, "note length outside 1..60000 ms", dur); return 0; }
    if (voice < 0 || voice >= AUDIO_VOICES) { py_err_v(vm, "voice outside 0..3", voice); return 0; }
    if (wave < 0 || wave >= WAVE_COUNT)     { py_err_v(vm, "generator outside 0..4", wave); return 0; }
    if (hz <= 0 || hz > AUDIO_RATE / 2)     { py_err_v(vm, "pitch outside 1..Nyquist", hz); return 0; }
    if (hz_to && (hz_to <= 0 || hz_to > AUDIO_RATE / 2)) { py_err_v(vm, "glide target outside 1..Nyquist", hz_to); return 0; }

    ps->notes[ps->count++] = (ChipNote){
        (float)(t / 1000.0), (float)(dur / 1000.0), (int)voice, (int)wave,
        (float)hz, (float)hz_to, ps->gain, ps->env };
    return 1;
}

/* ---------------- notes ---------------- */

static int w_note(PyreVm *vm) {
    const long *a = py_args(vm, 5);
    return ps_add(vm, a[0], a[1], a[2], a[3], 0, a[4]);
}

/* A glide: hz_to replaces the pitch, sweeping across the whole note. Lasers, explosions and the
   arcade "power up" are all this one gesture with different envelopes. */
static int w_slide(PyreVm *vm) {
    const long *a = py_args(vm, 6);
    return ps_add(vm, a[0], a[1], a[2], a[3], a[4], a[5]);
}

/* ---------------- the ambient settings a note captures ---------------- */

static int w_adsr(PyreVm *vm) {
    const long *a = py_args(vm, 4);
    if (a[0] < 0 || a[0] > 10000) { py_err_v(vm, "attack outside 0..10000 ms", a[0]); return 0; }
    if (a[1] < 0 || a[1] > 10000) { py_err_v(vm, "decay outside 0..10000 ms", a[1]); return 0; }
    if (a[2] < 0 || a[2] > 1000)  { py_err_v(vm, "sustain level outside 0..1000", a[2]); return 0; }
    if (a[3] < 0 || a[3] > 10000) { py_err_v(vm, "release outside 0..10000 ms", a[3]); return 0; }
    ps_of(vm)->env = (AdsrSpec){ (float)(a[0] / 1000.0), (float)(a[1] / 1000.0),
                                 (float)(a[2] / 1000.0), (float)(a[3] / 1000.0) };
    return 1;
}

static int w_gain(PyreVm *vm) {
    const long *a = py_args(vm, 1);
    if (a[0] < 0 || a[0] > 1000) { py_err_v(vm, "gain outside 0..1000", a[0]); return 0; }
    ps_of(vm)->gain = (float)(a[0] / 1000.0);
    return 1;
}

/* ---------------- pitch: equal temperament at the C boundary ---------------- */

/* MIDI note number -> hertz, rounded to a whole hertz. The float maths lives here, exactly where
   a world word un-scales millimetres: the stack still only ever holds integers. */
static int w_midi_hz(PyreVm *vm) {
    const long *a = py_args(vm, 1);
    if (a[0] < 0 || a[0] > 127) { py_err_v(vm, "MIDI note outside 0..127", a[0]); return 0; }
    double hz = 440.0 * pow(2.0, ((double)a[0] - 69.0) / 12.0);
    return py_push(vm, (long)(hz + 0.5));
}

/* ---------------- score introspection: what turns a music script into a test ---------------- */

static int w_notes(PyreVm *vm) { return py_push(vm, ps_of(vm)->count); }

static int w_score_ms(PyreVm *vm) {
    PyreScore *ps = ps_of(vm);
    long end = 0;
    for (int i = 0; i < ps->count; i++) {
        long e = (long)((double)ps->notes[i].t * 1000.0 + (double)ps->notes[i].dur * 1000.0 + 0.5);
        if (e > end) end = e;
    }
    return py_push(vm, end);
}

static int w_score_clear(PyreVm *vm) { ps_of(vm)->count = 0; return 1; }

static int w_scores(PyreVm *vm) { return py_push(vm, pss_of(vm)->count); }

/* Close this score, open the next. A fresh score restarts from the default envelope and gain on
   purpose: a sting that forgot to set its sound still sounds like the engine's default rather
   than inheriting whatever the previous sting left behind. */
static int w_score_next(PyreVm *vm) {
    PyreScores *s = pss_of(vm);
    if (s->count >= PYRE_SCORES_MAX) { py_err_v(vm, "more than the maximum number of scores", s->count); return 0; }
    s->score[s->count].env  = ADSR_DEFAULT;
    s->score[s->count].gain = 0.45f;
    s->count++;
    return 1;
}

static const struct { const char *name, *sig; int nargs, nrets; PyreWordFn fn; } PYRE_AUDIO_TABLE[] = {
    { "note",       "( t_ms dur_ms voice hz wave -- )",        5, 0, w_note        },
    { "slide",      "( t_ms dur_ms voice hz hz_to wave -- )",  6, 0, w_slide       },
    { "adsr",       "( a_ms d_ms s_milli r_ms -- )",           4, 0, w_adsr        },
    { "gain",       "( milli -- )",                            1, 0, w_gain        },
    { "midi-hz",    "( midi -- hz )",                          1, 1, w_midi_hz     },
    { "notes",      "( -- count )",                            0, 1, w_notes       },
    { "score-ms",   "( -- end_ms )",                           0, 1, w_score_ms    },
    { "score-clear", "( -- )",                                 0, 0, w_score_clear },
    { "scores",     "( -- count )",                            0, 1, w_scores      },
    { "score-next", "( -- )",                                  0, 0, w_score_next  },
};

static void py_reg_audio(PyreVm *vm, PyreScores *scores) {
    /* py_init has already registered the machine (and py_reg_world called it, if there is a
       world table); this call only adds to it. */
    memset(scores, 0, sizeof *scores);
    scores->score[0].env  = ADSR_DEFAULT;
    scores->score[0].gain = 0.45f;
    scores->count = 1;
    vm->ctx2 = scores;

    ps_bind(vm, "sine",     WAVE_SINE);
    ps_bind(vm, "square",   WAVE_SQUARE);
    ps_bind(vm, "sawtooth", WAVE_SAWTOOTH);
    ps_bind(vm, "triangle", WAVE_TRIANGLE);
    ps_bind(vm, "noise",    WAVE_NOISE);

    for (int i = 0; i < (int)(sizeof(PYRE_AUDIO_TABLE) / sizeof(PYRE_AUDIO_TABLE[0])); i++)
        py_reg(vm, PYRE_AUDIO_TABLE[i].name, PYRE_AUDIO_TABLE[i].sig,
               PYRE_AUDIO_TABLE[i].nargs, PYRE_AUDIO_TABLE[i].nrets, PYRE_AUDIO_TABLE[i].fn);
}

#endif /* PYRE_WORDS_AUDIO_H */
