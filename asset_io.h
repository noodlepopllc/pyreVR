#ifndef ASSET_IO_H
#define ASSET_IO_H

#include <stdio.h>
#include <string.h>
#include "mannequin.h"

#ifndef MAX_TIMELINE_KEYS
#define MAX_TIMELINE_KEYS 8
#endif

typedef struct {
    KeyframePose pose;
    float        duration;
    int          accel_curve;
    int          cancellable;
    int          bone_roles[MANNEQUIN_MAX_BONES];
} TimelineKey;

/* --- Character Save / Load (character.txt) --- */

static int save_character_txt(const char *path, const Mannequin *m) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "# Mannequin Skinned Mesh (%d bones, %d verts, %d tris)\n",
            m->bone_count, m->vert_count, m->tri_count);
    for (int i = 0; i < m->bone_count; i++) {
        const BoneNode *b = &m->bones[i];
        fprintf(f, "B|%d|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%d\n",
                b->parent, b->offset.x, b->offset.y, b->offset.z,
                b->bone_end.x, b->bone_end.y, b->bone_end.z, b->radius, b->collide_role);
    }
    for (int i = 0; i < m->vert_count; i++) {
        const SkinVertex *v = &m->verts[i];
        fprintf(f, "V|%.3f|%.3f|%.3f|%d|%.2f|%d|%.2f\n",
                v->bind_pos.x, v->bind_pos.y, v->bind_pos.z, v->b0, v->w0, v->b1, v->w1);
    }
    for (int i = 0; i < m->tri_count; i++) {
        const SkinTri *t = &m->tris[i];
        fprintf(f, "T|%d|%d|%d|%08X|%d\n", t->i0, t->i1, t->i2, t->color, t->part_group);
    }
    fclose(f);
    return 1;
}

static int load_character_txt(const char *path, Mannequin *m, Vec3 pos, float yaw) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    mannequin_init(m, pos, yaw);

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (line[0] == 'B' && line[1] == '|') {
            int par, role;
            Vec3 off, end;
            float rad;
            if (sscanf(line + 2, "%d|%f|%f|%f|%f|%f|%f|%f|%d",
                       &par, &off.x, &off.y, &off.z, &end.x, &end.y, &end.z, &rad, &role) == 9) {
                mannequin_add_bone(m, par, off, end, rad, role);
            }
        } else if (line[0] == 'V' && line[1] == '|') {
            Vec3 p; int b0, b1; float w0, w1;
            if (sscanf(line + 2, "%f|%f|%f|%d|%f|%d|%f", &p.x, &p.y, &p.z, &b0, &w0, &b1, &w1) == 7) {
                mannequin_add_vert(m, p, b0, w0, b1, w1);
            }
        } else if (line[0] == 'T' && line[1] == '|') {
            int i0, i1, i2, grp; unsigned int col;
            if (sscanf(line + 2, "%d|%d|%d|%x|%d", &i0, &i1, &i2, &col, &grp) == 5) {
                mannequin_add_tri(m, i0, i1, i2, (uint32_t)col, grp);
            }
        }
    }
    fclose(f);
    return (m->bone_count > 0 && m->tri_count > 0);
}

/* --- Animation Clip Save / Load (anim_clip.txt) --- */

static int save_timeline_txt(const char *path, const TimelineKey *keys, int count) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "# Timeline Clip (%d keyframes)\n", count);
    fprintf(f, "# K|duration|ease|cancellable|root_x|root_y|root_z|roles(16)|rot0(x,y,z)|...|rot15(x,y,z)\n");

    for (int k = 0; k < count; k++) {
        fprintf(f, "K|%.3f|%d|%d|%.3f|%.3f|%.3f|",
                keys[k].duration, keys[k].accel_curve, keys[k].cancellable,
                keys[k].pose.root_offset.x, keys[k].pose.root_offset.y, keys[k].pose.root_offset.z);

        for (int b = 0; b < MANNEQUIN_MAX_BONES; b++) {
            fprintf(f, "%d%s", keys[k].bone_roles[b], (b < MANNEQUIN_MAX_BONES - 1) ? "," : "|");
        }
        for (int b = 0; b < MANNEQUIN_MAX_BONES; b++) {
            fprintf(f, "%.3f,%.3f,%.3f%s",
                    keys[k].pose.rot[b].x, keys[k].pose.rot[b].y, keys[k].pose.rot[b].z,
                    (b < MANNEQUIN_MAX_BONES - 1) ? "|" : "\n");
        }
    }
    fclose(f);
    return 1;
}

static int load_timeline_txt(const char *path, TimelineKey *keys, int *out_count) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;

    int count = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f) && count < MAX_TIMELINE_KEYS) {
        if (line[0] != 'K' || line[1] != '|') continue;

        TimelineKey tk;
        memset(&tk, 0, sizeof(tk));
        char *p = line + 2;

        if (sscanf(p, "%f|%d|%d|%f|%f|%f|",
                   &tk.duration, &tk.accel_curve, &tk.cancellable,
                   &tk.pose.root_offset.x, &tk.pose.root_offset.y, &tk.pose.root_offset.z) != 6) {
            continue;
        }

        /* Advance past the 6 header fields to the roles list */
        for (int skip = 0; skip < 6 && p; skip++) {
            p = strchr(p, '|');
            if (p) p++;
        }
        if (!p) continue;

        /* Parse 16 comma-separated bone collision roles */
        for (int b = 0; b < MANNEQUIN_MAX_BONES; b++) {
            sscanf(p, "%d", &tk.bone_roles[b]);
            if (b < MANNEQUIN_MAX_BONES - 1) {
                p = strchr(p, ',');
                if (!p) break;
                p++;
            }
        }

        /* Advance past '|' to the 16 bone (rx,ry,rz) triples */
        p = strchr(p, '|');
        if (!p) continue;
        p++;

        for (int b = 0; b < MANNEQUIN_MAX_BONES; b++) {
            sscanf(p, "%f,%f,%f", &tk.pose.rot[b].x, &tk.pose.rot[b].y, &tk.pose.rot[b].z);
            if (b < MANNEQUIN_MAX_BONES - 1) {
                p = strchr(p, '|');
                if (!p) break;
                p++;
            }
        }

        keys[count++] = tk;
    }

    fclose(f);
    if (count > 0) *out_count = count;
    return (count > 0);
}

#endif /* ASSET_IO_H */
