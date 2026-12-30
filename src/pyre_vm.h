#ifndef PYRE_VM_H
#define PYRE_VM_H

/* pyre_vm.h -- scripting core: tokenizer, integer data stack, word dispatch.
 *
 * The core deliberately knows NOTHING about voxels, meshes, cameras or rigs. Words live in
 * pyre_words_*.h and reach their state through vm->ctx, which this file never interprets. That
 * is the whole extensibility requirement: a future table of rig or animation words is a new
 * .c/.h pair registering into the same machine, not an edit here. If the core ever learns what
 * "fill-box" means, the design has been lost.
 *
 * Integers only, on purpose. Authored quantities arrive as scaled ints (grid cells,
 * millimetres, milliradians) and each word un-scales them at the C boundary. Every literal in a
 * script is therefore exactly reproducible - no float in a file can load as a different float -
 * and the same rule will carry a future per-frame hook (dt in ms, angles in mrad), so the
 * boundary never has to change when animation words show up.
 *
 * v1 is imperative only: no : definitions, no do/loop, no branches. That is a scope choice, not
 * a limitation of the representation - a jump is one more entry in the dispatch switch, so
 * control flow is reserved rather than absent and adding it later stays additive.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PYRE_STACK_MAX 256
#define PYRE_MAX_WORDS  96
#define PYRE_MAX_NAMES  96
#define PYRE_NAME_MAX   32
#define PYRE_ERR_MAX   256

typedef struct PyreVm PyreVm;
typedef int (*PyreWordFn)(PyreVm *vm);

typedef struct {
    const char *name;
    const char *sig;    /* "( ax ay az bx by bz mat hollow -- )" : shown by --words and in errors */
    PyreWordFn  fn;
    int         nargs;  /* values consumed; may be negative to mean "variadic, at least -nargs" */
    int         nrets;  /* values produced */
} PyreWord;

typedef struct { char name[PYRE_NAME_MAX]; long value; } PyreName;

struct PyreVm {
    long     stack[PYRE_STACK_MAX];
    int      depth;
    int      high_water;             /* deepest the stack ever got; --stats reports it */

    PyreWord words[PYRE_MAX_WORDS];
    int      word_count;
    PyreName names[PYRE_MAX_NAMES];
    int      name_count;

    void    *ctx;                    /* the word table's state; opaque to the core */
    int      line;
    int      failed;
    char     error[PYRE_ERR_MAX];
};

static void py_err(PyreVm *vm, const char *msg) { vm->failed = 1; snprintf(vm->error, sizeof(vm->error), "%s (at line %d)", msg, vm->line); }
static void py_err_v(PyreVm *vm, const char *msg, long v) { vm->failed = 1; snprintf(vm->error, sizeof(vm->error), "%s: %ld (at line %d)", msg, v, vm->line); }
static void py_err_tok(PyreVm *vm, const char *msg, const char *tok) { vm->failed = 1; snprintf(vm->error, sizeof(vm->error), "%s \"%s\" (at line %d)", msg, tok, vm->line); }

static int py_push(PyreVm *vm, long v) {
    if (vm->depth >= PYRE_STACK_MAX) { py_err(vm, "stack overflow"); return 0; }
    vm->stack[vm->depth++] = v;
    if (vm->depth > vm->high_water) vm->high_water = vm->depth;
    return 1;
}

static long py_pop(PyreVm *vm) { return vm->stack[--vm->depth]; }

/* Consume n arguments and hand them back in the order the SCRIPT wrote them. Postfix means the
   first token ends up DEEPEST, so a word that pops one at a time has to read bottom-up and every
   wrapper silently gets its coordinates backwards; indexing instead is what lets each word's
   argument list read exactly like the C function it wraps. Read a[] before pushing anything. */
static const long *py_args(PyreVm *vm, int n) {
    const long *a = vm->stack + vm->depth - n;
    vm->depth -= n;
    return a;
}

static void py_reg(PyreVm *vm, const char *name, const char *sig, int nargs, int nrets, PyreWordFn fn) {
    if (vm->word_count >= PYRE_MAX_WORDS) { py_err(vm, "too many words registered"); return; }
    for (int i = 0; i < vm->word_count; i++)
        if (!strcmp(vm->words[i].name, name)) { py_err(vm, "word registered twice"); return; }
    vm->words[vm->word_count++] = (PyreWord){ name, sig, fn, nargs, nrets };
}

static PyreWord *py_find_word(PyreVm *vm, const char *name) {
    for (int i = 0; i < vm->word_count; i++) if (!strcmp(vm->words[i].name, name)) return &vm->words[i];
    return NULL;
}

/* Tokens are read one at a time so that parse-time words (CONSTANT) can claim the token after
   them. Comments run from '#' or '\' to end of line, which keeps a script diffable and lets a
   commented-out line disable a build step. */
static int py_space(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static const char *py_token(PyreVm *vm, const char *p, char *out) {
    int n = 0;
    for (;;) {
        while (*p && py_space((unsigned char)*p)) { if (*p == '\n') vm->line++; p++; }
        if (*p == '#' || *p == '\\') { while (*p && *p != '\n') p++; continue; }
        break;
    }
    out[0] = 0;
    if (!*p) return NULL;

    while (*p && !py_space((unsigned char)*p)) {
        if (n >= PYRE_NAME_MAX - 1) { py_err(vm, "token too long"); return NULL; }
        out[n++] = *p++;
    }
    out[n] = 0;
    return p;
}

/* $RRGGBB, 0x..., decimal, and negatives. '$' exists because a colour is the commonest literal
   in a mesh script and 8 hex digits as a bare number is unreadable. strtol is called with an
   explicit base rather than 0 on purpose: base 0 reads a leading zero as OCTAL, so a coordinate
   typo like 016 would silently become 14. A typo should be an error, never a different number. */
static int py_number(const char *tok, long *outv) {
    const char *d = tok;
    int neg = 0, base = 10;

    if (*d == '$') { base = 16; d++; }
    if (*d == '-') { neg = 1;  d++; }
    if (d[0] == '0' && (d[1] == 'x' || d[1] == 'X')) { base = 16; d += 2; }

    const char *first = d;
    for (; *d; d++) {
        char c = *d;
        int digit = (c >= '0' && c <= '9') ||
                    (base == 16 && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')));
        if (!digit) return 0;
    }
    if (d == first) return 0;

    long v = strtol(first, NULL, base);
    *outv = neg ? -v : v;
    return 1;
}

static int py_run(PyreVm *vm, const char *src) {
    char tok[PYRE_NAME_MAX];
    const char *p = src;
    vm->line = 1;

    while (!vm->failed) {
        p = py_token(vm, p, tok);
        if (!p || !tok[0]) break;

        /* Names are checked before words so a CONSTANT cannot shadow a builtin. */
        long num;
        if (py_number(tok, &num)) { py_push(vm, num); continue; }

        int named = 0;
        for (int i = 0; i < vm->name_count; i++)
            if (!strcmp(vm->names[i].name, tok)) { py_push(vm, vm->names[i].value); named = 1; break; }
        if (named) continue;

        if (!strcmp(tok, "CONSTANT")) {
            const char *after = py_token(vm, p, tok);
            if (!after || !tok[0]) { py_err(vm, "CONSTANT wants a name"); break; }
            if (vm->depth < 1)     { py_err(vm, "CONSTANT: nothing on the stack to name"); break; }
            if (vm->name_count >= PYRE_MAX_NAMES) { py_err(vm, "too many names"); break; }
            for (int i = 0; i < vm->name_count; i++)
                if (!strcmp(vm->names[i].name, tok)) { py_err(vm, "name already defined"); break; }
            if (vm->failed) break;
            PyreName *n = &vm->names[vm->name_count++];
            snprintf(n->name, PYRE_NAME_MAX, "%s", tok);
            n->value = py_pop(vm);
            p = after;
            continue;
        }

        PyreWord *w = py_find_word(vm, tok);
        if (!w) { py_err_tok(vm, "unknown word", tok); break; }

        int need = w->nargs < 0 ? -w->nargs : w->nargs;
        if (vm->depth < need) {
            snprintf(vm->error, sizeof(vm->error),
                     "%s: wants %d value%s on the stack, found %d (at line %d)",
                     w->name, need, need == 1 ? "" : "s", vm->depth, vm->line);
            vm->failed = 1;
            break;
        }
        if (vm->depth - need + w->nrets > PYRE_STACK_MAX) { py_err(vm, "stack overflow"); break; }

        /* The word pops its own args, in the order the script wrote them. */
        if (!w->fn(vm)) break;
    }

    /* A leftover value means the script and the word table disagree about arity somewhere --
       the one failure mode an interpreted builder format actually suffers from. Catching it
       here turns "every later command used the wrong number" into a line number. */
    if (!vm->failed && vm->depth != 0)
        snprintf(vm->error, sizeof(vm->error), "%d value%s left on the stack -- an earlier word "
                 "took the wrong number of arguments (script ended at line %d)",
                 vm->depth, vm->depth == 1 ? " was" : "s were", vm->line), vm->failed = 1;

    return !vm->failed;
}

static int py_run_file(PyreVm *vm, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(vm->error, sizeof(vm->error), "cannot open script \"%s\"", path); return 0; }

    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *src = malloc((size_t)len + 1);
    if (!src) { fclose(f); snprintf(vm->error, sizeof(vm->error), "out of memory"); return 0; }

    size_t got = fread(src, 1, (size_t)len, f);
    src[got] = 0;
    fclose(f);

    int ok = py_run(vm, src);
    free(src);
    return ok;
}

static void py_init(PyreVm *vm) {
    memset(vm, 0, sizeof(*vm));
}

#endif /* PYRE_VM_H */
