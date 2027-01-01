#ifndef PVR_PLAY_H
#define PVR_PLAY_H
/* pvr_play.h -- realtime playback of the chip synth: a small software mixer feeding one waveOut
 * stream, so game events can overlap the way four hardware voices overlap.
 *
 * The offline half (pvr_audio.h) renders a whole score into a buffer the tool can write to disk.
 * A game cannot use that directly: a hit must sound the frame it lands, three events may fire in
 * one frame, and nothing on the game's side may ever block on the sound card. So here the scores
 * are PRE-RENDERED into clips at load (chip_render, once each), and at runtime a clip trigger is
 * only a mixer tap -- add a playback position to a list, and a mixing pass sums whichever clips
 * are currently playing. That is what real chip channels do, in software, at the cost of a float
 * add per sample per voice.
 *
 * Zero link-time dependencies, deliberately: tcc's lib/ ships kernel32/user32/gdi32/msvcrt and
 * NO winmm.def, so -lwinmm would link on this machine and break a fresh clone -- the exact trap
 * pick_file.h documents for comdlg32. winmm.dll is therefore LoadLibrary'd and the five waveOut
 * entry points resolved by hand, with the few structs they touch declared here (windows.h with
 * WIN32_LEAN_AND_MEAN does not carry them).
 *
 * Playback model: a ring of output buffers queued on the device; the device plays them on its own
 * thread inside winmm, and pvr_play_poll() -- once per game frame -- refills whichever buffers
 * the device has finished. The game never blocks on audio and audio never blocks on the game.
 * 4 x 1024-frame buffers is ~93 ms of lead, more than 5 frames at 60 fps: a hiccup in the game
 * loop costs a glitch, not a stall.
 *
 * If the device will not open -- no sound card, a remote desktop, a machine that dislikes the
 * waveOut shim -- pvr_play_init returns 0 and every entry point degrades to the mixer running
 * unsampled: a silent fighter is still a fighter, and the mixer stays testable headless.
 */

#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>   /* (float)fabs only: fabsf is broken in tcc's math.h, see sfx.c */

#define PVR_PLAY_RATE    44100
#define PVR_PLAY_BLOCK   1024          /* frames per buffer: 23 ms at 44.1 kHz */
#define PVR_PLAY_BUFS    4             /* in flight at all times */
#define PVR_PLAY_CLIPS   16            /* distinct sounds loaded from scripts */
#define PVR_PLAY_STREAMS 8             /* simultaneous sounds; 4 would be a real chip, 8 lets a
                                          KO land while the hit that led to it still rings */

typedef void *Pv_HwaveOut;
#define PV_WAVE_MAPPER   ((unsigned)0xFFFFFFFF)
#define PV_WHDR_DONE     0x00000001

typedef struct {
    unsigned short wFormatTag, nChannels;
    unsigned nSamplesPerSec, nAvgBytesPerSec;
    unsigned short nBlockAlign, wBitsPerSample, cbSize;
} Pv_Waveformatex;

/* The classic WAVEHDR prefix. Modern 32-bit Windows expects more trailing fields, and winmm
   writes them through the pointer, so the struct carries eight spare dwords of padding: the
   prefix is what the calls use, the padding is what keeps a driver from writing past it. */
typedef struct Pv_Wavehdr {
    void *lpData;
    unsigned dwBufferLength, dwBytesRecorded, dwUser, dwFlags, dwLoops;
    struct Pv_Wavehdr *lpNext;
    unsigned reserved;
    unsigned spare[8];
} Pv_Wavehdr;

typedef int (WINAPI *Pv_Fn_open)(Pv_HwaveOut *, unsigned, const Pv_Waveformatex *, size_t, size_t, unsigned);
typedef int (WINAPI *Pv_Fn_write)(Pv_HwaveOut, Pv_Wavehdr *, unsigned);
typedef int (WINAPI *Pv_Fn_prepare)(Pv_HwaveOut, Pv_Wavehdr *, unsigned);
typedef int (WINAPI *Pv_Fn_unprepare)(Pv_HwaveOut, Pv_Wavehdr *, unsigned);
typedef int (WINAPI *Pv_Fn_close)(Pv_HwaveOut);

static struct {
    /* mixer -- always live, device or not */
    struct { short *data; int frames; } clip[PVR_PLAY_CLIPS];
    int n_clips;
    struct { const short *data; int frames, pos; float gain; } stream[PVR_PLAY_STREAMS];
    int n_streams;

    /* device */
    int ok;                            /* waveOut is streaming */
    Pv_HwaveOut hout;
    Pv_Fn_open     f_open;
    Pv_Fn_write    f_write;
    Pv_Fn_prepare  f_prepare;
    Pv_Fn_unprepare f_unprepare;
    Pv_Fn_close    f_close;
    Pv_Wavehdr hdr[PVR_PLAY_BUFS];
    short *pcm[PVR_PLAY_BUFS];
} pp;

/* Sum the live streams into `out` in normalised floats, one shared soft knee so four
   simultaneous sounds distort into each other instead of simply summing into hard digital
   crackle -- the same knee the offline render uses, so a sting sounds the way it sounds on
   disk. Advances every stream; finished ones leave the list. */
static void pvr_play_mix(float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = 0.0f;

    int keep = 0;
    for (int s = 0; s < pp.n_streams; s++) {
        const short *d = pp.stream[s].data;
        int pos = pp.stream[s].pos, n = pp.stream[s].frames;
        float g = pp.stream[s].gain;
        int i = 0;
        for (; i < frames && pos < n; i++, pos++)
            out[i] += (float)((double)d[pos] / 32767.0) * g;
        if (pos < n) {                       /* still going: compact it back into the list */
            pp.stream[keep] = pp.stream[s];
            pp.stream[keep].pos = pos;
            keep++;
        }
    }
    pp.n_streams = keep;

    for (int i = 0; i < frames; i++)
        out[i] = out[i] / (1.0f + (float)fabs((double)out[i]));
}

int pvr_play_init(void) {
    static int tried;
    if (tried) return pp.ok;
    tried = 1;

    HMODULE winmm = LoadLibraryA("winmm.dll");
    if (!winmm) return 0;
    pp.f_open      = (Pv_Fn_open)     GetProcAddress(winmm, "waveOutOpen");
    pp.f_write     = (Pv_Fn_write)    GetProcAddress(winmm, "waveOutWrite");
    pp.f_prepare   = (Pv_Fn_prepare)  GetProcAddress(winmm, "waveOutPrepareHeader");
    pp.f_unprepare = (Pv_Fn_unprepare)GetProcAddress(winmm, "waveOutUnprepareHeader");
    pp.f_close     = (Pv_Fn_close)    GetProcAddress(winmm, "waveOutClose");
    if (!pp.f_open || !pp.f_write || !pp.f_prepare || !pp.f_unprepare || !pp.f_close) return 0;

    Pv_Waveformatex wf;
    wf.wFormatTag = 1;                 /* PCM */
    wf.nChannels = 1;
    wf.nSamplesPerSec = PVR_PLAY_RATE;
    wf.nAvgBytesPerSec = PVR_PLAY_RATE * 2;
    wf.nBlockAlign = 2;
    wf.wBitsPerSample = 16;
    wf.cbSize = 0;

    if (pp.f_open(&pp.hout, PV_WAVE_MAPPER, &wf, 0, 0, 0) != 0) return 0;
    pp.ok = 1;

    for (int b = 0; b < PVR_PLAY_BUFS; b++) {
        pp.pcm[b] = (short *)calloc(PVR_PLAY_BLOCK, sizeof(short));
        memset(&pp.hdr[b], 0, sizeof pp.hdr[b]);
        pp.hdr[b].lpData = pp.pcm[b];
        pp.hdr[b].dwBufferLength = PVR_PLAY_BLOCK * sizeof(short);
        if (pp.f_prepare(pp.hout, &pp.hdr[b], sizeof(Pv_Wavehdr)) != 0) { pp.ok = 0; break; }
        if (pp.f_write(pp.hout, &pp.hdr[b], sizeof(Pv_Wavehdr)) != 0)   { pp.ok = 0; break; }
    }
    return pp.ok;
}

int pvr_play_ready(void) { return pp.ok; }

/* Bake a rendered score into a clip: normalised floats in, int16 out, clip gain applied now so
   a sting can be quiet or loud without touching the mixer. Clips live until the process ends. */
int pvr_play_add_clip(const float *mono, int frames, float gain) {
    if (pp.n_clips >= PVR_PLAY_CLIPS) return -1;
    short *d = (short *)malloc((size_t)frames * sizeof(short));
    if (!d) return -1;
    for (int i = 0; i < frames; i++) {
        float v = mono[i] * gain * 32767.0f;
        if (v >  32000.0f) v =  32000.0f;
        if (v < -32000.0f) v = -32000.0f;
        d[i] = (short)v;
    }
    pp.clip[pp.n_clips].data = d;
    pp.clip[pp.n_clips].frames = frames;
    return pp.n_clips++;
}

/* Start a sound. Free before init and the mixer simply plays to nobody; when the device opens
   later, whatever is mid-play continues into it, which is exactly right for a game that loaded
   its sounds before the audio device answered. */
void pvr_play_play(int clip, float gain) {
    if (clip < 0 || clip >= pp.n_clips) return;
    int s = pp.n_streams < PVR_PLAY_STREAMS ? pp.n_streams++ : 0;  /* at capacity: oldest gives
                                                                      way, like every chip with
                                                                      fixed channels */
    pp.stream[s].data  = pp.clip[clip].data;
    pp.stream[s].frames = pp.clip[clip].frames;
    pp.stream[s].pos   = 0;
    pp.stream[s].gain  = gain;
}

void pvr_play_stop(void) { pp.n_streams = 0; }

/* Once per game frame: hand every finished buffer the next block of mix. */
void pvr_play_poll(void) {
    if (!pp.ok) return;
    static float block[PVR_PLAY_BLOCK];
    for (int b = 0; b < PVR_PLAY_BUFS; b++) {
        if (!(pp.hdr[b].dwFlags & PV_WHDR_DONE)) continue;
        pvr_play_mix(block, PVR_PLAY_BLOCK);
        for (int i = 0; i < PVR_PLAY_BLOCK; i++) {
            float v = block[i] * 32000.0f;
            pp.pcm[b][i] = (short)v;
        }
        pp.hdr[b].dwFlags = 0;
        pp.f_write(pp.hout, &pp.hdr[b], sizeof(Pv_Wavehdr));
    }
}

#endif /* PVR_PLAY_H */
