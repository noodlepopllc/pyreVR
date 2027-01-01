#ifndef FIGHTER_H
#define FIGHTER_H
/* fighter.h -- the types and entry points shared by the files that make up the fighter game.
 *
 * The game lives in examples/fighter/ as several small files instead of one large one:
 *   fighter_main.c     the window, the frame loop, and the round/match state machine
 *   fighter_sim.c      one fighter's body: clip playback, poses, gravity, jumping
 *   fighter_combat.c   two fighters touching: pushbox, hitboxes, and when a round is over
 *   fighter_ai.c       the CPU fighter's brain
 *   fighter_stage.c    the voxel arena it fights in
 *   fighter_render.c   everything painted on top of the 3D scene (bars, banner, timer)
 *
 * This header is the only thing they share besides the engine. A file may call another file's
 * functions listed here, but it never reaches into another file's private state -- so the bodies
 * stay small and each one can be read on its own. The engine headers are pulled in by bare name and
 * found through the build's -Isrc, which is what lets a game outside src/ still use the engine.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "pvr_engine.h"
#include "mannequin.h"
#include "humanoid_data.h"
#include "asset_io.h"
#include "voxel_world.h"
#include "fighter_sfx.h"   /* the game's sounds: a script makes them, sfx_play fires them */

/* Match rules. Best of three: the first fighter to reach ROUNDS_TO_WIN round wins takes the match. */
#define ROUNDS_TO_WIN   2
#define ROUND_SECONDS   60.0f

enum { STATE_IDLE = 0, STATE_CLIP = 1, STATE_BLOCK = 2 };

typedef struct {
    Mannequin    body;
    int          state;
    int          hp;
    float        vel_x;
    float        vel_y;
    int          grounded;
    float        idle_phase;
    float        flash_timer;

    TimelineKey  clip[MAX_TIMELINE_KEYS];
    int          clip_len;
    int          clip_seg;
    float        clip_timer;
    int          has_hit_this_swing;

    /* Transitions are rate-limited from the live pose by mannequin_step_constrained, which needs no
       start-pose snapshot; blend_timer is only a stuck-blend watchdog. */
    int          blending_in;
    float        blend_timer;
} Fighter;

/* The whole match, in one place. fighter_main advances it every frame; the other files only ever act
   on the two fighters and never read this. banner_a is the big line on screen, banner_b the small one. */
enum { GS_TITLE = 0, GS_ROUND_INTRO, GS_FIGHT, GS_ROUND_END, GS_MATCH_OVER };

typedef struct {
    int          state;
    int          round;
    int          wins_p1;
    int          wins_p2;
    int          match_winner;      /* 1 player, 2 CPU, 0 undecided */
    int          last_result;       /* the ROUND_* code that ended the previous round */
    float        timer;             /* round countdown, seconds */
    float        state_timer;       /* time spent in the current non-fight state */
    const char  *banner_a;
    const char  *banner_b;
} Game;

/* Asset locations, resolved once at startup so nothing is hardcoded (see asset_io.h). */
extern char g_path_char[PYRE_PATH_MAX];
extern char g_path_clip[PYRE_PATH_MAX];
extern char g_path_level[PYRE_PATH_MAX];
extern char g_path_sfx[PYRE_PATH_MAX];
void resolve_asset_paths(void);

/* fighter_sim.c */
void fighter_init(Fighter *f, Vec3 pos, float yaw, int is_p2);
void fighter_reset(Fighter *f, Vec3 pos, float yaw);   /* back to a clean idle at a round start */
void fighter_trigger_attack(Fighter *f);
void fighter_set_block(Fighter *f, int want_block);
void fighter_update(Fighter *f, const VoxelWorld *vw, float dt, float hitstop_timer);
void fighter_hold_idle(Fighter *f);                    /* pose at idle without simulating, for menus */

/* fighter_ai.c */
void fighter_ai(Fighter *me, const Fighter *foe, float dt);

/* fighter_combat.c */
void combat_frame(Fighter *p1, Fighter *p2, float *hitstop_timer, const char **status_msg);
enum { ROUND_GO = 0, ROUND_P1, ROUND_P2, ROUND_DRAW };
int  round_end_check(const Fighter *p1, const Fighter *p2, float floor_y, float time_left,
                     const char **reason);

/* fighter_stage.c */
void build_fallback_arena(VoxelWorld *vw);

/* fighter_render.c */
void render_hud_bars(uint32_t *fb, int p1_hp, int p2_hp, int wins_p1, int wins_p2);
void render_banner(HDC dc, const Game *g);   /* title / round / result / timer text, drawn to the mem DC */

#endif /* FIGHTER_H */
