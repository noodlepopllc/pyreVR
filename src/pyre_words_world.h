#ifndef PYRE_WORDS_WORLD_H
#define PYRE_WORDS_WORLD_H

/* pyre_words_world.h -- the level-authoring word table: voxels, props, stairs, camera, render, asserts.
 *
 * This is the half that knows what a voxel is; pyre_vm.h knows nothing. Every word is a thin
 * wrapper: take the script's arguments, convert, call the SAME C function the editor's buttons
 * call, push any result. No word reimplements engine behaviour, which is what makes "anything the
 * GUI can do, the script can do" true rather than aspirational -- there is one implementation of
 * each operation and both front doors go through it.
 *
 * UNITS, declared in each signature and never mixed inside one word:
 *   grid cells -- words that address the block grid
 *   millimetres, milliradians -- words that address world space (camera, props and their places)
 * Keeping the two namespaces apart is what lets the language stay integer-only permanently,
 * including in a future per-frame hook where dt would arrive in ms and angles in mrad.
 *
 * Bounds are a hard ERROR here, where voxel_set/voxel_get are forgiving. In an editor, dropping a
 * mis-clicked block silently is correct. In a build script it is the worst outcome available: the
 * level builds, looks fine, and one wall is missing because a coordinate had a typo.
 */

#include "pyre_vm.h"
#include "voxel_world.h"
#include "prop_mesh.h"
#include "pvr_engine.h"
#include <math.h>      /* atan2/sqrt for look-at; tcc has the double forms, so cast at the boundary */

/* A finished frame: the engine's own pixel array, top-down, plus which `render` produced it. The
   word table hands this to the host and never looks at it. That split is what keeps a script
   portable -- "render" means "produce this array", and whether it becomes a BMP, a PNG, a window,
   or nothing but a pixel count is the loading program's business, not the language's. A format
   mentioned in a word table is a format baked into every script. */
typedef int (*PyreFrameFn)(const uint32_t *pixels, int w, int h, int frame_index, void *user);

typedef struct {
    VoxelWorld world;
    PropWorld  props;                /* grouped mesh objects, beside the grid and in the same frame */
    int   frames;                    /* how many frames have been handed to the sink */
    int   render_tris;               /* triangles in the most recent render, for --stats */
    int   prop_tris;                 /* ... of which came from props */
    PyreFrameFn on_frame;            /* NULL = frames are produced and dropped */
    void      *frame_user;
    PropDef  scratch;                /* the group being authored, until `prop "name"` commits it */
    int   in_group;
} PyreWorld;

static PyreWorld *pw_of(PyreVm *vm) { return (PyreWorld *)vm->ctx; }

static int py_ok_bounds(PyreVm *vm, int x, int y, int z, const char *word) {
    if (voxel_in_bounds(x, y, z)) return 1;
    vm->failed = 1;
    snprintf(vm->error, sizeof(vm->error),
             "%s: cell (%d,%d,%d) is outside the %dx%dx%d grid (at line %d)",
             word, x, y, z, VX_X, VX_Y, VX_Z, vm->line);
    return 0;
}

static int py_ok_mat(PyreVm *vm, const char *word, long m) {
    if (m >= 0 && m < VX_PALETTE_COUNT) return 1;
    vm->failed = 1;
    snprintf(vm->error, sizeof(vm->error), "%s: material %ld is not in the 0..%d palette (at line %d)",
             word, m, VX_PALETTE_COUNT - 1, vm->line);
    return 0;
}

static long py_count_cells(const VoxelWorld *w) {
    long n = 0;
    for (int x = 0; x < VX_X; x++)
        for (int y = 0; y < VX_Y; y++)
            for (int z = 0; z < VX_Z; z++) n += (w->cells[x][y][z] != 0);
    return n;
}

/* ---------------- voxels ---------------- */

static int w_clear(PyreVm *vm) { voxel_world_init(&pw_of(vm)->world, 1.0f); return 1; }

/* The level half of clearing, for `new "x.world"`: an empty level with the props still in it. A
   script that defines a table and then creates the file it will write should not lose the table,
   because `new` was asked about the level and not about the run. */
static int w_clear_level(PyreVm *vm) { voxel_grid_reset(&pw_of(vm)->world); return 1; }

static int w_set(PyreVm *vm) {
    const long *a = py_args(vm, 4);
    int x = (int)a[0], y = (int)a[1], z = (int)a[2];
    if (!py_ok_bounds(vm, x, y, z, "set") || !py_ok_mat(vm, "set", a[3])) return 0;
    voxel_set(&pw_of(vm)->world, x, y, z, (uint8_t)a[3]);
    return 1;
}

/* Corner order is irrelevant, but a box that misses the grid entirely is an error rather than a
   no-op: the clipping that makes partial boxes convenient would otherwise hide a wrong sign. */
static int fill_exec(PyreVm *vm, int ax, int ay, int az, int bx, int by, int bz,
                     long mat, int hollow, const char *name) {
    if (!py_ok_mat(vm, name, mat)) return 0;

    int x1 = ax < bx ? bx : ax, x0 = ax < bx ? ax : bx;
    int y1 = ay < by ? by : ay, y0 = ay < by ? ay : by;
    int z1 = az < bz ? bz : az, z0 = az < bz ? az : bz;

    if (x1 < 0 || y1 < 0 || z1 < 0 || x0 >= VX_X || y0 >= VX_Y || z0 >= VX_Z) {
        vm->failed = 1;
        snprintf(vm->error, sizeof(vm->error),
                 "%s: box (%d,%d,%d)-(%d,%d,%d) misses the grid entirely (at line %d)",
                 name, ax, ay, az, bx, by, bz, vm->line);
        return 0;
    }

    voxel_fill_box(&pw_of(vm)->world, ax, ay, az, bx, by, bz, (uint8_t)mat, hollow);
    return 1;
}

static int w_fillbox(PyreVm *vm) {
    const long *a = py_args(vm, 8);
    return fill_exec(vm, (int)a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], (int)a[5],
                     a[6], (int)a[7], "fill-box");
}
static int w_box(PyreVm *vm) {
    const long *a = py_args(vm, 7);
    return fill_exec(vm, (int)a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], (int)a[5], a[6], 0, "box");
}
static int w_hollow(PyreVm *vm) {
    const long *a = py_args(vm, 7);
    return fill_exec(vm, (int)a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], (int)a[5], a[6], 1, "hollow-box");
}
static int w_carve(PyreVm *vm) {
    const long *a = py_args(vm, 6);
    return fill_exec(vm, (int)a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], (int)a[5], 0, 0, "carve");
}

static int w_floor(PyreVm *vm) {
    const long *a = py_args(vm, 5);
    int x0 = (int)a[0], z0 = (int)a[1], x1 = (int)a[2], z1 = (int)a[3];
    if (!py_ok_mat(vm, "floor", a[4])) return 0;

    PyreWorld *pw = pw_of(vm);
    for (int x = x0; x <= x1; x++)
        for (int z = z0; z <= z1; z++) {
            if (!py_ok_bounds(vm, x, 0, z, "floor")) return 0;
            voxel_set(&pw->world, x, 0, z, (uint8_t)a[4]);
        }
    return 1;
}

/* A staircase is a run of solid columns one cell taller than the last, because that is the shape
   resolve_voxel_physics can already climb with its 1-block step-up. A true diagonal ramp wants a
   slope term the collision code does not have yet, which is why stairs arrive now and wedges do
   not: a visual-only ramp that you cannot walk up would be a level full of false promises. */
static int w_stairs(PyreVm *vm) {
    PyreWorld *pw = pw_of(vm);
    const long *a = py_args(vm, 6);
    int x = (int)a[0], y = (int)a[1], z = (int)a[2];
    long dir = a[3], rise = a[4], mat = a[5];

    static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
    if (dir < 0 || dir > 3)     { py_err_v(vm, "stairs: dir must be 0:+x 1:-x 2:+z 3:-z", dir); return 0; }
    if (rise < 1 || rise > VX_Y){ py_err_v(vm, "stairs: rise must be 1..VX_Y", rise); return 0; }
    if (!py_ok_mat(vm, "stairs", mat)) return 0;

    for (int i = 0; i < (int)rise; i++) {
        int cx = x + dx[dir] * i, cz = z + dz[dir] * i;
        for (int cy = y; cy <= y + i; cy++) {
            if (!py_ok_bounds(vm, cx, cy, cz, "stairs")) return 0;
            voxel_set(&pw->world, cx, cy, cz, (uint8_t)mat);
        }
    }
    return 1;
}

static int w_get(PyreVm *vm) {
    const long *a = py_args(vm, 3);
    int x = (int)a[0], y = (int)a[1], z = (int)a[2];
    if (!py_ok_bounds(vm, x, y, z, "get")) return 0;
    return py_push(vm, voxel_get(&pw_of(vm)->world, x, y, z));
}

static int w_count(PyreVm *vm) { return py_push(vm, py_count_cells(&pw_of(vm)->world)); }

/* ---------------- rendering ---------------- */

static int w_camera(PyreVm *vm) {
    const long *a = py_args(vm, 5);
    /* Pitch POSITIVE looks DOWN, matching the engine. Worth stating because the inverted sign
       aims the camera above the subject by twice the angle and reads like a rendering bug. */
    PvrCamera cam = { a[0] / 1000.0f, a[1] / 1000.0f, a[2] / 1000.0f,
                      (float)(a[3] / 1000.0), (float)(a[4] / 1000.0) };
    pvr_set_camera(&cam);
    return 1;
}

static int do_render(PyreVm *vm, int deliver) {
    PyreWorld *pw = pw_of(vm);

    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);  /* the editor's light, so a script render
                                                           and an editor screenshot agree */
    pvr_set_clear_color(0x00101828);

    /* begin_frame AFTER the camera, every time: it snapshots camera and lighting, and a frame
       begun before set_camera draws nothing at all while still reporting triangles. */
    pvr_begin_frame();
    voxel_world_draw(&pw->world);
    int before_props = pvr_get_tri_count();
    prop_world_draw(&pw->props);
    pw->prop_tris = pvr_get_tri_count() - before_props;
    pvr_render_frame();
    pw->render_tris = pvr_get_tri_count();

    if (deliver && pw->on_frame) {
        if (!pw->on_frame(pvr_get_framebuffer(), PVR_WIDTH, PVR_HEIGHT, pw->frames, pw->frame_user)) {
            py_err(vm, "the host could not accept this frame");
            return 0;
        }
        pw->frames++;
    }
    return 1;
}

/* Hands the frame to the host. A script with no sink attached still runs: it just produces
   arrays nobody keeps, which is what makes `--save` without `--bmp` free of dead work. */
static int w_render(PyreVm *vm) { return do_render(vm, 1); }

/* Counts triangles the way the frame budget sees them, but stays silent: a budget check that
   produced an extra frame would shift every "%d" name and add work nobody asked for. */
static int w_tris(PyreVm *vm) {
    if (!do_render(vm, 0)) return 0;
    return py_push(vm, pw_of(vm)->render_tris);
}

/* ---------------- props: grouped mesh objects ---------------- */

/* A group is a template being written. Opening one is the same act as `clear` is for a level --
   it starts a document -- so `group` twice without a `prop` in between is a script that forgot
   what it was building, and saying so beats keeping the first half of two chairs. */
static int w_group(PyreVm *vm) {
    PyreWorld *pw = pw_of(vm);
    if (pw->in_group && pw->scratch.vert_count)
        { py_err(vm, "a group is already open and has boxes in it -- finish it with prop \"name\""); return 0; }
    memset(&pw->scratch, 0, sizeof pw->scratch);
    pw->in_group = 1;
    return 1;
}

/* A prop's colour is either one of the level's eight materials -- which is what makes a table
   built from the same timber as the walls it stands against -- or an explicit $RRGGBB for the
   times a prop wants a colour the level's eight do not cover. Encoded into one int so a vertex
   carries it in a single field; see prop_mesh.h. */
static long w_prop_colour(PyreVm *vm, long v) {
    if (v == 0) { py_err(vm, "a prop's colour cannot be air -- name a material 1..8 or $RRGGBB"); return -1; }
    if (v > 0 && v < VX_PALETTE_COUNT) return 0x1000000 | v;
    if (v > 0 && v <= 0xFFFFFF) return (int)(v & 0xFFFFFF);
    py_err_v(vm, "a prop's colour is a material 1..8 or an explicit $RRGGBB", v);
    return -1;
}

/* Local millimetres, corners in any order, and the extents bounded rather than clipped: a prop
   that spans a kilometre is a script that wrote metres where it meant millimetres. */
static int w_prop_box(PyreVm *vm) {
    PyreWorld *pw = pw_of(vm);
    if (!pw->in_group) { py_err(vm, "add-box builds a prop -- open the group first"); return 0; }
    const long *a = py_args(vm, 7);
    for (int i = 0; i < 6; i++) {
        long lo = (i % 2) ? 100000 : 1000000;
        if (a[i] < -lo || a[i] > lo) { py_err_v(vm, "add-box: a template's own millimetres must stay within its bounds", a[i]); return 0; }
    }
    long col = w_prop_colour(vm, a[6]);
    if (col < 0) return 0;
    if (!prop_add_box(&pw->scratch, (int)a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], (int)a[5], (int)col)) {
        py_err(vm, "the prop is full -- add-box boxes must fit the template's vertex and triangle budget");
        return 0;
    }
    return 1;
}

static int w_prop_add_tri(PyreVm *vm) {
    PyreWorld *pw = pw_of(vm);
    if (!pw->in_group) { py_err(vm, "add-tri builds a prop -- open the group first"); return 0; }
    const long *a = py_args(vm, 10);
    PropDef *d = &pw->scratch;
    if (d->tri_count >= PROP_MAX_TRIS || d->vert_count + 3 > PROP_MAX_VERTS) { py_err(vm, "the prop is full"); return 0; }
    long col = w_prop_colour(vm, a[9]);
    if (col < 0) return 0;
    for (int k = 0; k < 3; k++) {
        d->v[d->vert_count] = (Vec3){ (float)a[k * 3], (float)a[k * 3 + 1], (float)a[k * 3 + 2] };
        d->col[d->vert_count] = (int)col;
        d->tri[d->tri_count][k] = d->vert_count;
        d->vert_count++;
    }
    d->tri_count++;
    return 1;
}

/* `prop` is asked at two moments of a script, and both answer the same question -- which prop is
   this? -- which is why they are one word rather than two that could disagree:
     a name, group open  -> commit the group as a template and hand back its id
     a name, no group    -> look a template up by name, to place it more than once
   A name already taken while a group is open is an error rather than a second template of the
   same name, because places name templates and would not know which one they meant. Placing is
   `place`, a different question, and the same word the timeline table gives a scheduled tense to. */
static int prop_place(PyreVm *vm, long x_mm, long y_mm, long z_mm, long yaw_mrad, long id) {
    PyreWorld *pw = pw_of(vm);
    if (id < 0 || id >= pw->props.def_count) { py_err_v(vm, "place: no prop with that id is defined", id); return 0; }
    if (pw->props.inst_count >= PROP_MAX_INST) { py_err_v(vm, "too many props placed in one level", pw->props.inst_count); return 0; }
    PropInst *in = &pw->props.inst[pw->props.inst_count++];
    in->def = (int)id;
    in->x_mm = (float)x_mm; in->y_mm = (float)y_mm; in->z_mm = (float)z_mm;
    in->yaw_mrad = (float)yaw_mrad;
    return 1;
}

static int w_place(PyreVm *vm) {
    const long *a = py_args(vm, 5);
    return prop_place(vm, a[0], a[1], a[2], a[3], a[4]);
}

/* ---------------- authoring in the units a scene is thought in ----------------

   A cell is one metre and a metre is a thousand millimetres, so a grid coordinate is just a
   millimetre coordinate with three zeros left off -- the same conversion `set`/`box`/`floor` imply
   when they address a cell. These words hand the engine the millimetres it has always wanted and
   change nothing below them: a prop placed at cell 22 lands exactly where a wall built at cell 22
   stands, because both halves did the same multiply. The mm words stay, and say the same thing; a
   script picks whichever is easier to read and cannot make the two disagree. */
static long py_cell_mm(long cell) { return cell * 1000; }

/* Aim from an eye at a target: yaw turns from +Z toward +X (yaw 0 is +Z, the engine's own forward),
   and pitch is POSITIVE looking down. When the target is straight above or below there is no
   horizontal run to take an atan2 of -- atan2(0,0) is undefined and would point the camera
   nowhere -- so yaw holds and pitch goes vertical. That guard is the whole reason this is a
   function and not one line. */
static void py_look_at(double ex, double ey, double ez, double tx, double ty, double tz,
                       long *yaw_mrad, long *pitch_mrad) {
    double dx = tx - ex, dy = ty - ey, dz = tz - ez;
    double hyp = sqrt(dx * dx + dz * dz);
    double yaw, pitch;
    if (hyp < 1e-9) {
        yaw   = 0.0;
        pitch = (dy < 0.0) ? 1.5707963267948966 : (dy > 0.0 ? -1.5707963267948966 : 0.0);
    } else {
        yaw   = atan2(dx, dz);
        pitch = atan2(-dy, hyp);
    }
    *yaw_mrad   = (long)(yaw   * 1000.0 + (yaw   < 0 ? -0.5 : 0.5));
    *pitch_mrad = (long)(pitch * 1000.0 + (pitch < 0 ? -0.5 : 0.5));
}

static int w_place_cell(PyreVm *vm) {
    const long *a = py_args(vm, 5);
    return prop_place(vm, py_cell_mm(a[0]), py_cell_mm(a[1]), py_cell_mm(a[2]), a[3], a[4]);
}

/* A cell is a metre, so a grid coordinate IS a world metre: no multiply on the position, only the
   orientation is un-scaled from what the script wrote. */
static int w_camera_cell(PyreVm *vm) {
    const long *a = py_args(vm, 5);
    PvrCamera cam = { (float)a[0], (float)a[1], (float)a[2],
                      (float)(a[3] / 1000.0), (float)(a[4] / 1000.0) };
    pvr_set_camera(&cam);
    return 1;
}

/* The eye in millimetres, like `camera`; the target in cells, like the ground it names. Both are
   positions in one sentence, and the point is that the script never computes a yaw or a pitch. */
static int w_look_at(PyreVm *vm) {
    const long *a = py_args(vm, 6);
    double ex = a[0] / 1000.0, ey = a[1] / 1000.0, ez = a[2] / 1000.0;   /* eye, mm -> m */
    double tx = (double)a[3], ty = (double)a[4], tz = (double)a[5];      /* target, cells == m */
    long ym, pm;
    py_look_at(ex, ey, ez, tx, ty, tz, &ym, &pm);
    PvrCamera cam = { (float)ex, (float)ey, (float)ez, (float)(ym / 1000.0), (float)(pm / 1000.0) };
    pvr_set_camera(&cam);
    return 1;
}

/* A clock face seen from above: 12 is +Z, and the hand turns toward +X -- which is exactly which
   way yaw turns -- so the hour IS the yaw, thirty degrees of it an hour. 3 o'clock is yaw 90
   degrees, 9 o'clock is yaw 270, and there is no table to get wrong because there is no table. */
static int w_oclock(PyreVm *vm) {
    const long *a = py_args(vm, 1);
    long h = a[0] % 12;
    if (h < 0) h += 12;
    return py_push(vm, h * 30000);          /* 12 -> 0, so twelve and noon are the same heading */
}

static int w_prop(PyreVm *vm) {
    PyreWorld *pw = pw_of(vm);
    const long *a = py_args(vm, 1);
    const char *name = py_str(vm, a[0]);
    if (!name) { py_err_v(vm, "prop: not a string literal on the stack", a[0]); return 0; }
    if (!name[0]) { py_err(vm, "prop: the name is empty"); return 0; }

    int at = prop_find(&pw->props, name);
    if (!pw->in_group) {
        if (at < 0) { py_err_tok(vm, "no prop of that name is defined -- group it first", name); return 0; }
        return py_push(vm, at);
    }
    if (at >= 0) { py_err_tok(vm, "is defined twice -- a group named after a prop it does not replace", name); return 0; }
    if (pw->scratch.vert_count < 1) { py_err(vm, "the group has nothing in it -- add-box first"); return 0; }
    if (pw->props.def_count >= PROP_MAX_DEFS) { py_err_v(vm, "too many props in one level", pw->props.def_count); return 0; }
    PropDef *d = &pw->props.def[pw->props.def_count];
    *d = pw->scratch;
    snprintf(d->name, PROP_NAME_MAX, "%s", name);
    pw->in_group = 0;
    memset(&pw->scratch, 0, sizeof pw->scratch);
    return py_push(vm, pw->props.def_count++);
}

/* What the level holds, for an assert to pin. Both are numbers a world file's P| and PI| lines
   will have to reproduce, and they are two words rather than one word with a selector because an
   assert should read as a sentence: `props 3 assert-eq`, not `prop-count 0 3 assert-eq` with an
   orphan 0 on the stack. */
static int w_props(PyreVm *vm)   { return py_push(vm, pw_of(vm)->props.def_count); }
static int w_placed(PyreVm *vm)  { return py_push(vm, pw_of(vm)->props.inst_count); }

/* What the props cost the frame budget. Measured rather than derived from the templates, because
   a prop placed forty times costs forty times as much as the template that describes it, and the
   number that matters is the one the rasteriser counted. The two are not the same number: a face
   with no area -- the top of a pot, a leaf two millimetres thick -- is accepted by the template
   and dropped by the clipper, so `prop-tri-count` is what was authored and `prop-tris` is what
   the frame will pay for. */
static int w_prop_tris(PyreVm *vm) {
    if (!do_render(vm, 0)) return 0;
    return py_push(vm, pw_of(vm)->prop_tris);
}

static int w_prop_tri_count(PyreVm *vm) {
    const PropWorld *p = &pw_of(vm)->props;
    long n = 0;
    for (int i = 0; i < p->def_count; i++) n += p->def[i].tri_count;
    return py_push(vm, n);
}

/* show / assert-eq / assert-le used to be listed here. They moved to pyre_vm.h: they are the
   language's own QA words, not world words, and an audio-only host has to be able to run an
   asserting script without dragging in a voxel world. py_init registers them for every host. */

static const struct { const char *name, *sig; int nargs, nrets; PyreWordFn fn; } PYRE_TABLE[] = {
    { "clear",      "( -- )",                                 0, 0, w_clear   },
    { "clear-level","( -- )",                                 0, 0, w_clear_level },
    { "set",        "( x y z mat -- )",                       4, 0, w_set     },
    { "fill-box",   "( ax ay az bx by bz mat hollow -- )",    8, 0, w_fillbox },
    { "box",        "( ax ay az bx by bz mat -- )",           7, 0, w_box     },
    { "hollow-box", "( ax ay az bx by bz mat -- )",           7, 0, w_hollow  },
    { "carve",      "( ax ay az bx by bz -- )",               6, 0, w_carve   },
    { "floor",      "( x0 z0 x1 z1 mat -- )",                 5, 0, w_floor   },
    { "stairs",     "( x y z dir rise mat -- )",              6, 0, w_stairs  },
    { "get",        "( x y z -- mat )",                       3, 1, w_get     },
    { "count",      "( -- cells )",                           0, 1, w_count   },
    { "group",      "( -- )",                                 0, 0, w_group   },
    { "add-box",    "( ax ay az bx by bz colour -- )",        7, 0, w_prop_box },
    { "add-tri",    "( ax ay az bx by bz cx cy cz colour -- )", 10, 0, w_prop_add_tri },
    { "prop",       "( name -- id )",                         1, 1, w_prop   },
    { "place",      "( x_mm y_mm z_mm yaw_mrad id -- )",       5, 0, w_place  },
    { "place-cell", "( cx cy cz yaw_mrad id -- )",             5, 0, w_place_cell },
    { "o'clock",    "( clock -- yaw_mrad )",                  1, 1, w_oclock  },
    { "props",      "( -- defs )",                            0, 1, w_props   },
    { "placed",     "( -- instances )",                       0, 1, w_placed  },
    { "prop-tris",  "( -- tris )",                            0, 1, w_prop_tris },
    { "prop-tri-count", "( -- tris )",                        0, 1, w_prop_tri_count },
    { "tris",       "( -- tris )",                            0, 1, w_tris    },
    { "camera",     "( x_mm y_mm z_mm yaw_mrad pitch_mrad -- )", 5, 0, w_camera },
    { "camera-cell","( cx cy cz yaw_mrad pitch_mrad -- )",    5, 0, w_camera_cell },
    { "look-at",    "( x_mm y_mm z_mm cx cy cz -- )",         6, 0, w_look_at },
    { "render",     "( -- )",                                 0, 0, w_render  },
};

static void py_reg_world(PyreVm *vm, PyreWorld *pw) {
    py_init(vm);
    voxel_world_init(&pw->world, 1.0f);   /* the palette lives in the world, so this is required,
                                             not just a zero: a zeroed palette renders black */
    prop_world_reset(&pw->props);         /* ... and so do the props' colours, same palette */
    pw->in_group = 0;
    vm->ctx = pw;
    for (int i = 0; i < (int)(sizeof(PYRE_TABLE) / sizeof(PYRE_TABLE[0])); i++)
        py_reg(vm, PYRE_TABLE[i].name, PYRE_TABLE[i].sig,
               PYRE_TABLE[i].nargs, PYRE_TABLE[i].nrets, PYRE_TABLE[i].fn);
}

#endif /* PYRE_WORDS_WORLD_H */
