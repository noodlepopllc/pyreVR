#ifndef FIGHTER_SFX_H
#define FIGHTER_SFX_H
/* fighter_sfx.h -- every sound the game makes, played from files.
 *
 * The sounds are not C tables: fighter_sfx.pyre describes them, and one command turns that
 * description into the game's sound folder --
 *
 *     bin/pyre_run.exe fighter_sfx.pyre --wav-dir assets/sfx
 *
 * -- one .wav per sound, numbered by its section. The numbering IS the interface: the enum
 * below is the script's section order, and the script's closing `scores 13 assert-eq` is what
 * keeps the two in step (the same trick town.txt plays with its cell count). At runtime the
 * game just asks Windows to play the file for the event that happened, which is the least
 * that can go wrong: no mixer, no buffers, no thread. One sound plays at a time -- a second
 * event cuts the first, the way one arcade cabinet's single speaker did.
 *
 * sfx_load is silent-but-survivable: a missing file leaves that one event soundless, and a
 * bank that is entirely absent says so in fighter_sfx.txt instead of stopping the game.
 * Sounds are content, and content is allowed to be absent -- it is the only way a game can
 * ship before its content.
 */

enum {
    SFX_START,     /* 00.wav -- J on the title card: the match begins */
    SFX_SELECT,    /* 01.wav -- J on a result card: confirmed */
    SFX_ROUND,     /* 02.wav -- the round card goes up */
    SFX_FIGHT,     /* 03.wav -- the card becomes FIGHT! */
    SFX_JUMP,      /* 04.wav -- a fighter leaves the ground, both sides */
    SFX_LAND,      /* 05.wav -- ... and comes back down */
    SFX_ATTACK,    /* 06.wav -- any attack, thrown by anybody */
    SFX_HIT,       /* 07.wav -- a hitbox connects */
    SFX_BLOCK,     /* 08.wav -- ... and was guarded */
    SFX_KO,        /* 09.wav -- K.O. or ring-out */
    SFX_TIMEUP,    /* 10.wav -- the clock ran out */
    SFX_WIN,       /* 11.wav -- the match is won */
    SFX_LOSE,      /* 12.wav -- the match is lost */
    SFX_COUNT
};

void sfx_load(const char *bank_dir);     /* finds DIR/NN.wav; call once at startup */
void sfx_play(int id);                   /* a no-op for a sound whose file is absent */

#endif /* FIGHTER_SFX_H */
