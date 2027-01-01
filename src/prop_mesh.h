#ifndef PROP_MESH_H
#define PROP_MESH_H
/* prop_mesh.h -- grouped mesh objects: a table, a chair, a plant in a pot.
 *
 * A prop is two things kept apart. A TEMPLATE is a small mesh -- vertices, the colours they are
 * drawn in, and which three of them make a triangle -- authored once in its own local millimetres
 * around its own origin. An INSTANCE is that template seen from somewhere else: a position and a
 * yaw, nothing else. A table is five boxes -- a top and four legs -- in ONE template, so it is one
 * object, and moving it moves all five at once because there is exactly one transform to apply and
 * every vertex passes through it. That is the whole of "moves as a group": not a node in a scene
 * graph to remember to keep in step, but the absence of a second transform.
 *
 * It is an EXTENSION to the voxel world rather than part of it. A table is not 76x72x14 cells of
 * timber -- that is 78 thousand voxels to store, mesh and collide for five planks -- and a chair
 * turned 30 degrees is not a staircase of cells. So props sit beside the grid, in the same frame
 * and the same depth buffer: they are submitted to the rasteriser the way a voxel face is, which
 * means a prop behind a wall is hidden by it for free and a prop in front draws over it, and the
 * mesher's face-culling (the thing that makes a solid voxel region cost one box) has no bearing
 * on them either way.
 *
 * Props are VISUAL in this version. Nothing here writes a cell, so you can walk through a table;
 * making one solid means either baking its boxes into the grid -- geometry in two places, free to
 * disagree -- or giving the physics an orientated box it does not have yet. Both are decisions
 * this file deliberately does not make.
 *
 * UNITS: millimetres everywhere, including the template's own extents, and milliradians for yaw.
 * The same namespace `camera` and the scene's `move`/`turn` use -- one origin, no grid offset --
 * so a script's number and the engine's mean the same thing once. Template-local and world
 * millimetres are the same unit seen through the instance's transform, which is the only reason
 * one template can be a hundred chairs.
 */

#include <stdio.h>
#include <stdlib.h>     /* malloc, for the transformed vertices of one instance */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "pvr_engine.h"
#include "voxel_world.h"     /* the palette, so a prop's timber is the level's timber */

#define PROP_MAX_DEFS    16     /* templates in one level */
#define PROP_MAX_VERTS  256     /* one template: 256 vertices = 10 boxes' worth of faces */
#define PROP_MAX_TRIS   768     /* ... and 6 faces a box, so 128 boxes' worth of triangles */
#define PROP_MAX_INST    64     /* placed objects in one level */
#define PROP_NAME_MAX    32
#define PROP_TRIS_PER_BOX 12

/* The box corners, as eight corners in local millimetres.
   A vertex's colour is one 32-bit value in one of two shapes, and the high bit tells them apart:
   0x1000000|palette_index is one of the level's eight materials -- the prop's timber IS the
   level's timber, so a palette change recolours the furniture with it -- and 0x0RRGGBB is an
   explicit colour for the times a prop wants one the level's eight do not cover. */
typedef struct {
    Vec3 v[PROP_MAX_VERTS];
    int  col[PROP_MAX_VERTS];
    int  tri[PROP_MAX_TRIS][3];
    int  vert_count, tri_count;
    int  want_verts, want_tris;      /* the P| line's claim, checked before the template is kept */
    char name[PROP_NAME_MAX];
} PropDef;

typedef struct {
    int   def;                       /* which template, seen from here */
    float x_mm, y_mm, z_mm;          /* where its origin sits, in world millimetres */
    float yaw_mrad;                  /* and which way it faces; 0 = as authored */
} PropInst;

typedef struct {
    PropDef  def[PROP_MAX_DEFS];
    PropInst inst[PROP_MAX_INST];
    int      def_count, inst_count;
    uint32_t palette[VX_PALETTE_COUNT];   /* the level's, copied at reset */
} PropWorld;

static void prop_world_reset(PropWorld *p) {
    memset(p, 0, sizeof *p);
    VoxelWorld seed;
    voxel_world_init(&seed, 1.0f);        /* the palette lives in the world; borrow its defaults */
    memcpy(p->palette, seed.palette, sizeof p->palette);
}

/* The grid half of `clear`: the level's cells and block size, leaving the props a script spent
   time authoring. `new "x.world"` needs this distinction -- it creates an empty LEVEL, not an
   empty run, and a script that defines a table and then says `new` expects the table to survive. */
static void voxel_grid_reset(VoxelWorld *vw) {
    uint32_t palette[VX_PALETTE_COUNT];
    memcpy(palette, vw->palette, sizeof palette);
    float block_size = vw->block_size;
    voxel_world_init(vw, block_size);
    memcpy(vw->palette, palette, sizeof palette);
}

/* Append a box to a template, in its local millimetres. Corners in any order; a zero-thickness
   extent is allowed (a plane is a valid prop, which is how a flat poster or a leaf is drawn).
   Each face gets its own four vertices rather than sharing corners with its neighbours: the
   rasteriser has no normals, so a face's shade comes from the winding of the three points it is
   given, and a shared corner would make two faces of one box shade identically. Same reason the
   voxel mesher emits per-face quads. */
static int prop_add_box(PropDef *d, int ax, int ay, int az, int bx, int by, int bz, int col) {
    int x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax;
    int y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
    int z0 = az < bz ? az : bz, z1 = az < bz ? bz : az;
    const float lo[3] = { (float)x0, (float)y0, (float)z0 };
    const float hi[3] = { (float)x1, (float)y1, (float)z1 };

    /* Six faces, each four corners wound counter-clockwise seen from OUTSIDE. */
    static const int face[6][4][3] = {
        {{0,0,0},{1,0,0},{1,0,1},{0,0,1}},   /* -Y, down   */
        {{0,1,0},{0,1,1},{1,1,1},{1,1,0}},   /* +Y, up     */
        {{0,0,0},{0,1,0},{0,1,1},{0,0,1}},   /* -X         */
        {{1,0,0},{1,0,1},{1,1,1},{1,1,0}},   /* +X         */
        {{0,0,1},{0,1,1},{1,1,1},{1,0,1}},   /* +Z         */
        {{0,0,0},{1,0,0},{1,1,0},{0,1,0}}    /* -Z         */
    };

    int need = d->vert_count + 24, need_tri = d->tri_count + 2 * 6;
    if (need > PROP_MAX_VERTS || need_tri > PROP_MAX_TRIS) return 0;

    for (int f = 0; f < 6; f++) {
        int base = d->vert_count;
        for (int c = 0; c < 4; c++) {
            const int *s = face[f][c];
            d->v[d->vert_count] = (Vec3){ s[0] ? hi[0] : lo[0], s[1] ? hi[1] : lo[1], s[2] ? hi[2] : lo[2] };
            d->col[d->vert_count] = col;
            d->vert_count++;
        }
        d->tri[d->tri_count][0] = base;     d->tri[d->tri_count][1] = base + 1;
        d->tri[d->tri_count][2] = base + 2; d->tri_count++;
        d->tri[d->tri_count][0] = base;     d->tri[d->tri_count][1] = base + 2;
        d->tri[d->tri_count][2] = base + 3; d->tri_count++;
    }
    return 1;
}

static int prop_find(const PropWorld *p, const char *name) {
    for (int i = 0; i < p->def_count; i++)
        if (!strcmp(p->def[i].name, name)) return i;
    return -1;
}

/* Draw every placed prop. Each vertex passes through the instance's yaw and then its offset --
   rotate, then translate, the one order that keeps a prop spinning about its own origin rather
   than about the level's -- and goes to the rasteriser with the rest of the frame.
   A prop casts a plane shadow the way a voxel does: the same flag, the same plane. */
static void prop_world_draw(const PropWorld *p) {
    uint32_t pal[VX_PALETTE_COUNT];
    int have_palette = (p->palette[1] | p->palette[2] | p->palette[3] | p->palette[4]) != 0;
    if (have_palette) {
        memcpy(pal, p->palette, sizeof pal);
    } else {                                  /* a memset PropWorld still draws in the right wood */
        VoxelWorld seed;
        voxel_world_init(&seed, 1.0f);
        memcpy(pal, seed.palette, sizeof pal);
    }

    for (int i = 0; i < p->inst_count; i++) {
        const PropInst *in = &p->inst[i];
        if (in->def < 0 || in->def >= p->def_count) continue;
        const PropDef *d = &p->def[in->def];

        double cy = cos((double)in->yaw_mrad / 1000.0), sy = sin((double)in->yaw_mrad / 1000.0);
        Vec3 *w = (Vec3 *)malloc(sizeof(Vec3) * (size_t)d->vert_count);
        if (!w) return;
        for (int v = 0; v < d->vert_count; v++) {
            /* Both halves are millimetres, and both have to become metres before the rasteriser
               sees them. Leaving the template's half out -- easy to do, since the place's half is
               divided in plain sight -- puts a 76 cm table 76 metres wide and 12 km away, which
               is invisible rather than wrong, and the only trace of it is a shadow on the floor. */
            const Vec3 *l = &d->v[v];
            float lx = l->x * 0.001f, ly = l->y * 0.001f, lz = l->z * 0.001f;
            w[v] = (Vec3){ lx * (float)cy + lz * (float)sy + in->x_mm / 1000.0f,
                           ly + in->y_mm / 1000.0f,
                           lz * (float)cy - lx * (float)sy + in->z_mm / 1000.0f };
        }
        for (int t = 0; t < d->tri_count; t++) {
            int c = d->col[d->tri[t][0]];
            uint32_t rgb = (c & 0x1000000) ? pal[c & 7] : (uint32_t)(c & 0xFFFFFF);
            pvr_submit_tri(w[d->tri[t][0]], w[d->tri[t][1]], w[d->tri[t][2]], rgb, 1);
        }
        free(w);
    }
}

/* ---------------------------- the .world records ----------------------------
   Props travel inside the level file, because a level with a table in it is one file: the
   template lines sit together under their own P| header, and an instance names the template
   rather than pointing at an index, so a hand-edited level stays readable. A file without a
   single P| line loads exactly as it did before props existed -- an old .world IS a valid new
   one, which is the only back-compat rule worth following. */

static int save_voxel_level_txt_props(const char *path, const VoxelWorld *vw, const PropWorld *p) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "# pyreVR Voxel Level (block_size=%.2f)\n", vw->block_size);
    fprintf(f, "S|%.3f\n", vw->block_size);
    for (int y = 0; y < VX_Y; y++)
        for (int z = 0; z < VX_Z; z++)
            for (int x = 0; x < VX_X; x++) {
                uint8_t m = vw->cells[x][y][z];
                if (m != 0) fprintf(f, "V|%d|%d|%d|%d\n", x, y, z, m);
            }

    for (int i = 0; i < p->def_count; i++) {
        const PropDef *d = &p->def[i];
        fprintf(f, "P|%s|%d|%d\n", d->name, d->vert_count, d->tri_count);
        for (int v = 0; v < d->vert_count; v++) {
            /* One address, taken once. Writing this as three `d->v[v].x` reads in one call faults
               under tcc: two (int) casts of a float member in one expression list is a shape it
               miscompiles, and the second one reads from an address it made up. */
            const Vec3 *q = &d->v[v];
            fprintf(f, "PV|%d|%d|%d|%08X\n", (int)q->x, (int)q->y, (int)q->z, (unsigned)d->col[v]);
        }
        for (int t = 0; t < d->tri_count; t++)
            fprintf(f, "PT|%d|%d|%d\n", d->tri[t][0], d->tri[t][1], d->tri[t][2]);
    }
    for (int i = 0; i < p->inst_count; i++) {
        const PropInst *in = &p->inst[i];
        if (in->def < 0 || in->def >= p->def_count) continue;
        fprintf(f, "PI|%s|%d|%d|%d|%d\n", p->def[in->def].name,
                (int)in->x_mm, (int)in->y_mm, (int)in->z_mm, (int)in->yaw_mrad);
    }
    fclose(f);
    return 1;
}

/* The lines after the grid are read into the PropWorld the caller owns. Something with room for
   the template must claim the slot first -- prop_world_add_def -- because a P| line says how much
   room a template needs and refuses one that lies about it. A template whose records turn out to
   disagree with its own header is dropped rather than kept half-built: half a chair is worse than
   no chair, because it renders and looks intentional. */
static PropDef *prop_world_add_def(PropWorld *p, const char *name, int verts, int tris) {
    if (p->def_count >= PROP_MAX_DEFS) return NULL;
    if (verts < 1 || verts > PROP_MAX_VERTS || tris < 0 || tris > PROP_MAX_TRIS) return NULL;
    PropDef *d = &p->def[p->def_count++];
    memset(d, 0, sizeof *d);
    snprintf(d->name, PROP_NAME_MAX, "%s", name);
    d->want_verts = verts;
    d->want_tris = tris;
    return d;
}

static void prop_world_reject(PropWorld *p) {   /* the slot just claimed, which did not fill out */
    if (p->def_count > 0) memset(&p->def[--p->def_count], 0, sizeof p->def[0]);
}

/* Pass one: the templates. The file's own claim about each one is checked when the next header
   arrives, and once more at the end for the last, so a template that did not fill out its own
   header is gone before anything can refer to it. */
static int prop_read_templates(FILE *f, PropWorld *p) {
    char line[1024];
    PropDef *cur = NULL;

    rewind(f);
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'P' && line[1] == '|') {
            char name[PROP_NAME_MAX];
            int verts, tris;
            if (cur && (cur->vert_count != cur->want_verts || cur->tri_count != cur->want_tris))
                prop_world_reject(p);
            cur = NULL;
            if (sscanf(line + 2, "%31[^|]|%d|%d", name, &verts, &tris) == 3) cur = prop_world_add_def(p, name, verts, tris);
        } else if (line[0] == 'P' && line[1] == 'V' && cur && cur->vert_count < PROP_MAX_VERTS) {
            int x, y, z, col;
            if (sscanf(line + 3, "%d|%d|%d|%i", &x, &y, &z, &col) == 4) {
                cur->v[cur->vert_count] = (Vec3){ (float)x, (float)y, (float)z };
                cur->col[cur->vert_count] = col;
                cur->vert_count++;
            }
        } else if (line[0] == 'P' && line[1] == 'T' && cur && cur->tri_count < PROP_MAX_TRIS) {
            int a, b, c;
            if (sscanf(line + 3, "%d|%d|%d", &a, &b, &c) == 3 &&
                a >= 0 && b >= 0 && c >= 0 &&
                a < cur->want_verts && b < cur->want_verts && c < cur->want_verts) {
                cur->tri[cur->tri_count][0] = a;
                cur->tri[cur->tri_count][1] = b;
                cur->tri[cur->tri_count][2] = c;
                cur->tri_count++;
            }
        }
    }
    if (cur && (cur->vert_count != cur->want_verts || cur->tri_count != cur->want_tris))
        prop_world_reject(p);        /* the file ended mid-template */
    return p->def_count;
}

/* Pass two, and deliberately a second look at the same file rather than the same pass: a place
   names a template, so it can only be read once every template has been accepted or thrown away.
   Read together, a level whose only chair was rejected for a bad triangle index would still keep a
   place for it -- one chair with no template, which is the disagreement this split exists to make
   impossible. */
static int prop_read_places(FILE *f, PropWorld *p) {
    char line[1024];
    int places = 0;

    rewind(f);
    while (fgets(line, sizeof line, f)) {
        if (line[0] != 'P' || line[1] != 'I') continue;
        char name[PROP_NAME_MAX];
        int x, y, z, yaw;
        if (sscanf(line + 3, "%31[^|]|%d|%d|%d|%d", name, &x, &y, &z, &yaw) == 5 &&
            p->inst_count < PROP_MAX_INST) {
            int d = prop_find(p, name);
            if (d >= 0) {
                PropInst *in = &p->inst[p->inst_count++];
                in->def = d;
                in->x_mm = (float)x; in->y_mm = (float)y; in->z_mm = (float)z;
                in->yaw_mrad = (float)yaw;
                places++;
            }
        }
    }
    return places;
}

static int load_voxel_level_props(FILE *f, PropWorld *p) {
    prop_read_templates(f, p);
    return prop_read_places(f, p);
}

/* The two ends a host calls, so the grid half and the prop half of a .world can never be read out
   of step with each other -- a level whose cells came from one file and whose furniture from
   another is a level no one authored. A file with no prop lines leaves the world with the grid it
   just loaded and nothing else, exactly as it did before props existed. */
static int load_voxel_level_txt_props(const char *path, VoxelWorld *vw, PropWorld *p) {
    if (!load_voxel_level_txt(path, vw)) return 0;
    prop_world_reset(p);                       /* palette from the freshly initialised world */
    FILE *f = fopen(path, "r");
    if (f) { load_voxel_level_props(f, p); fclose(f); }
    return 1;
}

#endif /* PROP_MESH_H */
