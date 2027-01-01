#ifndef PYRE_DOCS_H
#define PYRE_DOCS_H
/* pyre_docs.h -- the documents a host offers its scripts, and the state behind each one.

   A script writes `"arena.world" load` and the extension picks a handler. What that handler does is
   NOT the host's choice, because the same path has to mean the same bytes in whichever program
   happens to be running: a level a script loads and a level the voxel editor saved have to be one
   thing, which is the same no-drift promise the build words make about the editor's keys. Two
   programs run scripts now -- the console runner and the previewer -- so the table lives here
   instead of in two files that stay in step by hand.

   What the callbacks are given is the host's own state, bound once at startup: the PyreWorld is the
   level that host's world words edit, and the rig and clip are its document slots. Nothing here
   owns anything, and nothing here knows a file format: the extension-to-handler map is the whole
   contents, exactly as pyre_words_file.h intends it.
*/

#include <string.h>
#include "pyre_words_world.h"
#include "pyre_words_file.h"      /* PyreFileKind / PyreFiles: the table this file is the contents of */
#include "asset_io.h"
#include "humanoid_data.h"

static PyreWorld   *pdoc_world;                     /* the level the world words edit */
static Mannequin   *pdoc_rig;                       /* the .char document */
static TimelineKey *pdoc_clip;                      /* the .anim document */
static int         *pdoc_clip_len;

static void pyre_docs_bind(PyreWorld *world, Mannequin *rig, TimelineKey *clip, int *clip_len) {
    pdoc_world = world;
    pdoc_rig   = rig;
    pdoc_clip  = clip;
    pdoc_clip_len = clip_len;
}

static int doc_world_load(PyreVm *vm, const char *p) { (void)vm; return load_voxel_level_txt_props(p, &pdoc_world->world, &pdoc_world->props); }
static int doc_world_save(PyreVm *vm, const char *p) { (void)vm; return save_voxel_level_txt_props(p, &pdoc_world->world, &pdoc_world->props); }
static int doc_world_create(PyreVm *vm, const char *p) {
    (void)vm;
    voxel_grid_reset(&pdoc_world->world);      /* an empty LEVEL: the palette lives in the world, and
                                                  the props a script just grouped stay in it -- `new`
                                                  was asked about the level, not about the run */
    return save_voxel_level_txt_props(p, &pdoc_world->world, &pdoc_world->props);
}

static int doc_char_load(PyreVm *vm, const char *p) { (void)vm; return load_character_txt(p, pdoc_rig, (Vec3){0,0,0}, 0.0f); }
static int doc_char_save(PyreVm *vm, const char *p) { (void)vm; return save_character_txt(p, pdoc_rig); }
static int doc_char_create(PyreVm *vm, const char *p) {
    (void)vm;
    HumanoidConfig cfg = {
        .color_idx = { 7, 1, 1, 7, 3, 2, 5, 4 },
        .variant   = { 0, 0, 0, 0, 0, 0, 0, 0 },
        .scale     = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
    };   /* every scale seeded: a zero here renders the body 0.05 wide instead of 0.34, which is a
            sheet and not a person -- see the scale trap in humanoid_build_skinned's callers */
    humanoid_build_skinned(pdoc_rig, (Vec3){0,0,0}, 0.0f, &cfg);   /* the stock fighter, saved */
    return save_character_txt(p, pdoc_rig);
}

static int doc_anim_load(PyreVm *vm, const char *p) { (void)vm; return load_timeline_txt(p, pdoc_clip, pdoc_clip_len); }
static int doc_anim_save(PyreVm *vm, const char *p) { (void)vm; return save_timeline_txt(p, pdoc_clip, *pdoc_clip_len); }
static int doc_anim_create(PyreVm *vm, const char *p) {
    (void)vm;
    *pdoc_clip_len = 0;                    /* the empty clip: a file ready to be grown by an editor */
    return save_timeline_txt(p, pdoc_clip, *pdoc_clip_len);
}

static const PyreFileKind PYRE_DOC_KINDS[] = {
    { "world", doc_world_load, doc_world_save, doc_world_create },
    { "char",  doc_char_load,  doc_char_save,  doc_char_create  },
    { "anim",  doc_anim_load,  doc_anim_save,  doc_anim_create  },
};

static PyreFiles pyre_docs_files(void) {
    PyreFiles f;
    f.kinds = PYRE_DOC_KINDS;
    f.count = (int)(sizeof PYRE_DOC_KINDS / sizeof PYRE_DOC_KINDS[0]);
    return f;
}

#endif
