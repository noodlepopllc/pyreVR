#ifndef HUMANOID_DATA_H
#define HUMANOID_DATA_H

#include <math.h>
#include "mannequin.h"

enum {
    B_PELVIS = 0, B_TORSO, B_HEAD,
    B_L_SH, B_L_EL, B_L_HAND,
    B_R_SH, B_R_EL, B_R_HAND,
    B_L_HIP, B_L_KNEE, B_L_FOOT,
    B_R_HIP, B_R_KNEE, B_R_FOOT,
    B_WEAPON
};

enum {
    GROUP_HEAD = 0, GROUP_TORSO, GROUP_PELVIS,
    GROUP_ARMS, GROUP_HANDS, GROUP_LEGS, GROUP_FEET, GROUP_WEAPON,
    GROUP_COUNT
};

static const char *HUMANOID_GROUP_NAMES[GROUP_COUNT] = {
    "Head", "Torso", "Pelvis", "Arms", "Hands", "Legs", "Feet", "Right-Hand Prop"
};

static const char *HUMANOID_BONE_NAMES[16] = {
    "0:Pelvis(Root)", "1:Torso", "2:Head",
    "3:L_Shoulder", "4:L_Elbow", "5:L_Hand",
    "6:R_Shoulder", "7:R_Elbow", "8:R_Hand",
    "9:L_Hip", "10:L_Knee", "11:L_Foot",
    "12:R_Hip", "13:R_Knee", "14:R_Foot",
    "15:Weapon"
};

#define HUMANOID_PALETTE_COUNT 10
static const uint32_t HUMANOID_PALETTE[HUMANOID_PALETTE_COUNT] = {
    0x008A929A, 0x00F0F4FF, 0x002B58DE, 0x00D83030, 0x00F2C14E,
    0x002A323D, 0x002E9E6B, 0x00F2B888, 0x00C68652, 0x006E4730
};

typedef struct {
    int   color_idx[GROUP_COUNT];
    int   variant[GROUP_COUNT];
    float scale[GROUP_COUNT];
} HumanoidConfig;

static const KeyframePose POSE_IDLE = {
    .root_offset = { 0.00f, -0.02f, 0.00f },
    .rot = {
        [B_PELVIS] = { 0.02f, -0.12f,  0.00f}, [B_TORSO]  = { 0.04f,  0.12f,  0.00f}, [B_HEAD]   = {-0.04f, 0.00f, 0.00f},
        [B_L_SH]   = {-0.12f,  0.05f, -0.08f}, [B_L_EL]   = {-0.28f,  0.00f,  0.00f}, [B_L_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_R_SH]   = {-0.10f, -0.05f,  0.08f}, [B_R_EL]   = {-0.32f,  0.00f,  0.00f}, [B_R_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_L_HIP]  = {-0.14f,  0.06f, -0.04f}, [B_L_KNEE] = { 0.22f,  0.00f,  0.00f}, [B_L_FOOT] = {-0.08f, 0.00f, 0.00f},
        [B_R_HIP]  = { 0.12f, -0.08f,  0.04f}, [B_R_KNEE] = { 0.20f,  0.00f,  0.00f}, [B_R_FOOT] = {-0.32f, 0.00f, 0.00f},
        [B_WEAPON] = { 1.40f,  0.00f,  0.00f}
    }
};

static const KeyframePose POSE_JAB = {
    .root_offset = { 0.00f, -0.08f, 0.36f },
    .rot = {
        [B_PELVIS] = { 0.08f,  0.30f,  0.00f}, [B_TORSO]  = { 0.14f, -0.45f,  0.05f}, [B_HEAD]   = {-0.14f, 0.18f, 0.00f},
        [B_L_SH]   = {-1.55f, -0.08f, -0.05f}, [B_L_EL]   = {-0.12f,  0.00f,  0.00f}, [B_L_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_R_SH]   = {-0.25f, -0.35f,  0.25f}, [B_R_EL]   = {-2.15f,  0.00f,  0.00f}, [B_R_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_L_HIP]  = {-0.55f,  0.05f, -0.05f}, [B_L_KNEE] = { 0.68f,  0.00f,  0.00f}, [B_L_FOOT] = {-0.13f, 0.00f, 0.00f},
        [B_R_HIP]  = { 0.45f, -0.10f,  0.06f}, [B_R_KNEE] = { 0.38f,  0.00f,  0.00f}, [B_R_FOOT] = {-0.83f, 0.00f, 0.00f},
        [B_WEAPON] = { 1.20f,  0.00f,  0.00f}
    }
};

static const KeyframePose POSE_KICK = {
    .root_offset = { 0.00f, -0.05f, 0.28f },
    .rot = {
        [B_PELVIS] = {-0.18f, -0.55f, -0.25f}, [B_TORSO]  = {-0.22f,  0.35f, -0.20f}, [B_HEAD]   = { 0.25f, 0.22f, 0.15f},
        [B_L_SH]   = {-0.65f,  0.30f, -0.35f}, [B_L_EL]   = {-1.60f,  0.00f,  0.00f}, [B_L_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_R_SH]   = { 0.25f, -0.25f,  0.45f}, [B_R_EL]   = {-1.10f,  0.00f,  0.00f}, [B_R_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_L_HIP]  = {-1.72f,  0.15f, -0.20f}, [B_L_KNEE] = { 0.12f,  0.00f,  0.00f}, [B_L_FOOT] = { 0.45f, 0.00f, 0.00f},
        [B_R_HIP]  = { 0.10f, -0.10f,  0.22f}, [B_R_KNEE] = { 0.22f,  0.00f,  0.00f}, [B_R_FOOT] = {-0.32f, 0.00f, 0.00f},
        [B_WEAPON] = { 1.57f,  0.00f,  0.00f}
    }
};

static const KeyframePose POSE_BLOCK = {
    .root_offset = { 0.00f, -0.12f, -0.18f },
    .rot = {
        [B_PELVIS] = { 0.12f, -0.10f,  0.00f}, [B_TORSO]  = { 0.20f,  0.10f,  0.00f}, [B_HEAD]   = { 0.15f, 0.00f, 0.00f},
        [B_L_SH]   = {-1.15f,  0.45f, -0.10f}, [B_L_EL]   = {-2.15f,  0.00f,  0.00f}, [B_L_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_R_SH]   = {-1.10f, -0.45f,  0.10f}, [B_R_EL]   = {-2.15f,  0.00f,  0.00f}, [B_R_HAND] = { 0.00f, 0.00f, 0.00f},
        [B_L_HIP]  = {-0.62f,  0.10f, -0.08f}, [B_L_KNEE] = { 0.85f,  0.00f,  0.00f}, [B_L_FOOT] = {-0.23f, 0.00f, 0.00f},
        [B_R_HIP]  = { 0.42f, -0.12f,  0.08f}, [B_R_KNEE] = { 0.68f,  0.00f,  0.00f}, [B_R_FOOT] = {-1.10f, 0.00f, 0.00f},
        [B_WEAPON] = { 0.40f,  0.00f,  0.00f}
    }
};

static void humanoid_apply_anatomical_limits(Mannequin *m) {
    mannequin_set_bone_limits(m, B_PELVIS, (Vec3){-0.45f,-0.80f,-0.45f}, (Vec3){ 0.45f, 0.80f, 0.45f},  7.0f);
    mannequin_set_bone_limits(m, B_TORSO,  (Vec3){-0.45f,-0.85f,-0.45f}, (Vec3){ 0.75f, 0.85f, 0.45f},  9.0f);
    mannequin_set_bone_limits(m, B_HEAD,   (Vec3){-0.65f,-1.15f,-0.55f}, (Vec3){ 0.65f, 1.15f, 0.55f}, 14.0f);

    mannequin_set_bone_limits(m, B_L_SH,   (Vec3){-2.60f,-1.10f,-1.40f}, (Vec3){ 1.10f, 1.20f, 0.35f}, 16.0f);
    mannequin_set_bone_limits(m, B_L_EL,   (Vec3){-2.45f,-0.05f,-0.05f}, (Vec3){ 0.00f, 0.05f, 0.05f}, 22.0f);
    mannequin_set_bone_limits(m, B_L_HAND, (Vec3){-0.80f,-0.50f,-0.40f}, (Vec3){ 0.80f, 0.50f, 0.40f}, 25.0f);

    mannequin_set_bone_limits(m, B_R_SH,   (Vec3){-2.60f,-1.20f,-0.35f}, (Vec3){ 1.10f, 1.10f, 1.40f}, 16.0f);
    mannequin_set_bone_limits(m, B_R_EL,   (Vec3){-2.45f,-0.05f,-0.05f}, (Vec3){ 0.00f, 0.05f, 0.05f}, 22.0f);
    mannequin_set_bone_limits(m, B_R_HAND, (Vec3){-0.80f,-0.50f,-0.40f}, (Vec3){ 0.80f, 0.50f, 0.40f}, 25.0f);

    mannequin_set_bone_limits(m, B_L_HIP,  (Vec3){-2.10f,-0.65f,-0.85f}, (Vec3){ 0.85f, 0.65f, 0.30f}, 14.0f);
    mannequin_set_bone_limits(m, B_L_KNEE, (Vec3){ 0.00f,-0.05f,-0.05f}, (Vec3){ 2.40f, 0.05f, 0.05f}, 20.0f);
    mannequin_set_bone_limits(m, B_L_FOOT, (Vec3){-0.75f,-0.35f,-0.30f}, (Vec3){ 0.85f, 0.35f, 0.30f}, 22.0f);

    mannequin_set_bone_limits(m, B_R_HIP,  (Vec3){-2.10f,-0.65f,-0.30f}, (Vec3){ 0.85f, 0.65f, 0.85f}, 14.0f);
    mannequin_set_bone_limits(m, B_R_KNEE, (Vec3){ 0.00f,-0.05f,-0.05f}, (Vec3){ 2.40f, 0.05f, 0.05f}, 20.0f);
    mannequin_set_bone_limits(m, B_R_FOOT, (Vec3){-0.75f,-0.35f,-0.30f}, (Vec3){ 0.85f, 0.35f, 0.30f}, 22.0f);

    mannequin_set_bone_limits(m, B_WEAPON, (Vec3){-3.14f,-3.14f,-3.14f}, (Vec3){ 3.14f, 3.14f, 3.14f}, 28.0f);
}

static void hd_hex_ring(Mannequin *m, int out[6], float y, float w_side, float w_front,
                        float z_front, float z_back, int b0, float w0, int b1, float w1) {
    out[0] = mannequin_add_vert(m, (Vec3){ w_front, y, z_front}, b0, w0, b1, w1);
    out[1] = mannequin_add_vert(m, (Vec3){-w_front, y, z_front}, b0, w0, b1, w1);
    out[2] = mannequin_add_vert(m, (Vec3){-w_side,  y, (z_front + z_back) * 0.45f}, b0, w0, b1, w1);
    out[3] = mannequin_add_vert(m, (Vec3){-w_front * 0.85f, y, z_back}, b0, w0, b1, w1);
    out[4] = mannequin_add_vert(m, (Vec3){ w_front * 0.85f, y, z_back}, b0, w0, b1, w1);
    out[5] = mannequin_add_vert(m, (Vec3){ w_side,  y, (z_front + z_back) * 0.45f}, b0, w0, b1, w1);
}

static void hd_stitch_hex(Mannequin *m, const int r0[6], const int r1[6], uint32_t col, int grp) {
    for (int i = 0; i < 6; i++) {
        int n = (i + 1) % 6;
        mannequin_add_quad(m, r0[i], r1[i], r1[n], r0[n], col, grp);
    }
}

static void hd_quad_ring(Mannequin *m, int out[4], Vec3 c, float rx, float rz_f, float rz_b,
                         int b0, float w0, int b1, float w1) {
    out[0] = mannequin_add_vert(m, (Vec3){c.x,      c.y, c.z + rz_f}, b0, w0, b1, w1);
    out[1] = mannequin_add_vert(m, (Vec3){c.x - rx, c.y, c.z},        b0, w0, b1, w1);
    out[2] = mannequin_add_vert(m, (Vec3){c.x,      c.y, c.z - rz_b}, b0, w0, b1, w1);
    out[3] = mannequin_add_vert(m, (Vec3){c.x + rx, c.y, c.z},        b0, w0, b1, w1);
}

static void hd_stitch_quad(Mannequin *m, const int r0[4], const int r1[4], uint32_t col, int grp) {
    int upward = (m->verts[r1[0]].bind_pos.y > m->verts[r0[0]].bind_pos.y);
    for (int i = 0; i < 4; i++) {
        int n = (i + 1) & 3;
        if (upward) mannequin_add_quad(m, r0[i], r1[i], r1[n], r0[n], col, grp);
        else        mannequin_add_quad(m, r0[i], r0[n], r1[n], r1[i], col, grp);
    }
}

static void humanoid_build_skinned(Mannequin *m, Vec3 pos, float yaw, const HumanoidConfig *cfg) {
    mannequin_init(m, pos, yaw);

    uint32_t c_pelvis = HUMANOID_PALETTE[cfg->color_idx[GROUP_PELVIS]];
    uint32_t c_torso  = HUMANOID_PALETTE[cfg->color_idx[GROUP_TORSO]];
    uint32_t c_head   = HUMANOID_PALETTE[cfg->color_idx[GROUP_HEAD]];
    uint32_t c_arms   = HUMANOID_PALETTE[cfg->color_idx[GROUP_ARMS]];
    uint32_t c_hands  = HUMANOID_PALETTE[cfg->color_idx[GROUP_HANDS]];
    uint32_t c_legs   = HUMANOID_PALETTE[cfg->color_idx[GROUP_LEGS]];
    uint32_t c_feet   = HUMANOID_PALETTE[cfg->color_idx[GROUP_FEET]];
    uint32_t c_weap   = HUMANOID_PALETTE[cfg->color_idx[GROUP_WEAPON]];

    float sp = cfg->scale[GROUP_PELVIS], st = cfg->scale[GROUP_TORSO], sh = cfg->scale[GROUP_HEAD];
    float sa = cfg->scale[GROUP_ARMS],   shd= cfg->scale[GROUP_HANDS];
    float sl = cfg->scale[GROUP_LEGS],   sf = cfg->scale[GROUP_FEET],  sw = cfg->scale[GROUP_WEAPON];

    int v_head   = cfg->variant[GROUP_HEAD];
    int v_torso  = cfg->variant[GROUP_TORSO];
    int v_pelvis = cfg->variant[GROUP_PELVIS];
    int v_arms   = cfg->variant[GROUP_ARMS];
    int v_hands  = cfg->variant[GROUP_HANDS];
    int v_legs   = cfg->variant[GROUP_LEGS];
    int v_feet   = cfg->variant[GROUP_FEET];

    float sh_x     = ((v_torso == 1) ? 0.21f : ((v_torso == 2) ? 0.29f : 0.25f)) * st;
    float waist_w  = ((v_torso == 1) ? 0.13f : ((v_torso == 2) ? 0.19f : 0.16f)) * st;
    float chest_w  = ((v_torso == 1) ? 0.18f : ((v_torso == 2) ? 0.27f : 0.23f)) * st;
    float chest_zf = ((v_torso == 1) ? 0.145f: ((v_torso == 2) ? 0.16f : 0.13f)) * st;

    float hip_x    = ((v_pelvis == 1) ? 0.125f : 0.11f) * sp;
    float hip_w    = ((v_pelvis == 1) ? 0.215f : ((v_pelvis == 2) ? 0.23f : 0.18f)) * sp;

    float arm_sc   = (v_arms == 1) ? 1.25f : ((v_arms == 2) ? 0.80f : 1.00f);
    float hand_sc  = (v_hands == 1)? 1.35f : ((v_hands == 2)? 0.82f : 1.00f);
    float leg_sc   = (v_legs == 1) ? 1.22f : ((v_legs == 2) ? 0.82f : 1.00f);
    float foot_sc  = (v_feet == 1) ? 1.30f : ((v_feet == 2) ? 0.85f : 1.00f);

    /* 1. 16-Bone Skeleton Hierarchy (Default roles set cleanly; keyframe overrides live on active_roles) */
    int pelvis = mannequin_add_bone(m, -1,     (Vec3){0, 0.96f, 0},     (Vec3){0, 0.20f, 0}, 0.18f, BONE_COLLIDE_HURTBOX);
    int torso  = mannequin_add_bone(m, pelvis, (Vec3){0, 0.20f, 0},     (Vec3){0, 0.48f, 0}, 0.20f, BONE_COLLIDE_HURTBOX);
    int head   = mannequin_add_bone(m, torso,  (Vec3){0, 0.50f, 0.01f}, (Vec3){0, 0.28f, 0}, 0.12f, BONE_COLLIDE_HURTBOX);

    int l_sh   = mannequin_add_bone(m, torso,  (Vec3){-sh_x, 0.43f, 0}, (Vec3){0,-0.28f, 0}, 0.08f, BONE_COLLIDE_HURTBOX);
    int l_el   = mannequin_add_bone(m, l_sh,   (Vec3){0,-0.28f, 0},     (Vec3){0,-0.26f, 0}, 0.07f, BONE_COLLIDE_HURTBOX);
    int l_hand = mannequin_add_bone(m, l_el,   (Vec3){0,-0.26f, 0},     (Vec3){0,-0.14f, 0}, 0.07f, BONE_COLLIDE_NONE);

    int r_sh   = mannequin_add_bone(m, torso,  (Vec3){ sh_x, 0.43f, 0}, (Vec3){0,-0.28f, 0}, 0.08f, BONE_COLLIDE_HURTBOX);
    int r_el   = mannequin_add_bone(m, r_sh,   (Vec3){0,-0.28f, 0},     (Vec3){0,-0.26f, 0}, 0.07f, BONE_COLLIDE_HURTBOX);
    int r_hand = mannequin_add_bone(m, r_el,   (Vec3){0,-0.26f, 0},     (Vec3){0,-0.14f, 0}, 0.07f, BONE_COLLIDE_NONE);

    int l_hip  = mannequin_add_bone(m, pelvis, (Vec3){-hip_x, 0.0f, 0}, (Vec3){0,-0.44f, 0}, 0.11f, BONE_COLLIDE_HURTBOX);
    int l_knee = mannequin_add_bone(m, l_hip,  (Vec3){0,-0.44f, 0},     (Vec3){0,-0.44f, 0}, 0.09f, BONE_COLLIDE_HURTBOX);
    int l_foot = mannequin_add_bone(m, l_knee, (Vec3){0,-0.44f, 0},     (Vec3){0,-0.06f, 0.14f}, 0.08f, BONE_COLLIDE_NONE);

    int r_hip  = mannequin_add_bone(m, pelvis, (Vec3){ hip_x, 0.0f, 0}, (Vec3){0,-0.44f, 0}, 0.11f, BONE_COLLIDE_HURTBOX);
    int r_knee = mannequin_add_bone(m, r_hip,  (Vec3){0,-0.44f, 0},     (Vec3){0,-0.44f, 0}, 0.09f, BONE_COLLIDE_HURTBOX);
    int r_foot = mannequin_add_bone(m, r_knee, (Vec3){0,-0.44f, 0},     (Vec3){0,-0.06f, 0.14f}, 0.08f, BONE_COLLIDE_NONE);

    int weap   = mannequin_add_bone(m, r_hand, (Vec3){0,-0.08f, 0},     (Vec3){0, 0.85f, 0}, 0.05f, BONE_COLLIDE_NONE);

    /* 2. Sculpted Central Body (Pelvis + Torso + Head) */
    float brow_w  = ((v_head == 2) ? 0.135f : 0.105f) * sh;
    float crown_w = ((v_head == 1) ? 0.025f : ((v_head == 2) ? 0.125f : 0.075f)) * sh;
    float crown_y = (v_head == 1) ? 2.08f : 2.00f;

    int r_crotch[6], r_hip_ring[6], r_waist[6], r_chest[6], r_clav[6], r_neck[6], r_jaw[6], r_brow[6], r_crown[6];

    hd_hex_ring(m, r_crotch,   0.92f, hip_w * 0.82f, 0.05f,         0.08f, -0.09f, pelvis, 1.0f, pelvis, 0.0f);
    hd_hex_ring(m, r_hip_ring, 1.06f, hip_w,         0.10f * sp,    0.10f, -0.11f, pelvis, 0.85f, torso, 0.15f);
    hd_hex_ring(m, r_waist,    1.22f, waist_w,       0.09f * st,    0.09f, -0.08f, torso,  0.80f, pelvis,0.20f);
    hd_hex_ring(m, r_chest,    1.46f, chest_w,       0.12f * st,    chest_zf, -0.10f, torso, 1.0f, torso, 0.0f);
    hd_hex_ring(m, r_clav,     1.62f, sh_x * 1.02f,  0.09f * st,    0.09f, -0.08f, torso,  1.0f, torso, 0.0f);
    hd_hex_ring(m, r_neck,     1.69f, 0.065f * sh,   0.045f * sh,   0.05f, -0.06f, torso,  0.4f, head,  0.6f);
    hd_hex_ring(m, r_jaw,      1.76f, 0.085f * sh,   0.045f * sh,   0.09f, -0.07f, head,   0.95f, torso,0.05f);
    hd_hex_ring(m, r_brow,     1.90f, brow_w,        0.065f * sh,   0.10f, -0.10f, head,   1.0f, head,  0.0f);
    hd_hex_ring(m, r_crown,    crown_y, crown_w,     0.045f * sh,   0.05f, -0.07f, head,   1.0f, head,  0.0f);

    hd_stitch_hex(m, r_crotch,   r_hip_ring, c_pelvis, GROUP_PELVIS);
    hd_stitch_hex(m, r_hip_ring, r_waist,    c_torso,  GROUP_TORSO);
    hd_stitch_hex(m, r_waist,    r_chest,    c_torso,  GROUP_TORSO);
    hd_stitch_hex(m, r_chest,    r_clav,     c_torso,  GROUP_TORSO);
    hd_stitch_hex(m, r_clav,     r_neck,     c_torso,  GROUP_TORSO);
    hd_stitch_hex(m, r_neck,     r_jaw,      c_head,   GROUP_HEAD);
    hd_stitch_hex(m, r_jaw,      r_brow,     c_head,   GROUP_HEAD);
    hd_stitch_hex(m, r_brow,     r_crown,    c_head,   GROUP_HEAD);

    mannequin_add_quad(m, r_crown[0], r_crown[1], r_crown[2], r_crown[5], c_head, GROUP_HEAD);
    mannequin_add_quad(m, r_crown[5], r_crown[2], r_crown[3], r_crown[4], c_head, GROUP_HEAD);
    mannequin_add_quad(m, r_crotch[0], r_crotch[5], r_crotch[4], r_crotch[3], c_pelvis, GROUP_PELVIS);
    mannequin_add_quad(m, r_crotch[0], r_crotch[3], r_crotch[2], r_crotch[1], c_pelvis, GROUP_PELVIS);

    /* 3. Faceted 4-Sided Arms & Sculpted Hand + Thumb */
    for (int side = 0; side < 2; side++) {
        float dir = (side == 0) ? -1.0f : 1.0f;
        float ax  = dir * (sh_x + 0.02f);
        int b_sh  = (side == 0) ? l_sh   : r_sh;
        int b_el  = (side == 0) ? l_el   : r_el;
        int b_hd  = (side == 0) ? l_hand : r_hand;

        int a0[4], a1[4], a2[4], a3[4];
        float r_delt = 0.068f * sa * arm_sc;
        float r_elb  = 0.052f * sa * arm_sc;
        float r_wri  = 0.040f * shd * hand_sc;

        hd_quad_ring(m, a0, (Vec3){ax,        1.58f, 0.00f}, r_delt, r_delt, r_delt, torso, 0.55f, b_sh, 0.45f);
        hd_quad_ring(m, a1, (Vec3){ax*1.03f,  1.32f, -0.01f},r_elb,  r_elb,  r_elb,  b_sh,  0.50f, b_el, 0.50f);
        hd_quad_ring(m, a2, (Vec3){ax*1.04f,  1.06f, 0.01f}, r_wri,  r_wri*1.1f, r_wri*0.9f, b_el, 0.25f, b_hd, 0.75f);

        int v_top = mannequin_add_vert(m, (Vec3){ax * 0.90f, 1.62f, 0.00f}, torso, 0.8f, b_sh, 0.2f);
        for (int i = 0; i < 4; i++) mannequin_add_tri(m, a0[(i + 1) & 3], a0[i], v_top, c_arms, GROUP_ARMS);

        hd_stitch_quad(m, a0, a1, c_arms, GROUP_ARMS);
        hd_stitch_quad(m, a1, a2, c_arms, GROUP_ARMS);

        hd_quad_ring(m, a3, (Vec3){ax*1.04f, 0.92f, 0.01f}, r_wri*0.65f, r_wri*1.25f, r_wri*1.15f, b_hd, 1.0f, b_hd, 0.0f);
        hd_stitch_quad(m, a2, a3, c_hands, GROUP_HANDS);
        int v_fing = mannequin_add_vert(m, (Vec3){ax*1.02f, 0.86f, 0.01f}, b_hd, 1.0f, b_hd, 0.0f);
        for (int i = 0; i < 4; i++) mannequin_add_tri(m, a3[i], a3[(i + 1) & 3], v_fing, c_hands, GROUP_HANDS);

        int th_b = mannequin_add_vert(m, (Vec3){ax*0.98f, 1.01f, 0.04f}, b_hd, 1.0f, b_hd, 0.0f);
        int th_t = mannequin_add_vert(m, (Vec3){ax*0.97f, 0.93f, 0.07f}, b_hd, 1.0f, b_hd, 0.0f);
        mannequin_add_tri(m, a2[0], th_b, th_t, c_hands, GROUP_HANDS);
        mannequin_add_tri(m, a2[0], th_t, a3[0], c_hands, GROUP_HANDS);
    }

    /* 4. Faceted 4-Sided Legs & Wedge Foot */
    for (int side = 0; side < 2; side++) {
        float dir = (side == 0) ? -1.0f : 1.0f;
        float hx  = dir * hip_x;
        int b_hp  = (side == 0) ? l_hip  : r_hip;
        int b_kn  = (side == 0) ? l_knee : r_knee;
        int b_ft  = (side == 0) ? l_foot : r_foot;

        int l0[4], l1[4], l2[4], l3[4];
        float r_th = 0.095f * sl * leg_sc;
        float r_kn = 0.068f * sl * leg_sc;
        float r_cf = 0.074f * sl * leg_sc;
        float r_ak = 0.045f * sf * foot_sc;

        hd_quad_ring(m, l0, (Vec3){hx,        0.96f, 0.00f}, r_th, r_th*1.05f, r_th*1.10f, pelvis, 0.45f, b_hp, 0.55f);
        hd_quad_ring(m, l1, (Vec3){hx*1.02f,  0.52f, 0.01f}, r_kn, r_kn*1.05f, r_kn*0.95f, b_hp,   0.50f, b_kn, 0.50f);
        hd_quad_ring(m, l2, (Vec3){hx*1.02f,  0.34f,-0.01f}, r_cf, r_cf*0.85f, r_cf*1.15f, b_kn,   1.00f, b_kn, 0.00f);
        hd_quad_ring(m, l3, (Vec3){hx*1.02f,  0.08f, 0.00f}, r_ak, r_ak,       r_ak,       b_kn,   0.30f, b_ft, 0.70f);

        int v_hip_cap = mannequin_add_vert(m, (Vec3){hx, 1.00f, 0.00f}, pelvis, 0.8f, b_hp, 0.2f);
        for (int i = 0; i < 4; i++) mannequin_add_tri(m, l0[(i + 1) & 3], l0[i], v_hip_cap, c_legs, GROUP_LEGS);

        hd_stitch_quad(m, l0, l1, c_legs, GROUP_LEGS);
        hd_stitch_quad(m, l1, l2, c_legs, GROUP_LEGS);
        hd_stitch_quad(m, l2, l3, c_legs, GROUP_LEGS);

        float fw = 0.048f * sf * foot_sc;
        int f_heel_t = mannequin_add_vert(m, (Vec3){hx*1.02f, 0.06f, -0.05f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_heel_b = mannequin_add_vert(m, (Vec3){hx*1.02f, 0.00f, -0.05f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_inst_l = mannequin_add_vert(m, (Vec3){hx*1.02f - fw, 0.05f, 0.05f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_inst_r = mannequin_add_vert(m, (Vec3){hx*1.02f + fw, 0.05f, 0.05f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_sole_l = mannequin_add_vert(m, (Vec3){hx*1.02f - fw, 0.00f, 0.05f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_sole_r = mannequin_add_vert(m, (Vec3){hx*1.02f + fw, 0.00f, 0.05f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_toe_tl = mannequin_add_vert(m, (Vec3){hx*1.02f - fw*0.85f, 0.025f, 0.16f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_toe_tr = mannequin_add_vert(m, (Vec3){hx*1.02f + fw*0.85f, 0.025f, 0.16f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_toe_bl = mannequin_add_vert(m, (Vec3){hx*1.02f - fw*0.85f, 0.00f,  0.16f}, b_ft, 1.0f, b_ft, 0.0f);
        int f_toe_br = mannequin_add_vert(m, (Vec3){hx*1.02f + fw*0.85f, 0.00f,  0.16f}, b_ft, 1.0f, b_ft, 0.0f);

        mannequin_add_tri (m, l3[0], f_inst_r, l3[3], c_feet, GROUP_FEET);
        mannequin_add_tri (m, l3[0], f_inst_l, f_inst_r, c_feet, GROUP_FEET);
        mannequin_add_tri (m, l3[1], f_inst_l, l3[0], c_feet, GROUP_FEET);
        mannequin_add_tri (m, l3[3], f_heel_t, l3[2], c_feet, GROUP_FEET);
        mannequin_add_tri (m, l3[3], f_inst_r, f_heel_t, c_feet, GROUP_FEET);
        mannequin_add_tri (m, l3[2], f_inst_l, l3[1], c_feet, GROUP_FEET);
        mannequin_add_tri (m, l3[2], f_heel_t, f_inst_l, c_feet, GROUP_FEET);

        mannequin_add_quad(m, f_inst_l, f_toe_tl, f_toe_tr, f_inst_r, c_feet, GROUP_FEET);
        mannequin_add_quad(m, f_toe_tl, f_toe_bl, f_toe_br, f_toe_tr, c_feet, GROUP_FEET);
        mannequin_add_quad(m, f_inst_r, f_toe_tr, f_toe_br, f_sole_r, c_feet, GROUP_FEET);
        mannequin_add_quad(m, f_toe_tl, f_inst_l, f_sole_l, f_toe_bl, c_feet, GROUP_FEET);
        mannequin_add_tri (m, f_heel_t, f_sole_r, f_heel_b, c_feet, GROUP_FEET);
        mannequin_add_tri (m, f_heel_t, f_inst_r, f_sole_r, c_feet, GROUP_FEET);
        mannequin_add_tri (m, f_heel_t, f_sole_l, f_inst_l, c_feet, GROUP_FEET);
        mannequin_add_tri (m, f_heel_t, f_heel_b, f_sole_l, c_feet, GROUP_FEET);
        mannequin_add_quad(m, f_sole_l, f_sole_r, f_toe_br, f_toe_bl, c_feet, GROUP_FEET);
        mannequin_add_tri (m, f_heel_b, f_sole_r, f_sole_l, c_feet, GROUP_FEET);
    }

    /* 5. Optional Right-Hand Weapon */
    int w_var = cfg->variant[GROUP_WEAPON];
    if (w_var > 0) {
        int w0[4], w1[4];
        float rx  = sh_x + 0.02f;
        float len = (w_var == 2) ? 1.40f : 0.85f;
        float y0  = (w_var == 2) ? 0.35f : 0.92f;
        float r0  = (w_var == 2) ? 0.025f : 0.045f;
        float r1  = (w_var == 3) ? 0.14f : ((w_var == 1) ? 0.010f : 0.025f);

        hd_quad_ring(m, w0, (Vec3){rx, y0,       0.01f}, r0*sw, r0*0.5f*sw, r0*0.5f*sw, weap, 1.0f, weap, 0.0f);
        hd_quad_ring(m, w1, (Vec3){rx, y0 + len, 0.01f}, r1*sw, r1*0.5f*sw, r1*0.5f*sw, weap, 1.0f, weap, 0.0f);
        hd_stitch_quad(m, w0, w1, c_weap, GROUP_WEAPON);
        int wt = mannequin_add_vert(m, (Vec3){rx, y0 + len + 0.04f, 0.01f}, weap, 1.0f, weap, 0.0f);
        for (int i = 0; i < 4; i++) mannequin_add_tri(m, w1[(i + 1) & 3], w1[i], wt, c_weap, GROUP_WEAPON);
    }

    humanoid_apply_anatomical_limits(m);
}

#endif /* HUMANOID_DATA_H */
