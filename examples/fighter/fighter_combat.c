/* fighter_combat.c -- the moment two fighters interact: they cannot share the same space (pushbox),
 * they turn to face each other, and an active hitbox that touches a hurtbox lands a hit. It also
 * decides when a round has been decided. It never scores or resets -- fighter_main owns the score;
 * this only reports what happened through the hit-stop, the status line, and round_end_check.
 */
#include "fighter.h"

void combat_frame(Fighter *p1, Fighter *p2, float *hitstop_timer, const char **status_msg) {
    /* 1. Pushbox separation. */
    const float MIN_DIST = 0.72f;
    float dx = p2->body.pos.x - p1->body.pos.x;
    if ((float)fabs(dx) < MIN_DIST && (float)fabs(p2->body.pos.y - p1->body.pos.y) < 1.2f) {
        float push = (MIN_DIST - (float)fabs(dx)) * 0.5f;
        if (dx >= 0.0f) { p1->body.pos.x -= push; p2->body.pos.x += push; }
        else            { p1->body.pos.x += push; p2->body.pos.x -= push; }
    }

    p1->body.yaw = (p2->body.pos.x >= p1->body.pos.x) ?  1.5708f : -1.5708f;
    p2->body.yaw = (p1->body.pos.x >= p2->body.pos.x) ?  1.5708f : -1.5708f;

    /* 2. 3D capsule hit detection, checked from each fighter's point of view in turn. */
    Fighter *pair[2][2] = { {p1, p2}, {p2, p1} };
    for (int side = 0; side < 2; side++) {
        Fighter *atk = pair[side][0];
        Fighter *def = pair[side][1];
        if (atk->state != STATE_CLIP || atk->has_hit_this_swing) continue;

        HitResult hr = mannequin_check_hits(&atk->body, &def->body);
        if (hr.hit) {
            atk->has_hit_this_swing = 1;
            *hitstop_timer = 0.10f;
            float dir = (def->body.pos.x >= atk->body.pos.x) ? 1.0f : -1.0f;

            if (def->state == STATE_BLOCK) {
                def->vel_x = dir * 2.4f;
                def->body.flash_rgb = 0x0055BBFF;
                def->flash_timer = 0.12f;
                *status_msg = "GUARDED!";
                sfx_play(SFX_BLOCK);
            } else {
                def->vel_x = dir * 4.5f;
                def->body.flash_rgb = 0x00FF3838;
                def->flash_timer = 0.15f;
                def->hp -= 12;
                *status_msg = "CLEAN HIT! (-12 HP)";
                sfx_play(SFX_HIT);
            }
        }
    }
}

int round_end_check(const Fighter *p1, const Fighter *p2, float floor_y, float time_left,
                    const char **reason) {
    /* A fighter is "out" if they are KO'd or have fallen off the arena. Both out at once is a draw. */
    int p1_ko = p1->hp <= 0, p2_ko = p2->hp <= 0;
    int p1_out = p1_ko || p1->body.pos.y < floor_y - 1.5f;
    int p2_out = p2_ko || p2->body.pos.y < floor_y - 1.5f;

    if (p1_out && p2_out) { *reason = "DOUBLE K.O.!"; return ROUND_DRAW; }
    if (p1_out) { *reason = p1_ko ? "K.O.!" : "RING OUT!"; return ROUND_P2; }
    if (p2_out) { *reason = p2_ko ? "K.O.!" : "RING OUT!"; return ROUND_P1; }

    /* Time out: the fighter with more health left takes the round; equal health is a draw. */
    if (time_left <= 0.0f) {
        *reason = "TIME UP!";
        if (p1->hp > p2->hp) return ROUND_P1;
        if (p2->hp > p1->hp) return ROUND_P2;
        return ROUND_DRAW;
    }
    return ROUND_GO;
}
