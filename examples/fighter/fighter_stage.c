/* fighter_stage.c -- the arena the fighters stand in, used when there is no .world to load. A
 * voxel_world is 32x16x32 cells; the fighters' physics read it directly, so the floor layer's top
 * surface defines the ground and the rim and ledges are what a ring-out can happen off.
 */
#include "fighter.h"

void build_fallback_arena(VoxelWorld *vw) {
    voxel_world_init(vw, 1.0f);

    /* Courtyard floor with a contrasting rim, so the ledge you can fall off is obvious. */
    for (int z = 11; z <= 20; z++) {
        for (int x = 10; x <= 21; x++) {
            uint8_t mat = (x == 10 || x == 21 || z == 11 || z == 20) ? 5 : (((x + z) & 1) ? 1 : 6);
            voxel_set(vw, x, 0, z, mat);
        }
    }
    /* Back wall with a doorway gap in the middle. */
    for (int y = 1; y <= 3; y++) {
        for (int x = 11; x <= 20; x++) {
            if (x >= 15 && x <= 16 && y <= 2) continue;
            voxel_set(vw, x, y, 20, (y == 3) ? 6 : 2);
        }
    }
    /* Two corner ledges, one block up, to show off the step-up physics. */
    voxel_set(vw, 11, 1, 15, 4);
    voxel_set(vw, 20, 1, 15, 4);
}
