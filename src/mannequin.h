#ifndef MANNEQUIN_H
#define MANNEQUIN_H

#include "pvr_engine.h"

#define MANNEQUIN_MAX_BONES 16
#define MANNEQUIN_MAX_VERTS 512
#define MANNEQUIN_MAX_TRIS  1024

enum {
    BONE_COLLIDE_NONE    = 0,
    BONE_COLLIDE_HURTBOX = 1,
    BONE_COLLIDE_HITBOX  = 2
};

typedef struct {
    int   parent;
    Vec3  offset;
    Vec3  bone_end;
    float radius;
    int   default_role; /* Baseline role when not overridden by an active keyframe */

    /* Anatomical Joint Constraints */
    Vec3  min_rot;      /* Min Euler angles (rx, ry, rz) in radians */
    Vec3  max_rot;      /* Max Euler angles (rx, ry, rz) in radians */
    float max_vel;      /* Max angular speed in radians/sec (0 = unlimited) */
} BoneNode;

typedef struct {
    Vec3  bind_pos;
    int   b0, b1;
    float w0, w1;
} SkinVertex;

typedef struct {
    uint16_t i0, i1, i2;
    uint32_t color;
    int      part_group;
} SkinTri;

typedef struct {
    Vec3 root_offset;
    Vec3 rot[MANNEQUIN_MAX_BONES];
} KeyframePose;

typedef struct {
    int        bone_count;
    int        vert_count;
    int        tri_count;

    Vec3       pos;
    float      yaw;
    int        cast_shadow;
    uint32_t   flash_rgb;

    /* Immutable Skeleton Definition */
    BoneNode   bones[MANNEQUIN_MAX_BONES];

    /* Live Evaluated Frame State */
    Vec3       pose_rot[MANNEQUIN_MAX_BONES];
    Vec3       pose_root_offset;
    int        active_roles[MANNEQUIN_MAX_BONES];

    SkinVertex verts[MANNEQUIN_MAX_VERTS];
    SkinTri    tris[MANNEQUIN_MAX_TRIS];

    Vec3       world_base[MANNEQUIN_MAX_BONES];
    Vec3       world_tip[MANNEQUIN_MAX_BONES];
} Mannequin;

typedef struct {
    int  hit;
    int  attacker_bone;
    int  defender_bone;
    Vec3 impact_point;
} HitResult;

void      mannequin_init(Mannequin *m, Vec3 pos, float yaw);
int       mannequin_add_bone(Mannequin *m, int parent, Vec3 offset, Vec3 bone_end,
                             float radius, int default_role);
void      mannequin_set_bone_limits(Mannequin *m, int bone_idx, Vec3 min_rot, Vec3 max_rot, float max_vel);
void      mannequin_reset_roles(Mannequin *m);
void      mannequin_clamp_pose(Mannequin *m);

int       mannequin_add_vert(Mannequin *m, Vec3 bind_pos, int b0, float w0, int b1, float w1);
void      mannequin_add_tri(Mannequin *m, int i0, int i1, int i2, uint32_t color, int part_group);
void      mannequin_add_quad(Mannequin *m, int i0, int i1, int i2, int i3, uint32_t color, int part_group);

void      mannequin_apply_pose(Mannequin *m, const KeyframePose *pose);
void      mannequin_blend_pose(Mannequin *m, const KeyframePose *a, const KeyframePose *b, float alpha);
/* Rate-limited approach toward target pose. Returns 1 when every bone and the root have
   come to rest exactly on their clamped targets (transition complete). */
int       mannequin_step_constrained(Mannequin *m, const KeyframePose *target, float dt);
void      mannequin_update_fk(Mannequin *m);
void      mannequin_draw(const Mannequin *m);
HitResult mannequin_check_hits(const Mannequin *attacker, const Mannequin *defender);

#endif /* MANNEQUIN_H */
