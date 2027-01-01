#ifndef PYRE_WORDS_SCENE_H
#define PYRE_WORDS_SCENE_H
/* pyre_words_scene.h -- the timeline word table: `at` blocks that SCHEDULE statements on the
 * host's clock.
 *
 * A script makes no decisions -- that is the design, not a limitation: there are no branches,
 * no loops and no variables, so a script is a statement list, and this table turns that list
 * into what it most naturally is -- a cue sheet. `at 2000 ... end` records "these statements,
 * at two seconds"; the HOST owns the clock, and when the clock reaches a cue the host performs
 * it by calling the same engine functions the editors' keys call. The script never runs again
 * after interpretation, never observes anything, and cannot branch: every WHEN is the host's,
 * every WHAT is the script's, and the sync point is the one clock in the process.
 *
 * Like every table this one names no format and decides no output. A cue references a .char or
 * .anim by path exactly as the document words do -- extension selects the handler, and the
 * loader is the one the GUI editors use, so a scene and an editor agree by construction. Sound
 * cues name a score INDEX, the same contract fighter_sfx.h's enum makes; what "play it" means
 * (a sound card, a mixer, silence) is the host's, like --wav's. Layer cues name an image file
 * and a LAYER -- the engine's own background (behind the 3D) or overlay (in front of it) -- and
 * reach it with pvr_stretch, the engine's own blit.
 *
 * Units, same namespaces, never mixed: milliseconds for the clock, millimetres for the stage,
 * milliradians for facing -- declared in every signature, un-scaled inside.
 */

#include "pyre_vm.h"
#include "pyre_words_world.h"
#include "pyre_words_audio.h"
#include "voxel_world.h"
#include "mannequin.h"
#include "asset_io.h"
#include "pvr_image.h"
#include "pvr_engine.h"
#include "anim_studio.h"     /* anim_ease: a cue's clip must play with the editors' easing, not a copy */

#define SCENE_MAX_ENTITIES 8
#define SCENE_MAX_CUES   256
#define SCENE_MAX_CLIPS   16
#define SCENE_MAX_IMAGES  16
#define SCENE_LAYER_BACK  0
#define SCENE_LAYER_FRONT 1

enum { CUE_WORLD, CUE_CHAR, CUE_MOVE, CUE_TURN, CUE_PLAY, CUE_CLIP, CUE_SFX, CUE_IMAGE, CUE_CAMERA, CUE_PLACE };

/* A clip, loaded whole at interpretation time -- the same reader the document words call -- so
   a play cue during playback only does maths: which segment, how far, eased how. */
typedef struct {
    TimelineKey keys[MAX_TIMELINE_KEYS];
    int    key_count;
    float  cycle;                      /* sum of durations, exactly as anim_doc_open computes it */
} SceneClip;

typedef struct {
    Mannequin body;
    int   clip_idx;                    /* -1 = standing rig, no clip */
    int   loop;                        /* play = round loop; clip = once, holding the last pose */
    int   start_ms;                    /* the clock, at the moment the play/clip cue fired */
    int   fired;                       /* 1 once its char cue has happened -- the body is on stage */
} SceneEntity;

typedef struct {
    int   kind;
    int   t;                           /* the block's time, stamped by the dispatcher */
    int   line;                        /* so a failure during playback names the script line */
    long  a[8];                        /* postfix args as written; a negative value may be a string handle */
} SceneCue;

typedef struct {
    PyreVm     *vm;
    PyreWorld  *world;                 /* the world table's state -- cues edit THE level, not a copy */
    PyreScores *scores;                /* the audio table's state -- `sfx N` means score N */

    SceneCue cues[SCENE_MAX_CUES];
    int cue_count, cue_next;           /* cue_next: how many the clock has fired */
    int chars_seen;                    /* entity ids are assigned in char-cue order: the first
                                          `char` in the script is entity 0 at every instant */

    float cam[5];                      /* the camera the clock last set -- mm and mrad, kept
                                          scaled exactly as the word received them */

    SceneEntity ent[SCENE_MAX_ENTITIES];
    int ent_count;

    SceneClip clips[SCENE_MAX_CLIPS];
    char clip_src[SCENE_MAX_CLIPS][PYRE_PATH_MAX];
    int clip_count;                    /* .anim paths are deduplicated: one clip, many play cues */

    PvrImage img[SCENE_MAX_IMAGES];
    int img_loaded[SCENE_MAX_IMAGES];  /* images are read when their cue fires, not before */
    int img_count;
    int layer_img[2];                  /* per layer: image slot +1, 0 = nothing placed */
    int layer_x[2], layer_y[2], layer_w[2], layer_h[2];
    int layer_key[2];                  /* colorkey; -1 writes every pixel */

    void (*on_sound)(PyreVm *vm, int score, int now_ms, void *user);   /* the host's idea of a
                                          sound card; NULL = cues pass in silence */
    void *sound_user;
} PyreScene;

static PyreScene *scene_of(PyreVm *vm) { return (PyreScene *)vm->ctx4; }

/* One gate for every cue word: are we inside an at-block at all. A cue executed outside a
   block means a host registered this table but nothing ever starts a timeline -- a wiring bug,
   said as one rather than as cues that quietly never happened. */
static int cue_here(PyreVm *vm) {
    if (!vm->cue_mode) { py_err(vm, "a cue is a scheduled statement -- write it inside `at <t_ms> ... end`"); return 0; }
    if (!scene_of(vm)) { py_err(vm, "no scene state is registered for cues"); return 0; }
    return 1;
}

static int scene_add_cue(PyreVm *vm, int kind, const long *a, int n) {
    PyreScene *sc = scene_of(vm);
    if (sc->cue_count >= SCENE_MAX_CUES) { py_err_v(vm, "too many cues in one scene", sc->cue_count); return 0; }
    SceneCue *c = &sc->cues[sc->cue_count++];
    c->kind = kind;
    c->t = vm->cue_floor;
    c->line = vm->line;
    for (int i = 0; i < n; i++) c->a[i] = a[i];
    for (int i = n; i < 8; i++) c->a[i] = 0;
    return 1;
}

/* ------------------------------------------------------------------ the cues, as recorded -- */

/* `at <t_ms>` opens a block: from here to `end`, statements are scheduled rather than run. The
   ordering rule is checked here, once, because it belongs to the clock and not to any cue: a
   scene script reads top to bottom as one timeline and never rewinds. A cue written for a time
   already passed is not a race to win -- a script decides nothing, remember -- it is the author
   putting a statement in the wrong place, so it is an error with a line number. */
static int w_at(PyreVm *vm) {
    const long *a = py_args(vm, 1);
    if (vm->cue_mode) { py_err(vm, "at-blocks do not nest"); return 0; }
    if (a[0] < 0) { py_err_v(vm, "at: the clock runs forward from the start; time is milliseconds", a[0]); return 0; }
    if (a[0] < vm->cue_min) {
        py_err_v(vm, "at: the scene is already at or past this time -- a scene is written in time order, it decides nothing", a[0]);
        return 0;
    }
    vm->cue_mode = 1;
    vm->cue_floor = (int)a[0];
    vm->cue_min = (int)a[0];
    return 1;
}

/* A world cue loads .world into THE world the build words edit. Outside a block the same word
   is just that load -- "one script, half now, half on the clock" is one sentence in two
   tenses, and both tenses mean exactly one thing here. */
static int cue_world_do(PyreVm *vm) {
    const long *a = py_args(vm, 1);
    const char *path = py_str(vm, a[0]);
    if (!path) { py_err_v(vm, "world: not a string literal on the stack", a[0]); return 0; }
    if (!load_voxel_level_txt(path, &scene_of(vm)->world->world)) {
        py_err_tok(vm, "could not read a level", path);
        return 0;
    }
    return 1;
}
static int cue_world(PyreVm *vm, int t) { (void)t; return cue_here(vm) && cue_world_do(vm); }
static int w_world(PyreVm *vm) { return scene_of(vm) ? cue_world_do(vm) : (py_err(vm, "no scene state registered"), 0); }

/* A character cue places a body. The rig is read NOW, at interpretation -- the same
   load_character_txt the document words call -- so a missing or malformed file fails the
   script at its line and playback never discovers it cannot act. The id left on the stack is
   the entity's number, which is also the order of char cues, at every instant.

   What the two tenses differ about is only WHEN the body reaches the stage. This used to be the
   same nothing in both: the rig was loaded, `fired` was left 0, and scene_render, which draws
   exactly the bodies that have arrived, drew none of them -- so a scene with a fighter in it
   rendered an empty stage and a stable fingerprint to prove nothing at all. Loading a rig is
   not placing a body, and the two lines below are what makes them the same claim. */
static int cue_char_do(PyreVm *vm) {
    PyreScene *sc = scene_of(vm);
    const long *a = py_args(vm, 1);
    const char *path = py_str(vm, a[0]);
    if (!path) { py_err_v(vm, "char: not a string literal on the stack", a[0]); return 0; }
    if (sc->ent_count >= SCENE_MAX_ENTITIES) { py_err_v(vm, "too many characters in one scene", sc->ent_count); return 0; }

    SceneEntity *e = &sc->ent[sc->ent_count];
    memset(e, 0, sizeof *e);
    e->clip_idx = -1;
    if (!load_character_txt(path, &e->body, (Vec3){ 0.0f, 0.0f, 0.0f }, 0.0f)) {
        py_err_tok(vm, "could not read a character rig", path);
        return 0;
    }
    sc->chars_seen++;
    return py_push(vm, sc->ent_count++);
}
/* The scheduled tense: he arrives at the block's own time, which is a cue, and the cue has to
   say WHICH body -- the entity index, recorded here rather than counted at fire time, because a
   script may place one body above the blocks and another inside them, and then the order of the
   cues is not the order of the ids. */
static int cue_char(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    long a[1] = { scene_of(vm)->ent_count };      /* the id cue_char_do is about to hand out */
    if (!cue_char_do(vm)) return 0;
    return scene_add_cue(vm, CUE_CHAR, a, 1);
}

/* The build tense: a body written above the first block is in the level from frame one, so it
   is on the stage the moment its rig is read, standing at the origin until a `move` says
   otherwise. */
static int w_char(PyreVm *vm) {
    PyreScene *sc = scene_of(vm);
    if (!sc) { py_err(vm, "no scene state registered"); return 0; }
    int id = sc->ent_count;
    if (!cue_char_do(vm)) return 0;
    sc->ent[id].fired = 1;
    mannequin_update_fk(&sc->ent[id].body);
    return 1;
}

/* Entity words. The id is either written as a number or left on the stack by the `char` cue
   just before it -- `"hero.char" char  4000 0 0 move` wires a body up in one breath. Either way
   it must name a char cue RECORDED by now: an id ahead of the char that hands it out is the
   author pointing at a body no line of the script places yet, which is said at interpretation,
   not discovered mid-scene. (Whether that cue's TIME has come is a different question, answered
   at fire time by scene_fire -- the two together are what "in sync" means for an entity. */
static int cue_entity_ok(PyreVm *vm, const char *word, long id) {
    if (id < 0 || id >= scene_of(vm)->chars_seen) {
        char msg[PYRE_ERR_MAX];
        snprintf(msg, sizeof msg, "%s: names an entity no char cue has placed yet", word);
        py_err(vm, msg);
        return 0;
    }
    return 1;
}

static int cue_move(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 4);
    if (!cue_entity_ok(vm, "move", a[0])) return 0;
    return scene_add_cue(vm, CUE_MOVE, a, 4);
}
static int cue_turn(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 2);
    if (!cue_entity_ok(vm, "turn", a[0])) return 0;
    return scene_add_cue(vm, CUE_TURN, a, 2);
}

/* A prop cue sets down something the level already defines -- a table, a chair, a plant -- at a
   time. The id is checked against the templates existing NOW, because a cue naming a prop the
   script never grouped is a sentence with a word missing, and the clock is not going to invent
   one. Props are world content, not entity content: they have no rig, no clip and no facing
   apart from the yaw they are placed with, so they need no entity id and no slot in the entity
   table. That is also what makes them cheap to arrive on cue. */
static int cue_place(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 5);
    int defs = scene_of(vm)->world ? scene_of(vm)->world->props.def_count : 0;
    if (a[4] < 0 || a[4] >= defs) {
        py_err_v(vm, "place: no prop with that id is defined -- group it above the first at-block", a[4]);
        return 0;
    }
    return scene_add_cue(vm, CUE_PLACE, a, 5);
}

/* Playback cues resolve their clip NOW -- read at interpretation, so playback can never fail
   on a missing file, and `play` naming a bad clip is a line number rather than a shrug. A
   loop and a once-through are the same clip with one flag different, which is why the two
   words share everything but that flag. */
static int cue_play_common(PyreVm *vm, int loop) {
    PyreScene *sc = scene_of(vm);
    const long *a = py_args(vm, 2);
    if (!cue_entity_ok(vm, loop ? "play" : "clip", a[0])) return 0;
    const char *path = py_str(vm, a[1]);
    if (!path) { py_err_v(vm, "the clip is not a string literal", a[1]); return 0; }

    int idx = -1;
    for (int i = 0; i < sc->clip_count; i++)
        if (!strcmp(sc->clip_src[i], path)) { idx = i; break; }
    if (idx < 0) {
        if (sc->clip_count >= SCENE_MAX_CLIPS) { py_err(vm, "too many clips in one scene"); return 0; }
        idx = sc->clip_count;
        if (!load_timeline_txt(path, sc->clips[idx].keys, &sc->clips[idx].key_count)) {
            py_err_tok(vm, "could not read an animation clip", path);
            return 0;
        }
        if (sc->clips[idx].key_count < 1) { py_err(vm, "the clip has no keyframes to play"); return 0; }
        sc->clips[idx].cycle = 0.0f;
        for (int i = 0; i < sc->clips[idx].key_count; i++) sc->clips[idx].cycle += sc->clips[idx].keys[i].duration;
        if (sc->clips[idx].cycle <= 0.0f) { py_err(vm, "the clip's total duration is zero -- nothing to play"); return 0; }
        snprintf(sc->clip_src[idx], sizeof sc->clip_src[idx], "%s", path);
        sc->clip_count++;
    }
    long args[2] = { a[0], idx };
    return scene_add_cue(vm, loop ? CUE_PLAY : CUE_CLIP, args, 2);
}
static int cue_play(PyreVm *vm, int t) { (void)t; return cue_here(vm) && cue_play_common(vm, 1); }
static int cue_clip(PyreVm *vm, int t) { (void)t; return cue_here(vm) && cue_play_common(vm, 0); }

/* A sound cue names a score INDEX -- the bank contract the audio table already keeps with the
   host's enum. The check that the score exists runs against THIS run's scores, which is
   exactly what `scores N assert-eq` pins in a bank script. */
static int cue_sfx(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 1);
    int scores = scene_of(vm)->scores ? scene_of(vm)->scores->count : 0;
    if (a[0] < 0 || a[0] >= scores) {
        py_err_v(vm, "sfx: no such score in this run -- this script opened fewer scores than that", a[0]);
        return 0;
    }
    return scene_add_cue(vm, CUE_SFX, a, 1);
}

/* A layer cue puts an image behind or in front of the 3D. The file is read when the cue FIRES
   -- images are big, and a cue whose time never came should have cost nothing -- so a corrupt
   file fails at playback with the cue's line named. */
static int cue_image(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 7);
    if (a[0] != SCENE_LAYER_BACK && a[0] != SCENE_LAYER_FRONT) {
        py_err_v(vm, "image: the layer is 0 (behind the 3D) or 1 (in front of it)", a[0]);
        return 0;
    }
    if (!py_str(vm, a[1])) { py_err_v(vm, "image: the file is not a string literal", a[1]); return 0; }
    if (a[4] <= 0 || a[5] <= 0) { py_err(vm, "image: width and height must be positive"); return 0; }
    return scene_add_cue(vm, CUE_IMAGE, a, 7);
}

/* `camera` belongs to the world table, and the scene refuses to fork a second word of that
   name -- one camera, two tenses -- so it ATTACHES this scheduled meaning to the word that
   already exists (py_cue). Same five arguments, same units; the only difference is when. */
static int cue_camera(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 5);
    return scene_add_cue(vm, CUE_CAMERA, a, 5);
}

/* The grid and clock words are the SAME cues seen in easier units, so their scheduled tenses only
   convert and then record the cue kind the millimetre word already records. That is the entire
   point: a `place-cell` cue and a `place` cue are the same bytes by the time the clock reaches
   them, so no scene can tell which one a person wrote, and the two cannot drift apart. */
static int cue_place_cell(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 5);
    int defs = scene_of(vm)->world ? scene_of(vm)->world->props.def_count : 0;
    if (a[4] < 0 || a[4] >= defs) {
        py_err_v(vm, "place-cell: no prop with that id is defined -- group it above the first at-block", a[4]);
        return 0;
    }
    long args[5] = { py_cell_mm(a[0]), py_cell_mm(a[1]), py_cell_mm(a[2]), a[3], a[4] };
    return scene_add_cue(vm, CUE_PLACE, args, 5);
}
static int cue_camera_cell(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 5);
    long args[5] = { py_cell_mm(a[0]), py_cell_mm(a[1]), py_cell_mm(a[2]), a[3], a[4] };
    return scene_add_cue(vm, CUE_CAMERA, args, 5);
}
static int cue_look_at(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 6);
    double ex = a[0] / 1000.0, ey = a[1] / 1000.0, ez = a[2] / 1000.0;   /* eye, mm */
    long ym, pm;
    py_look_at(ex, ey, ez, (double)a[3], (double)a[4], (double)a[5], &ym, &pm);
    long args[5] = { a[0], a[1], a[2], ym, pm };   /* a camera cue, angles solved at record time */
    return scene_add_cue(vm, CUE_CAMERA, args, 5);
}
static int cue_move_cell(PyreVm *vm, int t) {
    (void)t;
    if (!cue_here(vm)) return 0;
    const long *a = py_args(vm, 4);
    if (!cue_entity_ok(vm, "move-cell", a[0])) return 0;
    long args[4] = { a[0], py_cell_mm(a[1]), py_cell_mm(a[2]), py_cell_mm(a[3]) };
    return scene_add_cue(vm, CUE_MOVE, args, 4);
}
/* A converter, not an action: inside a block it just turns the clock hour into the yaw the next
   cue's argument wants, exactly as it does above the blocks. It records nothing and asks for a
   tense of its own -- the number on the stack is what changes, which is true in both tenses. */
static int cue_oclock(PyreVm *vm, int t) { (void)t; return w_oclock(vm); }

/* ---------------------------------------------------------------- the host's clock -------- */

/* The pose one entity's clip is at, clock in milliseconds: the same eased segment walk the
   animators' tools do (anim_ease, included above), with the loop decided by which word
   scheduled it -- `play` wraps, `clip` stops at the last instant of the last segment and holds
   it there, because "then stays there" is exactly what a one-shot means on a cue sheet. */
static void scene_pose_at(PyreScene *sc, SceneEntity *e, int now_ms) {
    if (e->clip_idx < 0) return;
    SceneClip *c = &sc->clips[e->clip_idx];
    float t = (float)(now_ms - e->start_ms) / 1000.0f;
    if (t < 0.0f) t = 0.0f;
    if (!e->loop && t > c->cycle - 0.001f) t = c->cycle - 0.001f;

    while (t < 0.0f) t += c->cycle;
    while (t >= c->cycle) t -= c->cycle;

    int seg = 0;
    while (seg < c->key_count - 1 && t >= c->keys[seg].duration) { t -= c->keys[seg].duration; seg++; }
    int next = (seg + 1) % c->key_count;
    float dur = (c->keys[seg].duration > 0.001f) ? c->keys[seg].duration : 0.001f;
    float s = anim_ease(t / dur, c->keys[seg].accel_curve);

    Mannequin *m = &e->body;
    for (int b = 0; b < m->bone_count; b++) {
        m->pose_rot[b].x = c->keys[seg].pose.rot[b].x + (c->keys[next].pose.rot[b].x - c->keys[seg].pose.rot[b].x) * s;
        m->pose_rot[b].y = c->keys[seg].pose.rot[b].y + (c->keys[next].pose.rot[b].y - c->keys[seg].pose.rot[b].y) * s;
        m->pose_rot[b].z = c->keys[seg].pose.rot[b].z + (c->keys[next].pose.rot[b].z - c->keys[seg].pose.rot[b].z) * s;
        m->active_roles[b] = c->keys[seg].bone_roles[b];
    }
    mannequin_clamp_pose(m);
}

/* The clock reaching a cue. Every case is a call into the engine's own code -- the level
   loader, the FK that places a body, the score list, the layer blit -- because "anything the
   GUI can do, the script can do" has to stay true for scheduled statements too. */
static void scene_fire(PyreVm *vm, SceneCue *c, int now_ms) {
    PyreScene *sc = scene_of(vm);
    switch (c->kind) {
    case CUE_WORLD:
        load_voxel_level_txt(py_str(vm, c->a[0]), &sc->world->world);
        break;
    case CUE_CHAR: {
        int id = (int)c->a[0];               /* named by the cue, not counted: see cue_char */
        if (id < sc->ent_count) {
            sc->ent[id].fired = 1;
            mannequin_update_fk(&sc->ent[id].body);   /* stands at the origin until moved */
        }
        break;
    }
    case CUE_MOVE: {
        SceneEntity *e = &sc->ent[c->a[0]];
        e->body.pos.x = (float)c->a[1] / 1000.0f;
        e->body.pos.y = (float)c->a[2] / 1000.0f;
        e->body.pos.z = (float)c->a[3] / 1000.0f;
        break;
    }
    case CUE_TURN:
        sc->ent[c->a[0]].body.yaw = (float)(c->a[1] / 1000.0);
        break;
    case CUE_PLACE: {
        PropWorld *p = &sc->world->props;
        if (p->inst_count < PROP_MAX_INST && c->a[4] >= 0 && c->a[4] < p->def_count) {
            PropInst *in = &p->inst[p->inst_count++];
            in->def = (int)c->a[4];
            in->x_mm = (float)c->a[0]; in->y_mm = (float)c->a[1]; in->z_mm = (float)c->a[2];
            in->yaw_mrad = (float)c->a[3];
        }
        break;
    }
    case CUE_PLAY:
    case CUE_CLIP:
        sc->ent[c->a[0]].clip_idx = (int)c->a[1];
        sc->ent[c->a[0]].loop = (c->kind == CUE_PLAY);
        sc->ent[c->a[0]].start_ms = now_ms;
        break;
    case CUE_SFX:
        if (sc->on_sound) sc->on_sound(vm, (int)c->a[0], now_ms, sc->sound_user);
        break;
    case CUE_CAMERA:
        for (int i = 0; i < 5; i++) sc->cam[i] = (float)c->a[i];
        break;
    case CUE_IMAGE: {
        int layer = (int)c->a[0];
        const char *path = py_str(vm, c->a[1]);
        int slot = sc->img_count;
        if (slot >= SCENE_MAX_IMAGES) break;
        if (!sc->img_loaded[slot]) {
            if (!pvr_image_load(path, &sc->img[slot])) {
                vm->failed = 1;
                snprintf(vm->error, sizeof vm->error, "image cue at line %d: %s -- %s",
                         c->line, path, pvr_image_error);
                return;
            }
            sc->img_loaded[slot] = 1;
            sc->img_count++;
        }
        sc->layer_img[layer] = slot + 1;
        sc->layer_x[layer] = (int)c->a[2];
        sc->layer_y[layer] = (int)c->a[3];
        sc->layer_w[layer] = (int)c->a[4];
        sc->layer_h[layer] = (int)c->a[5];
        sc->layer_key[layer] = (int)c->a[6];
        break;
    }
    }
}

/* One frame of the scene at the clock's instant. The layer contract is the engine's own: the
   background is blitted BEFORE the 3D (it IS what shows where no triangle lands), the overlay
   AFTER it and before compositing. Everything else is the order do_render uses, so a scene
   frame and a build frame agree on light, sky and shadow. */
static void scene_render(PyreVm *vm, int now_ms) {
    PyreScene *sc = scene_of(vm);

    /* the camera the clock last set, un-scaled at this boundary like every world word does */
    PvrCamera cam = { sc->cam[0] / 1000.0f, sc->cam[1] / 1000.0f, sc->cam[2] / 1000.0f,
                      (float)(sc->cam[3] / 1000.0), (float)(sc->cam[4] / 1000.0) };
    pvr_set_camera(&cam);
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00101828);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);
    pvr_begin_frame();                                   /* AFTER camera/sun: it snapshots them */

    if (sc->layer_img[SCENE_LAYER_BACK]) {
        int i = sc->layer_img[SCENE_LAYER_BACK] - 1;
        pvr_stretch(pvr_get_background(), &sc->img[i], sc->layer_x[SCENE_LAYER_BACK],
                    sc->layer_y[SCENE_LAYER_BACK], sc->layer_w[SCENE_LAYER_BACK],
                    sc->layer_h[SCENE_LAYER_BACK], sc->layer_key[SCENE_LAYER_BACK]);
    }

    voxel_world_draw(&sc->world->world);
    prop_world_draw(&sc->world->props);       /* the level's furniture, in the level's frame */
    for (int i = 0; i < sc->ent_count; i++) {
        if (!sc->ent[i].fired) continue;
        scene_pose_at(sc, &sc->ent[i], now_ms);
        mannequin_update_fk(&sc->ent[i].body);           /* yaw/pos are set -- FK, then draw */
        mannequin_draw(&sc->ent[i].body);
    }

    pvr_render_frame();

    if (sc->layer_img[SCENE_LAYER_FRONT]) {
        int i = sc->layer_img[SCENE_LAYER_FRONT] - 1;
        pvr_stretch(pvr_get_overlay(), &sc->img[i], sc->layer_x[SCENE_LAYER_FRONT],
                    sc->layer_y[SCENE_LAYER_FRONT], sc->layer_w[SCENE_LAYER_FRONT],
                    sc->layer_h[SCENE_LAYER_FRONT], sc->layer_key[SCENE_LAYER_FRONT]);
    }
    pvr_composite_overlay();
}

/* ---------------------------------------------------------------- registration -------------- */

static int w_scenes(PyreVm *vm) { return py_push(vm, scene_of(vm)->ent_count); }
static int w_cues(PyreVm *vm)   { return py_push(vm, scene_of(vm)->cue_count); }

/* py_init has run (world first, as ever -- it memsets); this adds the timeline to the machine.
   pw/ps are borrowed, never owned: cues edit THE level and THE bank, which is the whole point
   of a scene host having exactly one of each. */
static void py_reg_scene(PyreVm *vm, PyreScene *sc, PyreWorld *pw, PyreScores *ps) {
    vm->ctx4 = sc;
    sc->vm = vm;
    sc->world = pw;
    sc->scores = ps;
    sc->cam[0] = -18000.0f; sc->cam[1] = 12000.0f; sc->cam[2] = -26000.0f;   /* the runner's orbit, mm */
    sc->cam[3] = 600.0f; sc->cam[4] = 200.0f;                                 /* and mrad */
    for (int i = 0; i < 2; i++) { sc->layer_img[i] = 0; sc->layer_key[i] = -1; }

    py_reg2(vm, "at",    "( t_ms -- )",                        1, 0, w_at,    NULL);
    py_reg2(vm, "world", "( path -- )",                        1, 0, w_world, cue_world);
    py_reg2(vm, "char",  "( path -- id )",                     1, 1, w_char,  cue_char);
    /* NULL immediate meaning: outside a block these words have no "now" -- the dispatcher's
       cue path is their only door, and cue_here says so if one is called outside a block. */
    py_reg2(vm, "move",  "( id x_mm y_mm z_mm -- )",           4, 0, NULL, cue_move);
    py_reg2(vm, "move-cell", "( id cx cy cz -- )",             4, 0, NULL, cue_move_cell);
    py_reg2(vm, "turn",  "( id yaw_mrad -- )",                 2, 0, NULL, cue_turn);
    py_reg2(vm, "play",  "( id clip_path -- )",                2, 0, NULL, cue_play);
    py_reg2(vm, "clip",  "( id clip_path -- )",                2, 0, NULL, cue_clip);
    py_reg2(vm, "sfx",   "( score -- )",                       1, 0, NULL, cue_sfx);
    py_reg2(vm, "image", "( layer path x y w h colorkey -- )", 7, 0, NULL, cue_image);
    py_reg (vm, "scenes", "( -- count )",                      0, 1, w_scenes);
    py_reg (vm, "cues",  "( -- count )",                       0, 1, w_cues);
    py_cue (vm, "camera", cue_camera);   /* the world table's word, given its scheduled tense */
    py_cue (vm, "place",  cue_place);    /* ... and so is placing a prop: the only difference
                                            between the two tenses of `place` is when */
    py_cue (vm, "place-cell",  cue_place_cell);
    py_cue (vm, "camera-cell", cue_camera_cell);
    py_cue (vm, "look-at",     cue_look_at);
    py_cue (vm, "o'clock",     cue_oclock);
}

#endif /* PYRE_WORDS_SCENE_H */
