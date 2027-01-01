#ifndef PYRE_WORDS_FILE_H
#define PYRE_WORDS_FILE_H
/* pyre_words_file.h -- the document word table: load, save and create whole files.
 *
 * This is the deliberate amendment to "scripts produce data, programs produce files". The words
 * here do touch disk, but they still name no format: what they name is a PATH, and the path's
 * EXTENSION is the format. The host registered the extension-to-handler map (a PyreFileKind per
 * format it supports), so this table knows suffixes and function pointers and nothing else --
 * it has never heard of pipe-delimited voxels or K|keyframe lines, exactly like every other
 * table. A host that supports one format dispatches on one row; a host that supports three
 * makes `load` accept three extensions with the same word.
 *
 * Paths reach the words as quoted string literals -- "level.world" load -- which the core
 * resolves from its string table by index, so the stack stays integer-only even here.
 *
 * `new` is `create`: the host makes its default document of that kind AND writes it to the
 * path in one step, because "create me a file" that leaves nothing on disk answers a request
 * the script did not make.
 *
 * Like every table, failure is a hard error with a line number: a load that silently produced
 * an empty world is a script that then builds a town in mid-air and asserts its way to sleep.
 */

#ifndef PYRE_WORDS_FILE_H_INCLUDED
#define PYRE_WORDS_FILE_H_INCLUDED

#include "pyre_vm.h"

#define PYRE_FILE_KINDS_MAX 8

/* One document kind the HOST knows how to open. `ext` is the suffix that selects it --
   "world" matches "anything.world" -- and the callbacks are the host's own code reading and
   writing the host's own state. A NULL callback means that direction is not offered; the
   word then says so instead of pretending. */
typedef struct {
    const char *ext;
    int (*load)  (PyreVm *vm, const char *path);
    int (*save)  (PyreVm *vm, const char *path);
    int (*create)(PyreVm *vm, const char *path);
} PyreFileKind;

typedef struct {
    const PyreFileKind *kinds;
    int count;
} PyreFiles;

static PyreFiles *files_of(PyreVm *vm) { return (PyreFiles *)vm->ctx3; }

/* The extension IS the format, so an unknown one is the central error of this table and gets
   the clearest message: name what was asked for and what the host can actually do. */
static const PyreFileKind *file_kind_for(PyreVm *vm, const char *path) {
    PyreFiles *fs = files_of(vm);
    const char *dot = strrchr(path, '.');
    for (int i = 0; i < fs->count; i++) {
        const char *ext = fs->kinds[i].ext;
        if (dot && strlen(dot + 1) == strlen(ext) && !stricmp(dot + 1, ext)) return &fs->kinds[i];
    }
    if (!dot) py_err_tok(vm, "path has no extension, and the extension IS the format:", path);
    else {
        char msg[PYRE_ERR_MAX];
        snprintf(msg, sizeof msg, "no handler registered for \".%s\" -- this host reads ", dot + 1);
        for (int i = 0; i < fs->count; i++) {
            if (i) strncat(msg, "/", PYRE_ERR_MAX - strlen(msg) - 1);
            strncat(msg, fs->kinds[i].ext, PYRE_ERR_MAX - strlen(msg) - 1);
        }
        py_err(vm, msg);
    }
    return NULL;
}

/* Pull the path off the stack and check it resolves. An unresolvable ID is a leftover value
   from an earlier arity mistake, and saying so beats opening whatever text that number made. */
static const char *file_arg_path(PyreVm *vm) {
    const long *a = py_args(vm, 1);
    const char *path = py_str(vm, a[0]);
    if (!path) { py_err_v(vm, "not a string literal on the stack -- expected \"path\"", a[0]); return NULL; }
    if (!path[0]) { py_err(vm, "empty path"); return NULL; }
    return path;
}

static int w_load(PyreVm *vm) {
    const char *path = file_arg_path(vm);
    if (!path) return 0;
    const PyreFileKind *k = file_kind_for(vm, path);
    if (!k) return 0;
    if (!k->load) { py_err(vm, "this host can write but not read that document type"); return 0; }
    if (!k->load(vm, path)) { py_err_tok(vm, "could not read document", path); return 0; }
    return 1;
}

static int w_save(PyreVm *vm) {
    const char *path = file_arg_path(vm);
    if (!path) return 0;
    const PyreFileKind *k = file_kind_for(vm, path);
    if (!k) return 0;
    if (!k->save) { py_err(vm, "this host can read but not write that document type"); return 0; }
    if (!k->save(vm, path)) { py_err_tok(vm, "could not write document", path); return 0; }
    return 1;
}

static int w_new(PyreVm *vm) {
    const char *path = file_arg_path(vm);
    if (!path) return 0;
    const PyreFileKind *k = file_kind_for(vm, path);
    if (!k) return 0;
    if (!k->create) { py_err(vm, "this host has no default document of that type to create"); return 0; }
    if (!k->create(vm, path)) { py_err_tok(vm, "could not create document", path); return 0; }
    return 1;
}

/* py_init has already registered the machine (and any domain tables, which must be called
   FIRST -- py_reg_world's py_init zeroes ctx slots); this call only adds to it. */
static void py_reg_files(PyreVm *vm, PyreFiles *fs) {
    vm->ctx3 = fs;
    py_reg(vm, "load", "( path -- )", 1, 0, w_load);
    py_reg(vm, "save", "( path -- )", 1, 0, w_save);
    py_reg(vm, "new",  "( path -- )", 1, 0, w_new);
}

#endif /* PYRE_WORDS_FILE_H_INCLUDED */
#endif /* PYRE_WORDS_FILE_H */
