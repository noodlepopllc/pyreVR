#ifndef VOXEL_WORLD_H
#define VOXEL_WORLD_H

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "pvr_engine.h"

#define VX_X 32
#define VX_Y 16
#define VX_Z 32
#define VX_PALETTE_COUNT 9

typedef struct {
    uint8_t  cells[VX_X][VX_Y][VX_Z]; /* 0 = Air, 1..8 = Material Palette Index */
    uint32_t palette[VX_PALETTE_COUNT];
    float    block_size;              /* World meters per voxel (e.g., 1.0f) */
} VoxelWorld;

static void voxel_world_init(VoxelWorld *vw, float block_size) {
    memset(vw, 0, sizeof(*vw));
    vw->block_size = (block_size > 0.05f) ? block_size : 1.0f;
    vw->palette[0] = 0x00000000; /* Air */
    vw->palette[1] = 0x006C7A89; /* Cobblestone Grey */
    vw->palette[2] = 0x00B84A39; /* Terracotta Brick */
    vw->palette[3] = 0x003B8C52; /* Moss / Grass */
    vw->palette[4] = 0x008C5E35; /* Timber Wood */
    vw->palette[5] = 0x00D8A838; /* Temple Gold */
    vw->palette[6] = 0x0034495E; /* Dark Slate Roof */
    vw->palette[7] = 0x00D2B48C; /* Desert Sandstone */
    vw->palette[8] = 0x002E86C1; /* Crystal / Water */
}

static int voxel_in_bounds(int x, int y, int z) {
    return (x >= 0 && x < VX_X && y >= 0 && y < VX_Y && z >= 0 && z < VX_Z);
}

static uint8_t voxel_get(const VoxelWorld *vw, int x, int y, int z) {
    if (!voxel_in_bounds(x, y, z)) return 0;
    return vw->cells[x][y][z];
}

static void voxel_set(VoxelWorld *vw, int x, int y, int z, uint8_t mat) {
    if (!voxel_in_bounds(x, y, z)) return;
    vw->cells[x][y][z] = (mat < VX_PALETTE_COUNT) ? mat : 1;
}

/* Fill the axis-aligned box spanned by two opposite corners. Corners may be given in any
   order and are clipped to the grid, so a box that hangs off an edge fills what fits.
   hollow=1 writes only the shell, which is how you raise a building shell or a room whose
   interior is already air. mat=0 carves, so the same call empties a space in one shot.
   Returns the number of cells whose material actually changed (0 = box was already like this).
   This is the primitive behind the editor's box-fill tool; because it writes the same grid
   the mesher and the physics read, filled boxes need no new collision or render code. */
static int voxel_fill_box(VoxelWorld *vw, int ax, int ay, int az,
                          int bx, int by, int bz, uint8_t mat, int hollow) {
    if (ax > bx) { int t = ax; ax = bx; bx = t; }
    if (ay > by) { int t = ay; ay = by; by = t; }
    if (az > bz) { int t = az; az = bz; bz = t; }

    if (ax < 0) ax = 0;
    if (az < 0) az = 0;
    if (ay < 0) ay = 0;
    if (bx > VX_X - 1) bx = VX_X - 1;
    if (by > VX_Y - 1) by = VX_Y - 1;
    if (bz > VX_Z - 1) bz = VX_Z - 1;
    if (ax > bx || ay > by || az > bz) return 0;

    int changed = 0;
    for (int y = ay; y <= by; y++) {
        for (int z = az; z <= bz; z++) {
            for (int x = ax; x <= bx; x++) {
                if (hollow) {
                    int shell = (x == ax || x == bx || y == ay || y == by || z == az || z == bz);
                    if (!shell) continue;
                }
                if (voxel_get(vw, x, y, z) != mat) {
                    voxel_set(vw, x, y, z, mat);
                    changed++;
                }
            }
        }
    }
    return changed;
}

static Vec3 voxel_grid_to_world(const VoxelWorld *vw, int gx, int gy, int gz) {
    float s = vw->block_size;
    return (Vec3){
        ((float)gx - (float)VX_X * 0.5f) * s,
        (float)gy * s,
        ((float)gz - (float)VX_Z * 0.5f) * s
    };
}

static void voxel_emit_quad(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, uint32_t col, int shadow) {
    pvr_submit_tri(p0, p1, p2, col, shadow);
    pvr_submit_tri(p0, p2, p3, col, shadow);
}

/* Greedy 2D rectangle merger over a 32x32 slice mask */
static void voxel_greedy_slice(const VoxelWorld *vw, uint8_t mask[32][32],
                               int u_max, int v_max, int axis, int slice, int dir) {
    float s = vw->block_size;
    float ox = -(float)VX_X * 0.5f * s;
    float oz = -(float)VX_Z * 0.5f * s;

    for (int v = 0; v < v_max; v++) {
        for (int u = 0; u < u_max; ) {
            uint8_t mat = mask[u][v];
            if (mat == 0) { u++; continue; }

            /* Expand width along U */
            int w = 1;
            while (u + w < u_max && mask[u + w][v] == mat) w++;

            /* Expand height along V */
            int h = 1;
            while (v + h < v_max) {
                int row_ok = 1;
                for (int k = 0; k < w; k++) {
                    if (mask[u + k][v + h] != mat) { row_ok = 0; break; }
                }
                if (!row_ok) break;
                h++;
            }

            /* Clear merged region in mask */
            for (int dv = 0; dv < h; dv++) {
                for (int du = 0; du < w; du++) mask[u + du][v + dv] = 0;
            }

            uint32_t col = vw->palette[mat];
            if (axis == 1) {
                /* Y-Faces (U=X, V=Z) */
                float x0 = ox + (float)u * s,       x1 = ox + (float)(u + w) * s;
                float z0 = oz + (float)v * s,       z1 = oz + (float)(v + h) * s;
                float y  = (float)(slice + (dir > 0 ? 1 : 0)) * s;
                int cast = (slice > 0) ? 1 : 0;
                if (dir > 0) voxel_emit_quad((Vec3){x0,y,z1}, (Vec3){x1,y,z1}, (Vec3){x1,y,z0}, (Vec3){x0,y,z0}, col, cast);
                else         voxel_emit_quad((Vec3){x0,y,z0}, (Vec3){x1,y,z0}, (Vec3){x1,y,z1}, (Vec3){x0,y,z1}, col, cast);
            } else if (axis == 0) {
                /* X-Faces (U=Z, V=Y) */
                float z0 = oz + (float)u * s,       z1 = oz + (float)(u + w) * s;
                float y0 = (float)v * s,            y1 = (float)(v + h) * s;
                float x  = ox + (float)(slice + (dir > 0 ? 1 : 0)) * s;
                if (dir > 0) voxel_emit_quad((Vec3){x,y0,z1}, (Vec3){x,y0,z0}, (Vec3){x,y1,z0}, (Vec3){x,y1,z1}, col, 1);
                else         voxel_emit_quad((Vec3){x,y0,z0}, (Vec3){x,y0,z1}, (Vec3){x,y1,z1}, (Vec3){x,y1,z0}, col, 1);
            } else {
                /* Z-Faces (U=X, V=Y) */
                float x0 = ox + (float)u * s,       x1 = ox + (float)(u + w) * s;
                float y0 = (float)v * s,            y1 = (float)(v + h) * s;
                float z  = oz + (float)(slice + (dir > 0 ? 1 : 0)) * s;
                if (dir > 0) voxel_emit_quad((Vec3){x0,y0,z}, (Vec3){x1,y0,z}, (Vec3){x1,y1,z}, (Vec3){x0,y1,z}, col, 1);
                else         voxel_emit_quad((Vec3){x1,y0,z}, (Vec3){x0,y0,z}, (Vec3){x0,y1,z}, (Vec3){x1,y1,z}, col, 1);
            }

            u += w;
        }
    }
}

/* Render entire voxel world using neighbor culling + 6-axis greedy quad merging */
/* Winding matters here: pvr_submit_tri derives one normal from the vertex order and clamps
   ndotl at zero, so a flipped quad renders at ambient only. Quads are ordered to face away
   from the box centre so the whole outline lights consistently. */
static void voxel_emit_quad_out(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, uint32_t col, Vec3 centre) {
    Vec3 u = { p1.x - p0.x, p1.y - p0.y, p1.z - p0.z };
    Vec3 v = { p2.x - p0.x, p2.y - p0.y, p2.z - p0.z };
    Vec3 n = { u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x };
    Vec3 m = { (p0.x + p1.x + p2.x + p3.x) * 0.25f - centre.x,
               (p0.y + p1.y + p2.y + p3.y) * 0.25f - centre.y,
               (p0.z + p1.z + p2.z + p3.z) * 0.25f - centre.z };

    if (n.x * m.x + n.y * m.y + n.z * m.z < 0.0f) voxel_emit_quad(p0, p3, p2, p1, col, 0);
    else                                          voxel_emit_quad(p0, p1, p2, p3, col, 0);
}

/* A wireframe edge as a crossed pair of thin quads. A single flat quad disappears the moment
   you orbit it edge-on, which defeats the point of an outline meant to be readable while you
   walk the cursor to the far corner. */
static void voxel_draw_edge(Vec3 a, Vec3 b, uint32_t col, Vec3 centre) {
    const float e = 0.055f;
    Vec3 d = { b.x - a.x, b.y - a.y, b.z - a.z };
    float len = (float)sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1e-6f) return;

    Vec3 dh = { d.x / len, d.y / len, d.z / len };
    float adx = dh.x < 0 ? -dh.x : dh.x, ady = dh.y < 0 ? -dh.y : dh.y, adz = dh.z < 0 ? -dh.z : dh.z;

    /* Seed the first perpendicular with the world axis least aligned to the edge. */
    Vec3 seed = (adx <= ady && adx <= adz) ? (Vec3){1, 0, 0} :
                (ady <= adz)               ? (Vec3){0, 1, 0} : (Vec3){0, 0, 1};
    float dt = seed.x * dh.x + seed.y * dh.y + seed.z * dh.z;
    Vec3 p = { seed.x - dh.x * dt, seed.y - dh.y * dt, seed.z - dh.z * dt };
    float pl = (float)sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    if (pl < 1e-6f) return;
    p.x /= pl; p.y /= pl; p.z /= pl;

    Vec3 q = { dh.y * p.z - dh.z * p.y, dh.z * p.x - dh.x * p.z, dh.x * p.y - dh.y * p.x };

    voxel_emit_quad_out((Vec3){a.x + p.x*e, a.y + p.y*e, a.z + p.z*e}, (Vec3){b.x + p.x*e, b.y + p.y*e, b.z + p.z*e},
                        (Vec3){b.x - p.x*e, b.y - p.y*e, b.z - p.z*e}, (Vec3){a.x - p.x*e, a.y - p.y*e, a.z - p.z*e}, col, centre);
    voxel_emit_quad_out((Vec3){a.x + q.x*e, a.y + q.y*e, a.z + q.z*e}, (Vec3){b.x + q.x*e, b.y + q.y*e, b.z + q.z*e},
                        (Vec3){b.x - q.x*e, b.y - q.y*e, b.z - q.z*e}, (Vec3){a.x - q.x*e, a.y - q.y*e, a.z - q.z*e}, col, centre);
}

/* Outlines the grid box spanned by two opposite corners, given in any order. Lives here rather
   than in the editor so any tool - or a headless test - can draw the same selection box. */
static void voxel_draw_box_outline(const VoxelWorld *vw, int ax, int ay, int az,
                                   int bx, int by, int bz, uint32_t col) {
    int x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax;
    int y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
    int z0 = az < bz ? az : bz, z1 = az < bz ? bz : az;

    float s   = vw->block_size;
    Vec3 lo   = voxel_grid_to_world(vw, x0, y0, z0);
    Vec3 hi   = { lo.x + (float)(x1 - x0 + 1) * s,
                  lo.y + (float)(y1 - y0 + 1) * s,
                  lo.z + (float)(z1 - z0 + 1) * s };
    Vec3 c    = { (lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f };
    Vec3 p[8] = { {lo.x,lo.y,lo.z}, {hi.x,lo.y,lo.z}, {hi.x,lo.y,hi.z}, {lo.x,lo.y,hi.z},
                  {lo.x,hi.y,lo.z}, {hi.x,hi.y,lo.z}, {hi.x,hi.y,hi.z}, {lo.x,hi.y,hi.z} };

    const int edges[12][2] = { {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4},
                               {0,4},{1,5},{2,6},{3,7} };
    for (int i = 0; i < 12; i++) voxel_draw_edge(p[edges[i][0]], p[edges[i][1]], col, c);
}

static void voxel_world_draw(const VoxelWorld *vw) {
    uint8_t mask[32][32];

    /* 1. +Y and -Y Slices */
    for (int y = 0; y < VX_Y; y++) {
        memset(mask, 0, sizeof(mask));
        for (int z = 0; z < VX_Z; z++)
            for (int x = 0; x < VX_X; x++)
                if (vw->cells[x][y][z] && voxel_get(vw, x, y + 1, z) == 0)
                    mask[x][z] = vw->cells[x][y][z];
        voxel_greedy_slice(vw, mask, VX_X, VX_Z, 1, y, +1);

        if (y > 0) {
            memset(mask, 0, sizeof(mask));
            for (int z = 0; z < VX_Z; z++)
                for (int x = 0; x < VX_X; x++)
                    if (vw->cells[x][y][z] && voxel_get(vw, x, y - 1, z) == 0)
                        mask[x][z] = vw->cells[x][y][z];
            voxel_greedy_slice(vw, mask, VX_X, VX_Z, 1, y, -1);
        }
    }

    /* 2. +X and -X Slices */
    for (int x = 0; x < VX_X; x++) {
        memset(mask, 0, sizeof(mask));
        for (int y = 0; y < VX_Y; y++)
            for (int z = 0; z < VX_Z; z++)
                if (vw->cells[x][y][z] && voxel_get(vw, x + 1, y, z) == 0)
                    mask[z][y] = vw->cells[x][y][z];
        voxel_greedy_slice(vw, mask, VX_Z, VX_Y, 0, x, +1);

        memset(mask, 0, sizeof(mask));
        for (int y = 0; y < VX_Y; y++)
            for (int z = 0; z < VX_Z; z++)
                if (vw->cells[x][y][z] && voxel_get(vw, x - 1, y, z) == 0)
                    mask[z][y] = vw->cells[x][y][z];
        voxel_greedy_slice(vw, mask, VX_Z, VX_Y, 0, x, -1);
    }

    /* 3. +Z and -Z Slices */
    for (int z = 0; z < VX_Z; z++) {
        memset(mask, 0, sizeof(mask));
        for (int y = 0; y < VX_Y; y++)
            for (int x = 0; x < VX_X; x++)
                if (vw->cells[x][y][z] && voxel_get(vw, x, y, z + 1) == 0)
                    mask[x][y] = vw->cells[x][y][z];
        voxel_greedy_slice(vw, mask, VX_X, VX_Y, 2, z, +1);

        memset(mask, 0, sizeof(mask));
        for (int y = 0; y < VX_Y; y++)
            for (int x = 0; x < VX_X; x++)
                if (vw->cells[x][y][z] && voxel_get(vw, x, y, z - 1) == 0)
                    mask[x][y] = vw->cells[x][y][z];
        voxel_greedy_slice(vw, mask, VX_X, VX_Y, 2, z, -1);
    }
}

/* Save non-empty voxels to a .level world file, pipe-delimited -- the one writer of the format */
static int save_voxel_level_txt(const char *path, const VoxelWorld *vw) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "# pyreVR Voxel Level (block_size=%.2f)\n", vw->block_size);
    fprintf(f, "S|%.3f\n", vw->block_size);
    for (int y = 0; y < VX_Y; y++) {
        for (int z = 0; z < VX_Z; z++) {
            for (int x = 0; x < VX_X; x++) {
                uint8_t m = vw->cells[x][y][z];
                if (m != 0) fprintf(f, "V|%d|%d|%d|%d\n", x, y, z, m);
            }
        }
    }
    fclose(f);
    return 1;
}

/* Load a voxel level from a .world file written above (or by a script's `save`) */
static int load_voxel_level_txt(const char *path, VoxelWorld *vw) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    voxel_world_init(vw, 1.0f);

    char line[128];
    int loaded = 0;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == 'S' && line[1] == '|') {
            float sz = 1.0f;
            if (sscanf(line + 2, "%f", &sz) == 1 && sz > 0.05f) vw->block_size = sz;
        } else if (line[0] == 'V' && line[1] == '|') {
            int x, y, z, m;
            if (sscanf(line + 2, "%d|%d|%d|%d", &x, &y, &z, &m) == 4) {
                voxel_set(vw, x, y, z, (uint8_t)m);
                loaded++;
            }
        }
    }
    fclose(f);
    return (loaded > 0);
}

#endif /* VOXEL_WORLD_H */
