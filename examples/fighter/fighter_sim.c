/* fighter_sim.c -- everything one fighter's body does between frames: play its attack clips, hold
 * poses, and obey gravity and the voxel floor. Nothing here knows there are two fighters or that a
 * round is being scored; that lives in fighter_combat.c and fighter_main.c.
 */
#include "fighter.h"

enum { EASE_LINEAR = 0, EASE_ACCEL = 1, EASE_DECEL = 2, EASE_SMOOTH = 3 };

static float eval_ease(float t, int curve) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    switch (curve) {
        case EASE_ACCEL:  return t * t;
        case EASE_DECEL:  { float u = 1.0f - t; return 1.0f - u * u; }
        case EASE_SMOOTH: return t * t * (3.0f - 2.0f * t);
        default:          return t;
    }
}

static void apply_clip_interp(Mannequin *m, const TimelineKey *k0, const TimelineKey *k1, float t_norm) {
    float s = eval_ease(t_norm, k0->accel_curve);
    m->pose_root_offset.x = k0->pose.root_offset.x + (k1->pose.root_offset.x - k0->pose.root_offset.x) * s;
    m->pose_root_offset.y = k0->pose.root_offset.y + (k1->pose.root_offset.y - k0->pose.root_offset.y) * s;
    m->pose_root_offset.z = k0->pose.root_offset.z + (k1->pose.root_offset.z - k0->pose.root_offset.z) * s;

    for (int i = 0; i < m->bone_count; i++) {
        m->pose_rot[i].x = k0->pose.rot[i].x + (k1->pose.rot[i].x - k0->pose.rot[i].x) * s;
        m->pose_rot[i].y = k0->pose.rot[i].y + (k1->pose.rot[i].y - k0->pose.rot[i].y) * s;
        m->pose_rot[i].z = k0->pose.rot[i].z + (k1->pose.rot[i].z - k0->pose.rot[i].z) * s;
        m->active_roles[i] = k0->bone_roles[i];
    }
    /* The lerp knows nothing about anatomy; clamp last so a loaded clip can never push a joint past
       the stop the rig says it has. */
    mannequin_clamp_pose(m);
}

static void build_fallback_jab_clip(Fighter *f) {
    memset(f->clip, 0, sizeof f->clip);
    f->clip_len = 3;
    f->clip[0] = (TimelineKey){ POSE_IDLE,  0.12f, EASE_ACCEL,  1, {0} };
    f->clip[1] = (TimelineKey){ POSE_JAB,   0.16f, EASE_DECEL,  0, {0} };
    f->clip[2] = (TimelineKey){ POSE_IDLE,  0.16f, EASE_SMOOTH, 1, {0} };
    for (int k = 0; k < 3; k++)
        for (int b = 0; b < f->body.bone_count; b++)
            f->clip[k].bone_roles[b] = f->body.bones[b].default_role;
    f->clip[1].bone_roles[B_L_HAND] = BONE_COLLIDE_HITBOX;
}

void fighter_init(Fighter *f, Vec3 pos, float yaw, int is_p2) {
    memset(f, 0, sizeof *f);
    f->hp       = 100;
    f->grounded = 1;

    if (!load_character_txt(g_path_char, &f->body, pos, yaw)) {
        HumanoidConfig cfg = {
            .color_idx = { 7, is_p2 ? 2 : 1, is_p2 ? 2 : 1, 7, 3, is_p2 ? 5 : 2, 5, 4 },
            .variant   = { 0, 0, 0, 0, 0, 0, 0, 0 },
            .scale     = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
        };
        humanoid_build_skinned(&f->body, pos, yaw, &cfg);
    } else if (is_p2) {
        /* Two fighters read the same rig file, so the second one only differs by recolouring its
           torso and pelvis to tell the player at a glance which fighter is theirs. */
        for (int i = 0; i < f->body.tri_count; i++) {
            if (f->body.tris[i].part_group == GROUP_TORSO || f->body.tris[i].part_group == GROUP_PELVIS) {
                f->body.tris[i].color = 0x002B58DE;
            }
        }
    }

    if (!load_timeline_txt(g_path_clip, f->clip, &f->clip_len)) {
        build_fallback_jab_clip(f);
    }
}

void fighter_reset(Fighter *f, Vec3 pos, float yaw) {
    f->body.pos = pos;
    f->body.yaw = yaw;
    f->body.flash_rgb = 0;
    f->hp = 100;
    f->state = STATE_IDLE;
    f->vel_x = f->vel_y = 0.0f;
    f->grounded = 1;
    f->clip_seg = 0;
    f->clip_timer = 0.0f;
    f->has_hit_this_swing = 0;
    f->blending_in = 0;
    f->blend_timer = 0.0f;
    mannequin_apply_pose(&f->body, &POSE_IDLE);
    mannequin_update_fk(&f->body);
}

void fighter_trigger_attack(Fighter *f) {
    if (f->state == STATE_CLIP && !f->clip[f->clip_seg].cancellable) return;
    sfx_play(SFX_ATTACK);   /* one site for both fighters: whoever's hand moves, the whoosh plays */
    f->state              = STATE_CLIP;
    f->clip_seg           = 0;
    f->clip_timer         = 0.0f;
    f->has_hit_this_swing = 0;
    f->blending_in        = 1;
    f->blend_timer        = 0.0f;
}

void fighter_set_block(Fighter *f, int want_block) {
    /* No pose snapshot needed: the blend ramps from wherever the rig physically is right now. */
    if (want_block && f->state != STATE_BLOCK) {
        if (f->state == STATE_CLIP && !f->clip[f->clip_seg].cancellable) return;
        f->state       = STATE_BLOCK;
        f->blending_in = 1;
        f->blend_timer = 0.0f;
    } else if (!want_block && f->state == STATE_BLOCK) {
        f->state       = STATE_IDLE;
        f->blending_in = 1;
        f->blend_timer = 0.0f;
    }
}

/* Automatic voxel wall blocking, one-block step-up ledges, and gravity. Same maths the engine notes
   describe: O(1) cell lookups, step up at most one block, and out-of-bounds reads as air (a ring-out). */
static void resolve_voxel_physics(Fighter *f, const VoxelWorld *vw, float dt) {
    float s  = vw->block_size;
    float ox = -(float)VX_X * 0.5f * s;
    float oz = -(float)VX_Z * 0.5f * s;

    const float BODY_RAD = 0.34f;
    int gz = (int)floor((f->body.pos.z - oz) / s);
    int gy_feet = (int)floor((f->body.pos.y + 0.05f) / s);

    int gx_r = (int)floor((f->body.pos.x + BODY_RAD - ox) / s);
    if (voxel_get(vw, gx_r, gy_feet + 1, gz) != 0) {
        float wall_x = ox + (float)gx_r * s - BODY_RAD;
        if (f->body.pos.x > wall_x) { f->body.pos.x = wall_x; if (f->vel_x > 0) f->vel_x = 0; }
    }
    int gx_l = (int)floor((f->body.pos.x - BODY_RAD - ox) / s);
    if (voxel_get(vw, gx_l, gy_feet + 1, gz) != 0) {
        float wall_x = ox + (float)(gx_l + 1) * s + BODY_RAD;
        if (f->body.pos.x < wall_x) { f->body.pos.x = wall_x; if (f->vel_x < 0) f->vel_x = 0; }
    }

    int gx_c = (int)floor((f->body.pos.x - ox) / s);
    float support_y = -99.0f;
    for (int y = VX_Y - 1; y >= 0; y--) {
        if (voxel_get(vw, gx_c, y, gz) != 0) {
            float top_y = (float)(y + 1) * s;
            if (top_y <= f->body.pos.y + s * 1.05f) { support_y = top_y; break; }
        }
    }

    if (support_y > -50.0f && f->body.pos.y <= support_y + 0.08f && f->vel_y <= 0.0f) {
        f->body.pos.y = support_y;
        f->vel_y      = 0.0f;
        f->grounded   = 1;
    } else {
        f->grounded = 0;
        f->vel_y   -= 18.0f * dt;
        f->body.pos.y += f->vel_y * dt;
        if (support_y > -50.0f && f->body.pos.y < support_y && f->vel_y < 0.0f) {
            f->body.pos.y = support_y;
            f->vel_y      = 0.0f;
            f->grounded   = 1;
        }
    }
}

void fighter_update(Fighter *f, const VoxelWorld *vw, float dt, float hitstop_timer) {
    f->idle_phase += 3.5f * dt;

    if (f->flash_timer > 0.0f) {
        f->flash_timer -= dt;
        if (f->flash_timer <= 0.0f) f->body.flash_rgb = 0;
    }

    if (hitstop_timer > 0.0f) {
        mannequin_update_fk(&f->body);
        return;
    }

    f->body.pos.x += f->vel_x * dt;
    f->vel_x *= (float)pow(0.015, dt);

    int was_airborne = !f->grounded;
    resolve_voxel_physics(f, vw, dt);

    /* The body leaving and meeting the ground, heard. vel_y still says "going up" the frame a
       jump starts, which tells a jump apart from simply walking off a ledge. */
    if (was_airborne != !f->grounded) {
        if (f->grounded)            sfx_play(SFX_LAND);
        else if (f->vel_y > 0.0f)   sfx_play(SFX_JUMP);
    }

    if (f->state == STATE_CLIP) {
        f->clip_timer += dt;
        while (f->clip_seg < f->clip_len && f->clip_timer >= f->clip[f->clip_seg].duration) {
            f->clip_timer -= f->clip[f->clip_seg].duration;
            f->clip_seg++;
        }
        if (f->clip_seg >= f->clip_len) {
            /* Clip exhausted. Do NOT snap to idle - hand off to the rate-limited recovery below so
               the limb travels back at its anatomical max_vel. */
            f->state       = STATE_IDLE;
            f->blending_in = 1;
            f->blend_timer = 0.0f;
        } else {
            int next_seg = (f->clip_seg + 1 < f->clip_len) ? (f->clip_seg + 1) : f->clip_seg;
            float t_norm = f->clip_timer / f->clip[f->clip_seg].duration;
            apply_clip_interp(&f->body, &f->clip[f->clip_seg], &f->clip[next_seg], t_norm);
        }
    } else if (f->state == STATE_BLOCK) {
        if (f->blending_in) {
            f->blend_timer += dt;
            if (mannequin_step_constrained(&f->body, &POSE_BLOCK, dt) || f->blend_timer > 0.60f) {
                f->blending_in = 0;
                mannequin_apply_pose(&f->body, &POSE_BLOCK);
            }
        } else {
            mannequin_apply_pose(&f->body, &POSE_BLOCK);
        }
    } else {
        if (f->blending_in) {
            f->blend_timer += dt;
            if (mannequin_step_constrained(&f->body, &POSE_IDLE, dt) || f->blend_timer > 0.60f) {
                f->blending_in = 0;
                mannequin_apply_pose(&f->body, &POSE_IDLE);
            }
        } else {
            mannequin_apply_pose(&f->body, &POSE_IDLE);
            f->body.pose_root_offset.y += (float)sin(f->idle_phase * 2.0f) * 0.02f;
        }
    }

    mannequin_update_fk(&f->body);
}

void fighter_hold_idle(Fighter *f) {
    f->blending_in = 0;
    mannequin_apply_pose(&f->body, &POSE_IDLE);
    mannequin_update_fk(&f->body);
}
