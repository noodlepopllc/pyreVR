/* pvr_audio.h -- the sound engine: four chip voices rendered to samples, and a WAV writer.
 *
 * The voice model is deliberately 1980s. A SID has three voices and a YM2413 five operators;
 * this has FOUR, and each is one signal generator -- sine, square, sawtooth, triangle, or the
 * 15-bit SID shift register for noise -- through its own attack/decay/sustain/release envelope.
 * That is the whole instrument. No filters, no samples, no effects: the arcade character comes
 * from raw band-less waveforms, hard clipping, and envelopes fast enough to tick like a clock
 * (the "ASDR" of some chip docs; sustain is a LEVEL here, held until the note is released).
 *
 * Like pvr_image.h for pictures, this is header-only and dependency-free, and the v1 use is the
 * same: RENDER OFFLINE. A tool builds a score and writes a .wav (anim does the same for frames
 * with .pcx). Nothing here opens a device or a window; a game that wants live sound later reuses
 * the same voices through a device callback, one render call per audio block.
 *
 * Signal flow, every sample:
 *
 *     generator (phase-accurate oscillator or LFSR) -> ADSR envelope -> voice gain
 *         \--> summed across the four voices -> soft clip -> master gain
 *
 * Oscillators use a 32-bit phase accumulator advanced by a frequency word, exactly like the real
 * chips' wavetables: the pitch is exact in the mean, and the quantisation is the chip's own.
 */

#ifndef PVR_AUDIO_H
#define PVR_AUDIO_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

enum {
    WAVE_SINE = 0,
    WAVE_SQUARE,
    WAVE_SAWTOOTH,
    WAVE_TRIANGLE,
    WAVE_NOISE,
    WAVE_COUNT
};

#define AUDIO_VOICES   4
#define AUDIO_RATE     44100      /* v1 renders offline; the tool and every check assume this */
#define AUDIO_PHASE_1  4294967296.0  /* 2^32: one whole turn of the accumulator */

static const char *pvr_audio_error = "no audio operation performed yet";

/* Envelope spec: attack and decay in seconds, sustain as a LEVEL (0..1) held until the gate
   closes, release in seconds. All four ramps are LINEAR, as on the chips; a pluck is a few
   milliseconds and a pad is a few tenths. */
typedef struct {
    float attack, decay, sustain, release;
} AdsrSpec;

static const AdsrSpec ADSR_DEFAULT = { 0.005f, 0.08f, 0.60f, 0.15f };

/* The envelope as a five-state machine stepped per sample. A closed gate does not silence a
   voice, it releases it: the voice keeps sounding until the release ramp reaches zero. */
enum { ENV_IDLE = 0, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };

typedef struct {
    int   stage;
    float level;
    float a_step, d_step, r_step, sustain;
} Adsr;

static void adsr_load(Adsr *e, const AdsrSpec *spec, int rate) {
    e->a_step = spec->attack  > 0.0f ? 1.0f / (spec->attack  * rate) : 1.0f;
    e->d_step = spec->decay   > 0.0f ? 1.0f / (spec->decay   * rate) : 1.0f;
    e->r_step = spec->release > 0.0f ? 1.0f / (spec->release * rate) : 1.0f;
    e->sustain = spec->sustain;
}

static void adsr_gate(Adsr *e, int on) {
    if (on) { e->stage = ENV_ATTACK; }        /* retrigger restarts from the CURRENT level, like
                                                 a chip voice grabbed by a new note */
    else if (e->stage != ENV_IDLE) { e->stage = ENV_RELEASE; }
}

static float adsr_step(Adsr *e) {
    switch (e->stage) {
        case ENV_ATTACK:
            e->level += e->a_step;
            if (e->level >= 1.0f) { e->level = 1.0f; e->stage = ENV_DECAY; }
            break;
        case ENV_DECAY:
            e->level -= e->d_step;
            if (e->level <= e->sustain) { e->level = e->sustain; e->stage = ENV_SUSTAIN; }
            break;
        case ENV_SUSTAIN:
            e->level = e->sustain;
            break;
        case ENV_RELEASE:
            e->level -= e->r_step;
            if (e->level <= 0.0f) { e->level = 0.0f; e->stage = ENV_IDLE; }
            break;
        default:
            e->level = 0.0f;
            break;
    }
    return e->level;
}

/* One signal generator. The phase accumulator wraps at 2^32 for free with unsigned arithmetic.
   Noise is the SID 6581's 15-bit shift register (the canonical taps), clocked once per sample;
   real chips clock it slower for a duller hiss, which a game can imitate by holding samples. */
typedef struct {
    uint32_t phase;
    uint32_t step;
    uint32_t lfsr;
    float    noise_hold;   /* the LFSR value the noise wave is holding between clocks */
    int      wave;
    float    duty;         /* square only */
} Generator;

static void gen_init(Generator *g, int wave) {
    memset(g, 0, sizeof *g);
    g->wave = wave;
    g->duty = 0.5f;
    g->lfsr = 0x7ACE;   /* any nonzero seed */
    /* Clock the register once so a noise voice opens on a value, not on silence. */
    int fb = (int)((g->lfsr & 1u) ^ ((g->lfsr >> 14) & 1u));
    g->lfsr = (g->lfsr >> 1) | ((uint32_t)fb << 14);
    g->noise_hold = ((float)(g->lfsr & 0xFF) - 127.5f) * (1.0f / 127.5f);
}

static void gen_set_hz(Generator *g, float hz, int rate) {
    if (hz > 0.49f * rate) hz = 0.49f * rate;   /* never at or past Nyquist */
    g->step = (uint32_t)((double)hz * AUDIO_PHASE_1 / (double)rate);
}

static float gen_sample(Generator *g) {
    uint32_t prev = g->phase;
    g->phase += g->step;
    int wrapped = g->phase < prev;   /* a whole turn happened this sample */
    /* 24 bits of phase is plenty to shape a wave from and keeps the float exactly one turn wide. */
    float p = (float)(uint64_t)(g->phase >> 8) * (1.0f / 16777216.0f);

    switch (g->wave) {
        case WAVE_SINE:     return (float)sin(6.283185307179586 * (double)p);
        case WAVE_SQUARE:   return p < g->duty ? 1.0f : -1.0f;
        case WAVE_SAWTOOTH: return 1.0f - 2.0f * p;
        case WAVE_TRIANGLE: return p < 0.5f ? 4.0f * p - 1.0f : 3.0f - 4.0f * p;
        default: {
            /* The frequency of a noise voice is its CLOCK RATE: the SID noise source advances on
               its own period, not per sample, which is why low settings rumble and high ones
               hiss. The value is held between clocks -- a sample-and-hold, chip-honest. */
            if (wrapped) {
                /* SID 6581: new bit is the XOR of taps 0 and 14, shifted back in at 14. */
                int fb = (int)((g->lfsr & 1u) ^ ((g->lfsr >> 14) & 1u));
                g->lfsr = (g->lfsr >> 1) | ((uint32_t)fb << 14);
                /* Several bits, not just one, so the "wave" is not a plain ±1 square noise. */
                g->noise_hold = ((float)(g->lfsr & 0xFF) - 127.5f) * (1.0f / 127.5f);
            }
            return g->noise_hold;
        }
    }
}

typedef struct {
    Generator gen;
    Adsr      env;
    float     gain;
    /* Glide: step interpolates from step0 to step1 over glide_left samples. 0 leaves the pitch
       fixed. Arcade effects (coin-up, laser, jump) are mostly this one trick. */
    double    step0, step1;
    long      glide_left, glide_total;
} Voice;

typedef struct {
    Voice voice[AUDIO_VOICES];
    float master;
} Chip;

static void chip_init(Chip *c) {
    memset(c, 0, sizeof *c);
    /* Unity would leave the output politely 7 dB under full scale; 1.8 pushes chords into the
       shaper's knee, which is the strained, busy sound an arcade cabinet actually had. */
    c->master = 1.8f;
    for (int i = 0; i < AUDIO_VOICES; i++) {
        gen_init(&c->voice[i].gen, WAVE_SQUARE);
        c->voice[i].gain = 0.25f;   /* four full voices land at unity, before the soft clip */
    }
}

/* Four voices summing straight onto each other is exactly why the output needs shaping: a bare
   clamp on a chord of squares crackles at every zero crossing. x/(1+|x|) is smooth, costs one
   divide, and caps the sum below unity without a hard edge. */
static float chip_shape(float x) { return x / (1.0f + (x < 0.0f ? -x : x)); }

static void chip_note(Chip *c, int v, int wave, float hz, float glide_hz,
                      float gain, const AdsrSpec *env, int rate) {
    Voice *vc = &c->voice[v];
    gen_init(&vc->gen, wave);
    gen_set_hz(&vc->gen, hz, rate);
    vc->step0 = vc->gen.step;
    vc->step1 = (glide_hz > 0.0f) ? (double)((uint32_t)(glide_hz * AUDIO_PHASE_1 / rate))
                                  : vc->gen.step;
    vc->glide_total = vc->glide_left = 0;   /* set by chip_play_notes when a score says for how long */
    if (gain >= 0.0f) vc->gain = gain;
    adsr_load(&vc->env, env, rate);
    adsr_gate(&vc->env, 1);
}

static void chip_release(Chip *c, int v) { adsr_gate(&c->voice[v].env, 0); }

/* A score: notes with start and length in seconds. t ordering is not required; chip_render
   sorts event lists of its own. hz_to 0 means "no glide". */
typedef struct {
    float      t, dur;
    int        voice;
    int        wave;
    float      hz, hz_to;
    float      gain;        /* < 0 keeps the voice's current gain */
    AdsrSpec   env;
} ChipNote;

#define NOTE(v, w, t0, len, freq, g, spec) \
    { (t0), (len), (v), (w), (freq), 0.0f, (g), (spec) }

/* ------------------------------------------------------------------ *
 * score rendering
 * ------------------------------------------------------------------ */

typedef struct { float t; int n; int on; } Event;

static int event_cmp(const void *a, const void *b) {
    const Event *x = (const Event *)a, *y = (const Event *)b;
    if (x->t != y->t) return (x->t > y->t) - (x->t < y->t);
    /* A legato melody puts a voice's OFF and the next note's ON on the same instant. Off first:
       reversed, the ON would grab the voice and the OFF would release it again in the same sample. */
    return x->on - y->on;
}

static int chip_render(Chip *c, const ChipNote *notes, int count,
                       float *out, int frames, int rate) {
    Event *ev = (Event *)malloc(sizeof(Event) * 2 * (size_t)count);
    if (!ev) { pvr_audio_error = "out of memory for the event list"; return 0; }

    for (int i = 0; i < count; i++) {
        ev[2 * i]     = (Event){ notes[i].t, i, 1 };
        ev[2 * i + 1] = (Event){ notes[i].t + notes[i].dur, i, 0 };
    }
    qsort(ev, 2 * (size_t)count, sizeof(Event), event_cmp);

    int next = 0;
    for (int n = 0; n < frames; n++) {
        while (next < 2 * count && (double)ev[next].t * rate <= n) {
            const Event *e = &ev[next++];
            const ChipNote *nt = &notes[e->n];
            if (e->on) {
                chip_note(c, nt->voice, nt->wave, nt->hz, nt->hz_to, nt->gain, &nt->env, rate);
                if (nt->hz_to > 0.0f && nt->dur > 0.0f) {
                    Voice *vc = &c->voice[nt->voice];
                    vc->glide_total = vc->glide_left = (long)(nt->dur * rate);
                }
            } else {
                chip_release(c, nt->voice);
            }
        }

        float mix = 0.0f;
        for (int v = 0; v < AUDIO_VOICES; v++) {
            Voice *vc = &c->voice[v];
            if (vc->env.stage == ENV_IDLE) continue;
            if (vc->glide_left > 0) {
                double k = (double)(vc->glide_total - vc->glide_left) / (double)vc->glide_total;
                vc->gen.step = (uint32_t)(vc->step0 + (vc->step1 - vc->step0) * k);
                vc->glide_left--;
            }
            mix += gen_sample(&vc->gen) * adsr_step(&vc->env) * vc->gain;
        }
        /* Master drives INTO the shaper, not after it: before, the shaper still guarantees the
           bound, and pushing a chord into the knee is exactly the arcade strain we want. After,
           the master could push past the wav's own clamp and clip hard. */
        out[n] = chip_shape(mix * c->master);
    }
    free(ev);
    return 1;
}

/* ------------------------------------------------------------------ *
 * helpers: pitch and the WAV container
 * ------------------------------------------------------------------ */

static float note_hz(int midi) { return (float)(440.0 * pow(2.0, ((double)midi - 69.0) / 12.0)); }

static void put_le32(FILE *f, unsigned v) {
    fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f);
    fputc((v >> 16) & 0xFF, f); fputc((v >> 24) & 0xFF, f);
}
static void put_le16(FILE *f, unsigned v) {
    fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f);
}

/* 16-bit PCM mono. Windows plays .wav natively -- the one artifact format here that needs no
   viewer (unlike the PCX that anim writes), so sfx output is double-click listenable. */
static int wav_write(const char *path, const float *samples, int count, int rate) {
    FILE *f = fopen(path, "wb");
    if (!f) { pvr_audio_error = "cannot open the wav for writing"; return 0; }

    int data = count * 2;
    fputs("RIFF", f); put_le32(f, 36 + (unsigned)data);
    fputs("WAVEfmt ", f); put_le32(f, 16);
    put_le16(f, 1);                          /* PCM */
    put_le16(f, 1);                          /* mono */
    put_le32(f, (unsigned)rate);
    put_le32(f, (unsigned)rate * 2u);        /* bytes per second */
    put_le16(f, 2);                          /* bytes per frame */
    put_le16(f, 16);                         /* bits */
    fputs("data", f); put_le32(f, (unsigned)data);

    for (int i = 0; i < count; i++) {
        float s = samples[i];
        if (s >  0.999f) s =  0.999f;
        if (s < -0.999f) s = -0.999f;
        put_le16(f, (unsigned)(short)(s * 32767.0f));   /* two's complement, low 16 bits */
    }
    fclose(f);
    return 1;
}

#endif /* PVR_AUDIO_H */
