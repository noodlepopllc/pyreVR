#ifndef VOXEL_WORLD_H
#define VOXEL_WORLD_H

#include <stdio.h>
#include <stdint.h>
#include <string.h>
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

/* Save non-empty voxels to pipe-delimited level.txt */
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

/* Load voxel level from level.txt */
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
