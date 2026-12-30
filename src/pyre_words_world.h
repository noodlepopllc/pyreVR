#ifndef PYRE_WORDS_WORLD_H
#define PYRE_WORDS_WORLD_H

/* pyre_words_world.h -- the level-authoring word table: voxels, stairs, camera, render, asserts.
 *
 * This is the half that knows what a voxel is; pyre_vm.h knows nothing. Every word is a thin
 * wrapper: take the script's arguments, convert, call the SAME C function the editor's buttons
 * call, push any result. No word reimplements engine behaviour, which is what makes "anything the
 * GUI can do, the script can do" true rather than aspirational -- there is one implementation of
 * each operation and both front doors go through it.
 *
 * UNITS, declared in each signature and never mixed inside one word:
 *   grid cells -- words that address the block grid
 *   millimetres, milliradians -- words that address world space (camera now, mesh placement later)
 * Keeping the two namespaces apart is what lets the language stay integer-only permanently,
 * including in a future per-frame hook where dt would arrive in ms and angles in mrad.
 *
 * Bounds are a hard ERROR here, where voxel_set/voxel_get are forgiving. In an editor, dropping a
 * mis-clicked block silently is correct. In a build script it is the worst outcome available: the
 * level builds, looks fine, and one wall is missing because a coordinate had a typo.
 */

#include "pyre_vm.h"
#include "voxel_world.h"
#include "pvr_engine.h"

/* A finished frame: the engine's own pixel array, top-down, plus which `render` produced it. The
   word table hands this to the host and never looks at it. That split is what keeps a script
   portable -- "render" means "produce this array", and whether it becomes a BMP, a PNG, a window,
   or nothing but a pixel count is the loading program's business, not the language's. A format
   mentioned in a word table is a format baked into every script. */
typedef int (*PyreFrameFn)(const uint32_t *pixels, int w, int h, int frame_index, void *user);

typedef struct {
    VoxelWorld world;
    int   frames;                  /* how many frames have been handed to the sink */
    int   render_tris;             /* triangles in the most recent render, for --stats */
    PyreFrameFn on_frame;          /* NULL = frames are produced and dropped */
    void      *frame_user;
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

/* ---------------- assertions: what turns a build script into a test ---------------- */

static int w_show(PyreVm *vm) { printf("  line %d: %ld\n", vm->line, *py_args(vm, 1)); return 1; }

static int w_assert_eq(PyreVm *vm) {
    const long *a = py_args(vm, 2);
    if (a[0] == a[1]) return 1;
    vm->failed = 1;
    snprintf(vm->error, sizeof(vm->error), "assert-eq failed: %ld != %ld (at line %d)", a[0], a[1], vm->line);
    return 0;
}

/* Reads as the claim: "count 4000 assert-le" is "count is at most 4000". */
static int w_assert_le(PyreVm *vm) {
    const long *a = py_args(vm, 2);
    if (a[0] <= a[1]) return 1;
    vm->failed = 1;
    snprintf(vm->error, sizeof(vm->error),
             "assert-le failed: %ld exceeds the stated limit %ld (at line %d)", a[0], a[1], vm->line);
    return 0;
}

static const struct { const char *name, *sig; int nargs, nrets; PyreWordFn fn; } PYRE_TABLE[] = {
    { "clear",      "( -- )",                                 0, 0, w_clear   },
    { "set",        "( x y z mat -- )",                       4, 0, w_set     },
    { "fill-box",   "( ax ay az bx by bz mat hollow -- )",    8, 0, w_fillbox },
    { "box",        "( ax ay az bx by bz mat -- )",           7, 0, w_box     },
    { "hollow-box", "( ax ay az bx by bz mat -- )",           7, 0, w_hollow  },
    { "carve",      "( ax ay az bx by bz -- )",               6, 0, w_carve   },
    { "floor",      "( x0 z0 x1 z1 mat -- )",                 5, 0, w_floor   },
    { "stairs",     "( x y z dir rise mat -- )",              6, 0, w_stairs  },
    { "get",        "( x y z -- mat )",                       3, 1, w_get     },
    { "count",      "( -- cells )",                           0, 1, w_count   },
    { "tris",       "( -- tris )",                            0, 1, w_tris    },
    { "camera",     "( x_mm y_mm z_mm yaw_mrad pitch_mrad -- )", 5, 0, w_camera },
    { "render",     "( -- )",                                 0, 0, w_render  },
    { "show",       "( n -- )",                               1, 0, w_show    },
    { "assert-eq",  "( a b -- )",                             2, 0, w_assert_eq },
    { "assert-le",  "( n limit -- )",                         2, 0, w_assert_le },
};

static void py_reg_world(PyreVm *vm, PyreWorld *pw) {
    py_init(vm);
    voxel_world_init(&pw->world, 1.0f);   /* the palette lives in the world, so this is required,
                                             not just a zero: a zeroed palette renders black */
    vm->ctx = pw;
    for (int i = 0; i < (int)(sizeof(PYRE_TABLE) / sizeof(PYRE_TABLE[0])); i++)
        py_reg(vm, PYRE_TABLE[i].name, PYRE_TABLE[i].sig,
               PYRE_TABLE[i].nargs, PYRE_TABLE[i].nrets, PYRE_TABLE[i].fn);
}

#endif /* PYRE_WORDS_WORLD_H */
