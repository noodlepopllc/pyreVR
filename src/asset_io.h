#ifndef ASSET_IO_H
#define ASSET_IO_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mannequin.h"

/* Storage capacity for every clip array. The editor runs in either an 8-slot or a 16-slot
   mode at runtime (see char_editor.c key_limit), so 8-slot timelines stay simple while
   longer combos, walk cycles and multi-stage throws have room to breathe. */
#ifndef MAX_TIMELINE_KEYS
#define MAX_TIMELINE_KEYS 16
#endif

/* ------------------------------- Asset locations -------------------------------
   Every asset is addressed by a bare name in the current working directory, so running
   an app from a project folder needs no configuration at all. When you want the files
   somewhere else without adding command-line arguments to every tool, set the PYRE_DATA
   environment variable to a directory and all reads and writes follow it.

   Precedence: explicit path argument > PYRE_DATA directory > bare name in the CWD.
   Returns override_path or default_name unchanged when no directory is configured, so
   the unconfigured case is byte-identical to the old hardcoded names. */
#define PYRE_DATA_ENV  "PYRE_DATA"
#define PYRE_PATH_MAX  512

static const char *asset_path(const char *override_path, const char *default_name,
                              char *out, size_t out_size) {
    if (override_path && override_path[0]) return override_path;

    const char *dir = getenv(PYRE_DATA_ENV);
    if (!dir || !dir[0]) return default_name;

    size_t dlen = strlen(dir), nlen = strlen(default_name);
    if (dlen + nlen + 2 >= out_size) return default_name; /* no room: stay in the CWD */

    memcpy(out, dir, dlen);
    if (dlen && out[dlen - 1] != '/' && out[dlen - 1] != '\\') out[dlen++] = '/';
    memcpy(out + dlen, default_name, nlen + 1); /* +1 copies the terminator */
    return out;
}

/* True when PYRE_DATA redirects assets away from the current directory. */
static int asset_dir_override(void) {
    const char *dir = getenv(PYRE_DATA_ENV);
    return dir && dir[0];
}

typedef struct {
    KeyframePose pose;
    float        duration;
    int          accel_curve;
    int          cancellable;
    int          bone_roles[MANNEQUIN_MAX_BONES];
} TimelineKey;

static int save_character_txt(const char *path, const Mannequin *m) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fprintf(f, "# Mannequin Skinned Mesh (%d bones, %d verts, %d tris)\n",
            m->bone_count, m->vert_count, m->tri_count);
    fprintf(f, "# B|par|ox|oy|oz|ex|ey|ez|rad|def_role|minx|miny|minz|maxx|maxy|maxz|max_vel\n");
    for (int i = 0; i < m->bone_count; i++) {
        const BoneNode *b = &m->bones[i];
        fprintf(f, "B|%d|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%d|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%.2f\n",
                b->parent, b->offset.x, b->offset.y, b->offset.z,
                b->bone_end.x, b->bone_end.y, b->bone_end.z, b->radius, b->default_role,
                b->min_rot.x, b->min_rot.y, b->min_rot.z,
                b->max_rot.x, b->max_rot.y, b->max_rot.z, b->max_vel);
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

    char line[320];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (line[0] == 'B' && line[1] == '|') {
            int par, role;
            Vec3 off, end, rmin, rmax;
            float rad, mvel;
            int n = sscanf(line + 2, "%d|%f|%f|%f|%f|%f|%f|%f|%d|%f|%f|%f|%f|%f|%f|%f",
                           &par, &off.x, &off.y, &off.z, &end.x, &end.y, &end.z, &rad, &role,
                           &rmin.x, &rmin.y, &rmin.z, &rmax.x, &rmax.y, &rmax.z, &mvel);
            if (n >= 9) {
                int idx = mannequin_add_bone(m, par, off, end, rad, role);
                if (n == 16) mannequin_set_bone_limits(m, idx, rmin, rmax, mvel);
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

/* Loads at most max_keys keyframes; a longer file is silently truncated to that many. */
static int load_timeline_txt_n(const char *path, TimelineKey *keys, int *out_count, int max_keys) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (max_keys > MAX_TIMELINE_KEYS) max_keys = MAX_TIMELINE_KEYS;
    if (max_keys < 1) max_keys = 1;

    int count = 0, saw_header = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f) && count < max_keys) {
        /* The header line identifies the format; a file that has it and no keyframes is a
           valid EMPTY clip -- a clip an editor or `new` just created -- not a failed load.
           Success therefore means "this is a clip file", not "this clip has keys". */
        if (line[0] == '#' && strstr(line, "Timeline Clip")) saw_header = 1;
        if (line[0] != 'K' || line[1] != '|') continue;

        TimelineKey tk;
        memset(&tk, 0, sizeof(tk));
        char *p = line + 2;

        if (sscanf(p, "%f|%d|%d|%f|%f|%f|",
                   &tk.duration, &tk.accel_curve, &tk.cancellable,
                   &tk.pose.root_offset.x, &tk.pose.root_offset.y, &tk.pose.root_offset.z) != 6) {
            continue;
        }

        for (int skip = 0; skip < 6 && p; skip++) {
            p = strchr(p, '|');
            if (p) p++;
        }
        if (!p) continue;

        /* The roles field is bounded by its own terminating '|'. Walking commas instead lets a
           short list run off the end of the field with two bad outcomes: a line truncated inside
           the field dereferences NULL and crashes, and a merely short list keeps matching commas
           inside the rotation triples, so every angle after that point is read from the wrong
           offset and silently comes out wrong. Entries that are not present stay 0 (NONE), since
           tk was memset above. */
        char *roles_end = strchr(p, '|');
        if (!roles_end) continue;
        int rb = 0;
        while (p < roles_end && rb < MANNEQUIN_MAX_BONES) {
            char *e;
            long v = strtol(p, &e, 10);
            if (e == p) break;
            tk.bone_roles[rb++] = (int)v;
            p = e;
            if (p < roles_end && *p == ',') p++;
            else break;
        }
        p = roles_end + 1;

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
    /* A keyframe file either announces itself with the header or carries keys; a plain text
       file with neither is not a clip, which is what the old "count > 0" was approximating. */
    *out_count = count;
    return saw_header || count > 0;
}

/* Convenience: fill the whole array capacity. */
static int load_timeline_txt(const char *path, TimelineKey *keys, int *out_count) {
    return load_timeline_txt_n(path, keys, out_count, MAX_TIMELINE_KEYS);
}

/* Total keyframe records in a clip file, ignoring array capacity. Lets callers report
   whether a load was truncated by their active slot count. -1 if unreadable. */
static int timeline_txt_key_count(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int n = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == 'K' && line[1] == '|') n++;
    }
    fclose(f);
    return n;
}

#endif /* ASSET_IO_H */
