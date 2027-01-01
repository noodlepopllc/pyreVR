/* fighter_ai.c -- the CPU fighter's brain. It reuses the exact same actions the player's keys drive
 * (walk, block, attack) through the fighter_sim entry points, so the CPU can never do something the
 * player cannot. Every decision is made on a one-second cadence: close the gap if far, guard if the
 * player is mid-attack, otherwise attack. That is a sparring partner, not an opponent -- deliberate,
 * so the game reads as practice until a real opponent is built.
 */
#include "fighter.h"

void fighter_ai(Fighter *me, const Fighter *foe, float dt) {
    static float ai_timer = 0.0f;
    ai_timer += dt;
    if (ai_timer < 1.10f) return;
    ai_timer = 0.0f;

    float dist = (float)fabs(me->body.pos.x - foe->body.pos.x);
    if (dist > 1.35f) {
        fighter_set_block(me, 0);
        me->vel_x = (foe->body.pos.x < me->body.pos.x) ? -3.2f : 3.2f;
    } else if (foe->state == STATE_CLIP) {
        fighter_set_block(me, 1);
    } else {
        fighter_set_block(me, 0);
        fighter_trigger_attack(me);
    }
}
