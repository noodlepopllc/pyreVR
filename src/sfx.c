/* sfx.c -- console chip-tune tool: renders scores and arcade sound effects to .wav files.
 *
 * This is the audio sibling of anim.c: anim turns a character and a clip into a .pcx, this turns
 * a score into a .wav with the four voices of pvr_audio.h. Everything is offline and deterministic
 * — the same command always writes the same bytes — so a rendered sting can be listened to,
 * checked into a bug report, or diffed by ear between changes to the synth.
 *
 * `demo` is the self-test: a waveform tour (triangle, sine, sawtooth, square, noise, one after
 * the other so each is judged alone), four classic arcade SFX, and a four-voice jingle that
 * plays all voices at once. Peaks are printed per segment; a synth regression that silences or
 * slams a voice shows up there without anyone having to listen.
 *
 * `tone` is the envelope probe: one note, one voice, every ADSR number on the command line. When
 * a decay "sounds wrong", it is much faster to render 140 ms of square at 440 Hz than to hunt
 * through a song for it.
 *
 * Unlike the PCX that anim writes, Windows plays .wav natively — output is double-click listenable.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pvr_audio.h"
#include "str_build.h"

/* Envelope presets, shaped for their job. Everything here is chip-fast: the arcade sound is an
   envelope that is mostly finished before a 60 Hz frame is over. */
static const AdsrSpec ENV_PLUCK = { 0.004f, 0.11f, 0.30f, 0.10f };
static const AdsrSpec ENV_BLIP  = { 0.001f, 0.03f, 0.00f, 0.03f };
static const AdsrSpec ENV_TOUR  = { 0.006f, 0.10f, 0.70f, 0.14f };
static const AdsrSpec ENV_JET   = { 0.002f, 0.06f, 0.45f, 0.08f };
static const AdsrSpec ENV_BOOM  = { 0.003f, 0.28f, 0.12f, 0.30f };
static const AdsrSpec ENV_BASS  = { 0.004f, 0.18f, 0.50f, 0.12f };
static const AdsrSpec ENV_PAD   = { 0.25f,  0.30f, 0.80f, 0.40f };
static const AdsrSpec ENV_HAT   = { 0.001f, 0.03f, 0.00f, 0.02f };
static const AdsrSpec ENV_LEAD  = { 0.003f, 0.07f, 0.55f, 0.06f };

#define SCORE_MAX 256

typedef struct {
    ChipNote n[SCORE_MAX];
    int      count;
} Score;

static void add(Score *s, ChipNote x) {
    if (s->count < SCORE_MAX) s->n[s->count++] = x;
    else fprintf(stderr, "sfx: score overflowed at %d notes\n", SCORE_MAX);
}

static void usage(const char *argv0) {
    fprintf(stderr, "usage: %s demo [out.wav]\n", argv0);
    fprintf(stderr, "       %s tone [--wave sine|square|saw|tri|noise] [--hz N] [--hz-to N]\n", argv0);
    fprintf(stderr, "            [--secs N] [--a S] [--d S] [--s L] [--r S] [--out f.wav]\n");
}

/* ------------------------------------------------------------------ *
 * the demo score
 * ------------------------------------------------------------------ */

/* Segment starts in seconds; peaks are reported per segment so a regression localises itself. */
#define TOUR_END   3.3
#define SFX_END    6.2
#define DEMO_SECS 11.5

static void demo_score(Score *s) {
    /* 1. Waveform tour: one voice, five shapes, the note is A3 so the timbre is the only variable.
       For a noise voice hz is the LFSR clock rate, so it gets a rate instead of a pitch. */
    static const int tour_wave[5] = { WAVE_TRIANGLE, WAVE_SINE, WAVE_SAWTOOTH, WAVE_SQUARE, WAVE_NOISE };
    for (int i = 0; i < 5; i++) {
        ChipNote x = NOTE(0, tour_wave[i], 0.10f + 0.62f * i, 0.5f,
                          tour_wave[i] == WAVE_NOISE ? 9000.0f : note_hz(57), 0.40f, ENV_TOUR);
        add(s, x);
    }

    /* 2. Menu SFX: coin (two square blips, the arcade answer to a doorbell), jump (square up),
       laser (saw down), explosion (noise closing down over a saw rumble). */
    add(s, (ChipNote)NOTE(0, WAVE_SQUARE, 3.40f, 0.07f, note_hz(83), 0.45f, ENV_BLIP));
    add(s, (ChipNote)NOTE(0, WAVE_SQUARE, 3.50f, 0.14f, note_hz(88), 0.45f, ENV_BLIP));

    ChipNote jump = NOTE(1, WAVE_SQUARE, 3.90f, 0.22f, 280.0f, 0.40f, ENV_JET);
    jump.hz_to = 900.0f;
    add(s, jump);

    ChipNote laser = NOTE(2, WAVE_SAWTOOTH, 4.35f, 0.35f, 1400.0f, 0.35f, ENV_JET);
    laser.hz_to = 120.0f;
    add(s, laser);

    ChipNote boom = NOTE(3, WAVE_NOISE, 4.90f, 0.70f, 7000.0f, 0.50f, ENV_BOOM);
    boom.hz_to = 200.0f;
    add(s, boom);
    ChipNote rumble = NOTE(0, WAVE_SAWTOOTH, 4.90f, 0.70f, 80.0f, 0.35f, ENV_BOOM);
    rumble.hz_to = 35.0f;
    add(s, rumble);

    /* 3. Attract-mode jingle: all four voices at once for the first time — triangle bass, square
       lead in eighth notes, a sawtooth pad holding each chord's third, noise hats on the eighths.
       C G Am F, the four chords the entire genre is built on. */
    const float t0 = 6.2f, beat = 0.45f;
    static const int bass_midi[4] = { 36, 43, 33, 41 };
    static const int pad_midi[4]  = { 64, 59, 60, 57 };
    static const int lead_midi[4][4] = {
        { 76, 79, 76, 79 }, { 79, 83, 79, 74 }, { 81, 84, 81, 76 }, { 77, 81, 84, 81 }
    };
    for (int c = 0; c < 4; c++) {
        float tc = t0 + 2.0f * beat * c;
        add(s, (ChipNote)NOTE(0, WAVE_TRIANGLE, tc, 2.0f * beat - 0.02f, note_hz(bass_midi[c]), 0.45f, ENV_BASS));
        add(s, (ChipNote)NOTE(2, WAVE_SAWTOOTH, tc, 2.0f * beat - 0.02f, note_hz(pad_midi[c]), 0.14f, ENV_PAD));
        for (int e = 0; e < 4; e++) {
            float te = tc + beat * 0.5f * e;
            add(s, (ChipNote)NOTE(1, WAVE_SQUARE, te, beat * 0.5f - 0.02f, note_hz(lead_midi[c][e]), 0.30f, ENV_LEAD));
            add(s, (ChipNote)NOTE(3, WAVE_NOISE, te, 0.03f, 14000.0f, 0.10f, ENV_HAT));
        }
    }
    add(s, (ChipNote)NOTE(1, WAVE_SQUARE, t0 + 8.0f * beat, 1.8f * beat, note_hz(88), 0.32f, ENV_LEAD));
}

/* ------------------------------------------------------------------ *
 * rendering and reporting
 * ------------------------------------------------------------------ */

/* Peak of a range in thousandths of full scale. An int, so it survives the printf rules and reads
   like a VU number. A segment peaking at 0 is silent; over 980 is slamming the soft clip. */
static int peak_milli(const float *buf, int a, int b) {
    int m = 0;
    for (int i = a; i < b; i++) {
        /* (float)fabs, never fabsf: this tcc build fails to compile the fabsf inline in its own
           math.h (an x87 asm constraint the compiler does not implement). The double version has
           always been the house style for the same reason. */
        int v = (int)(fabs((double)buf[i]) * 1000.0);
        if (v > m) m = v;
    }
    return m;
}

static void report(const char *path, const float *buf, int frames) {
    char line[256];
    char *p = line;
    p = puts_(p, "wrote %s\n  ", path);
    p = puti(p, "%d frames, ", frames);
    p = puti(p, "%d ms, peak ", frames * 1000 / AUDIO_RATE);   /* ms before frames/rate truncates */
    p = puti(p, "%d/1000\n", peak_milli(buf, 0, frames));
    *p = 0;
    fputs(line, stdout);
}

/* Render and write, or explain. Returns 0 on success. segments=1 adds the demo's per-segment
   peak table, whose ranges assume the full demo length -- never scan them on a shorter render. */
static int render_wav(const char *path, Score *s, double seconds, int segments) {
    int frames = (int)(seconds * AUDIO_RATE);
    float *buf = (float *)malloc((size_t)frames * sizeof(float));
    if (!buf) { fputs("sfx: out of memory for the render buffer\n", stderr); return 1; }

    Chip chip;
    chip_init(&chip);
    if (!chip_render(&chip, s->n, s->count, buf, frames, AUDIO_RATE)) {
        fprintf(stderr, "sfx: %s\n", pvr_audio_error);
        free(buf);
        return 1;
    }
    if (!wav_write(path, buf, frames, AUDIO_RATE)) {
        fprintf(stderr, "sfx: %s\n", pvr_audio_error);
        free(buf);
        return 1;
    }

    report(path, buf, frames);
    if (segments) {
        char line[256], *p = line;
        p = puti(p, "  tour %d/1000   ", peak_milli(buf, 0, (int)(TOUR_END * AUDIO_RATE)));
        p = puti(p, "sfx %d/1000   ", peak_milli(buf, (int)(TOUR_END * AUDIO_RATE), (int)(SFX_END * AUDIO_RATE)));
        p = puti(p, "jingle %d/1000\n", peak_milli(buf, (int)(SFX_END * AUDIO_RATE), frames));
        *p = 0;
        fputs(line, stdout);
    }
    free(buf);
    return 0;
}

static int cmd_demo(int argc, char **argv) {
    const char *out = (argc > 2) ? argv[2] : "sfx_demo.wav";
    Score s;
    s.count = 0;
    demo_score(&s);
    return render_wav(out, &s, DEMO_SECS, 1);
}

static int cmd_tone(int argc, char **argv) {
    int wave = WAVE_SQUARE;
    float hz = 440.0f, hz_to = 0.0f, secs = 0.6f;
    AdsrSpec env = ADSR_DEFAULT;
    const char *out = "sfx_tone.wav";

    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        #define NEXT(v) do { if (++i < argc) v = (float)atof(argv[i]); } while (0)
        if      (!strcmp(a, "--wave"))  { if (++i < argc) {
                const char *w = argv[i];
                wave = !strcmp(w, "sine") ? WAVE_SINE
                     : !strcmp(w, "saw") || !strcmp(w, "sawtooth") ? WAVE_SAWTOOTH
                     : !strcmp(w, "tri") || !strcmp(w, "triangle") ? WAVE_TRIANGLE
                     : !strcmp(w, "noise") ? WAVE_NOISE
                     : WAVE_SQUARE;
            } }
        else if (!strcmp(a, "--hz"))    NEXT(hz);
        else if (!strcmp(a, "--hz-to")) NEXT(hz_to);
        else if (!strcmp(a, "--secs"))  NEXT(secs);
        else if (!strcmp(a, "--a"))     NEXT(env.attack);
        else if (!strcmp(a, "--d"))     NEXT(env.decay);
        else if (!strcmp(a, "--s"))     NEXT(env.sustain);
        else if (!strcmp(a, "--r"))     NEXT(env.release);
        else if (!strcmp(a, "--out") || !strcmp(a, "-o")) { if (++i < argc) out = argv[i]; }
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(argv[0]); return 0; }
        else { fprintf(stderr, "sfx: unknown option '%s'\n", a); usage(argv[0]); return 1; }
        #undef NEXT
    }

    Score s;
    s.count = 0;
    ChipNote x = NOTE(0, wave, 0.0f, secs, hz, 0.50f, env);
    x.hz_to = hz_to;
    add(&s, x);

    /* Print the recipe in integers: hz, and the envelope in milliseconds plus sustain milliLEVEL.
       A failed render then has its exact input in the scrollback. */
    char line[256], *p = line;
    p = putii(p, "tone: wave %d, %d Hz", wave, (int)hz);
    p = puti(p, " -> %d Hz, ", (int)(hz_to > 0.0f ? hz_to : hz));
    p = putii(p, "a %d ms d %d ms\n", (int)(env.attack * 1000), (int)(env.decay * 1000));
    p = putii(p, "s %d/1000 r %d ms\n", (int)(env.sustain * 1000), (int)(env.release * 1000));
    *p = 0;
    fputs(line, stdout);

    return render_wav(out, &s, secs + env.release + 0.4, 0);
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "demo")) return cmd_demo(argc, argv);
    if (argc > 1 && !strcmp(argv[1], "tone")) return cmd_tone(argc, argv);
    usage(argv[0]);
    return 1;
}
