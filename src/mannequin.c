#include <string.h>
#include <math.h>
#include "mannequin.h"

typedef struct { float m[3][4]; } Mat43;

static float clampf_val(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float step_toward(float cur, float target, float max_delta) {
    float diff = target - cur;
    if (diff >  max_delta) return cur + max_delta;
    if (diff < -max_delta) return cur - max_delta;
    return target;
}

static Mat43 mat43_local(Vec3 t, Vec3 r) {
    float cx = (float)cos(r.x), sx = (float)sin(r.x);
    float cy = (float)cos(r.y), sy = (float)sin(r.y);
    float cz = (float)cos(r.z), sz = (float)sin(r.z);

    Mat43 out;
    out.m[0][0] =  cy * cz + sy * sx * sz;
    out.m[0][1] = -cy * sz + sy * sx * cz;
    out.m[0][2] =  sy * cx;
    out.m[0][3] =  t.x;

    out.m[1][0] =  cx * sz;
    out.m[1][1] =  cx * cz;
    out.m[1][2] = -sx;
    out.m[1][3] =  t.y;

    out.m[2][0] = -sy * cz + cy * sx * sz;
    out.m[2][1] =  sy * sz + cy * sx * cz;
    out.m[2][2] =  cy * cx;
    out.m[2][3] =  t.z;
    return out;
}

static Mat43 mat43_mul(Mat43 a, Mat43 b) {
    Mat43 out;
    int r, c;
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 3; c++) {
            out.m[r][c] = a.m[r][0] * b.m[0][c] +
                          a.m[r][1] * b.m[1][c] +
                          a.m[r][2] * b.m[2][c];
        }
        out.m[r][3] = a.m[r][0] * b.m[0][3] +
                      a.m[r][1] * b.m[1][3] +
                      a.m[r][2] * b.m[2][3] + a.m[r][3];
    }
    return out;
}

static Mat43 mat43_invert_rigid(Mat43 a) {
    Mat43 inv;
    int r, c;
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 3; c++) inv.m[r][c] = a.m[c][r];
        inv.m[r][3] = -(inv.m[r][0] * a.m[0][3] +
                        inv.m[r][1] * a.m[1][3] +
                        inv.m[r][2] * a.m[2][3]);
    }
    return inv;
}

static Vec3 mat43_point(Mat43 m, Vec3 p) {
    return (Vec3){
        m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z + m.m[0][3],
        m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z + m.m[1][3],
        m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z + m.m[2][3]
    };
}

void mannequin_init(Mannequin *m, Vec3 pos, float yaw) {
    memset(m, 0, sizeof(*m));
    m->pos         = pos;
    m->yaw         = yaw;
    m->cast_shadow = 1;
}

int mannequin_add_bone(Mannequin *m, int parent, Vec3 offset, Vec3 bone_end,
                       float radius, int default_role) {
    if (m->bone_count >= MANNEQUIN_MAX_BONES) return -1;
    int idx = m->bone_count++;
    m->bones[idx] = (BoneNode){
        .parent       = parent,
        .offset       = offset,
        .bone_end     = bone_end,
        .radius       = radius,
        .default_role = default_role,
        .min_rot      = { -3.1416f, -3.1416f, -3.1416f },
        .max_rot      = {  3.1416f,  3.1416f,  3.1416f },
        .max_vel      = 24.0f
    };
    m->active_roles[idx] = default_role;
    return idx;
}

void mannequin_set_bone_limits(Mannequin *m, int bone_idx, Vec3 min_rot, Vec3 max_rot, float max_vel) {
    if (bone_idx < 0 || bone_idx >= m->bone_count) return;
    m->bones[bone_idx].min_rot = min_rot;
    m->bones[bone_idx].max_rot = max_rot;
    m->bones[bone_idx].max_vel = max_vel;
}

void mannequin_reset_roles(Mannequin *m) {
    for (int i = 0; i < m->bone_count; i++) {
        m->active_roles[i] = m->bones[i].default_role;
    }
}

void mannequin_clamp_pose(Mannequin *m) {
    for (int i = 0; i < m->bone_count; i++) {
        const BoneNode *b = &m->bones[i];
        m->pose_rot[i].x = clampf_val(m->pose_rot[i].x, b->min_rot.x, b->max_rot.x);
        m->pose_rot[i].y = clampf_val(m->pose_rot[i].y, b->min_rot.y, b->max_rot.y);
        m->pose_rot[i].z = clampf_val(m->pose_rot[i].z, b->min_rot.z, b->max_rot.z);
    }
}

int mannequin_add_vert(Mannequin *m, Vec3 bind_pos, int b0, float w0, int b1, float w1) {
    if (m->vert_count >= MANNEQUIN_MAX_VERTS) return -1;
    int idx = m->vert_count++;
    m->verts[idx] = (SkinVertex){ bind_pos, b0, b1, w0, w1 };
    return idx;
}

void mannequin_add_tri(Mannequin *m, int i0, int i1, int i2, uint32_t color, int part_group) {
    if (m->tri_count >= MANNEQUIN_MAX_TRIS || i0 < 0 || i1 < 0 || i2 < 0) return;
    m->tris[m->tri_count++] = (SkinTri){
        (uint16_t)i0, (uint16_t)i1, (uint16_t)i2, color, part_group
    };
}

void mannequin_add_quad(Mannequin *m, int i0, int i1, int i2, int i3, uint32_t color, int part_group) {
    mannequin_add_tri(m, i0, i1, i2, color, part_group);
    mannequin_add_tri(m, i0, i2, i3, color, part_group);
}

void mannequin_apply_pose(Mannequin *m, const KeyframePose *pose) {
    mannequin_reset_roles(m);
    m->pose_root_offset = pose->root_offset;
    for (int i = 0; i < m->bone_count; i++) m->pose_rot[i] = pose->rot[i];
    mannequin_clamp_pose(m);
}

void mannequin_blend_pose(Mannequin *m, const KeyframePose *a, const KeyframePose *b, float alpha) {
    mannequin_reset_roles(m);
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    float s = alpha * alpha * (3.0f - 2.0f * alpha);

    m->pose_root_offset.x = a->root_offset.x + (b->root_offset.x - a->root_offset.x) * s;
    m->pose_root_offset.y = a->root_offset.y + (b->root_offset.y - a->root_offset.y) * s;
    m->pose_root_offset.z = a->root_offset.z + (b->root_offset.z - a->root_offset.z) * s;

    for (int i = 0; i < m->bone_count; i++) {
        m->pose_rot[i].x = a->rot[i].x + (b->rot[i].x - a->rot[i].x) * s;
        m->pose_rot[i].y = a->rot[i].y + (b->rot[i].y - a->rot[i].y) * s;
        m->pose_rot[i].z = a->rot[i].z + (b->rot[i].z - a->rot[i].z) * s;
    }
    mannequin_clamp_pose(m);
}

/* Rate-limited approach toward target. Returns 1 once every axis has come to rest
   exactly on its clamped target, so callers can end a transition when the rig physically
   settles instead of on an arbitrary timer. */
int mannequin_step_constrained(Mannequin *m, const KeyframePose *target, float dt) {
    mannequin_reset_roles(m);
    int arrived = 1;

    /* Root translation speed cap (e.g. 4.5 m/s max lunge/jump speed) */
    float max_root_step = 4.5f * dt;
    float rx = step_toward(m->pose_root_offset.x, target->root_offset.x, max_root_step);
    float ry = step_toward(m->pose_root_offset.y, target->root_offset.y, max_root_step);
    float rz = step_toward(m->pose_root_offset.z, target->root_offset.z, max_root_step);
    arrived = arrived && (rx == m->pose_root_offset.x) && (ry == m->pose_root_offset.y) &&
                         (rz == m->pose_root_offset.z);
    m->pose_root_offset = (Vec3){ rx, ry, rz };

    for (int i = 0; i < m->bone_count; i++) {
        const BoneNode *b = &m->bones[i];
        float max_step = (b->max_vel > 0.0f) ? (b->max_vel * dt) : 100.0f;

        float tx = clampf_val(target->rot[i].x, b->min_rot.x, b->max_rot.x);
        float ty = clampf_val(target->rot[i].y, b->min_rot.y, b->max_rot.y);
        float tz = clampf_val(target->rot[i].z, b->min_rot.z, b->max_rot.z);

        float nx = step_toward(m->pose_rot[i].x, tx, max_step);
        float ny = step_toward(m->pose_rot[i].y, ty, max_step);
        float nz = step_toward(m->pose_rot[i].z, tz, max_step);
        arrived = arrived && (nx == m->pose_rot[i].x) && (ny == m->pose_rot[i].y) &&
                             (nz == m->pose_rot[i].z);
        m->pose_rot[i] = (Vec3){ nx, ny, nz };
    }
    return arrived;
}

static void compute_posed_and_skin_matrices(const Mannequin *m,
                                            Mat43 out_world[MANNEQUIN_MAX_BONES],
                                            Mat43 out_skin[MANNEQUIN_MAX_BONES]) {
    Mat43 root_m = mat43_local(m->pos, (Vec3){0.0f, m->yaw, 0.0f});
    Mat43 bind_world[MANNEQUIN_MAX_BONES];

    for (int i = 0; i < m->bone_count; i++) {
        Vec3 off_posed = m->bones[i].offset;
        if (m->bones[i].parent < 0) {
            off_posed.x += m->pose_root_offset.x;
            off_posed.y += m->pose_root_offset.y;
            off_posed.z += m->pose_root_offset.z;
        }

        Mat43 loc_bind  = mat43_local(m->bones[i].offset, (Vec3){0, 0, 0});
        Mat43 loc_posed = mat43_local(off_posed, m->pose_rot[i]);

        if (m->bones[i].parent < 0) {
            bind_world[i] = loc_bind;
            out_world[i]  = mat43_mul(root_m, loc_posed);
        } else {
            int p = m->bones[i].parent;
            bind_world[i] = mat43_mul(bind_world[p], loc_bind);
            out_world[i]  = mat43_mul(out_world[p], loc_posed);
        }

        if (out_skin) {
            out_skin[i] = mat43_mul(out_world[i], mat43_invert_rigid(bind_world[i]));
        }
    }
}

void mannequin_update_fk(Mannequin *m) {
    Mat43 world_m[MANNEQUIN_MAX_BONES];
    compute_posed_and_skin_matrices(m, world_m, NULL);

    for (int i = 0; i < m->bone_count; i++) {
        m->world_base[i] = mat43_point(world_m[i], (Vec3){0, 0, 0});
        m->world_tip[i]  = mat43_point(world_m[i], m->bones[i].bone_end);
    }
}

void mannequin_draw(const Mannequin *m) {
    Mat43 world_m[MANNEQUIN_MAX_BONES];
    Mat43 skin_m[MANNEQUIN_MAX_BONES];
    Vec3  skinned_verts[MANNEQUIN_MAX_VERTS];

    compute_posed_and_skin_matrices(m, world_m, skin_m);

    for (int i = 0; i < m->vert_count; i++) {
        const SkinVertex *v = &m->verts[i];
        Vec3 p0 = mat43_point(skin_m[v->b0], v->bind_pos);
        if (v->w1 > 0.001f) {
            Vec3 p1 = mat43_point(skin_m[v->b1], v->bind_pos);
            skinned_verts[i] = (Vec3){
                p0.x * v->w0 + p1.x * v->w1,
                p0.y * v->w0 + p1.y * v->w1,
                p0.z * v->w0 + p1.z * v->w1
            };
        } else {
            skinned_verts[i] = p0;
        }
    }

    for (int i = 0; i < m->tri_count; i++) {
        const SkinTri *t = &m->tris[i];
        uint32_t col = m->flash_rgb ? m->flash_rgb : t->color;
        pvr_submit_tri(skinned_verts[t->i0], skinned_verts[t->i1], skinned_verts[t->i2],
                       col, m->cast_shadow);
    }
}

static float segment_dist_sq(Vec3 p1, Vec3 q1, Vec3 p2, Vec3 q2, Vec3 *mid_out) {
    Vec3 d1 = { q1.x - p1.x, q1.y - p1.y, q1.z - p1.z };
    Vec3 d2 = { q2.x - p2.x, q2.y - p2.y, q2.z - p2.z };
    Vec3 r  = { p1.x - p2.x, p1.y - p2.y, p1.z - p2.z };

    float a = d1.x*d1.x + d1.y*d1.y + d1.z*d1.z;
    float e = d2.x*d2.x + d2.y*d2.y + d2.z*d2.z;
    float f = d2.x*r.x  + d2.y*r.y  + d2.z*r.z;
    float s = 0.0f, t = 0.0f;

    if (a <= 1e-6f && e <= 1e-6f) { *mid_out = p1; return r.x*r.x + r.y*r.y + r.z*r.z; }
    if (a <= 1e-6f) {
        t = f / e; if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
    } else {
        float c = d1.x*r.x + d1.y*r.y + d1.z*r.z;
        if (e <= 1e-6f) {
            s = -c / a; if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
        } else {
            float b = d1.x*d2.x + d1.y*d2.y + d1.z*d2.z;
            float denom = a * e - b * b;
            s = (denom != 0.0f) ? ((b * f - c * e) / denom) : 0.0f;
            if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = -c / a; if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f; }
            else if (t > 1.0f) { t = 1.0f; s = (b - c) / a; if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f; }
        }
    }

    Vec3 c1 = { p1.x + d1.x * s, p1.y + d1.y * s, p1.z + d1.z * s };
    Vec3 c2 = { p2.x + d2.x * t, p2.y + d2.y * t, p2.z + d2.z * t };
    *mid_out = (Vec3){ (c1.x + c2.x) * 0.5f, (c1.y + c2.y) * 0.5f, (c1.z + c2.z) * 0.5f };

    float dx = c1.x - c2.x, dy = c1.y - c2.y, dz = c1.z - c2.z;
    return dx*dx + dy*dy + dz*dz;
}

HitResult mannequin_check_hits(const Mannequin *attacker, const Mannequin *defender) {
    HitResult res = { 0, -1, -1, {0, 0, 0} };

    for (int i = 0; i < attacker->bone_count; i++) {
        if (attacker->active_roles[i] != BONE_COLLIDE_HITBOX) continue;
        for (int j = 0; j < defender->bone_count; j++) {
            if (defender->active_roles[j] != BONE_COLLIDE_HURTBOX) continue;
            float sum_r = attacker->bones[i].radius + defender->bones[j].radius;
            Vec3 impact;
            float d2 = segment_dist_sq(attacker->world_base[i], attacker->world_tip[i],
                                       defender->world_base[j], defender->world_tip[j], &impact);
            if (d2 <= sum_r * sum_r) {
                res.hit = 1; res.attacker_bone = i; res.defender_bone = j; res.impact_point = impact;
                return res;
            }
        }
    }
    return res;
}
