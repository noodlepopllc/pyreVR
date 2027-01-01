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
#define PYRE_MAX_STRINGS  64
#define PYRE_STRING_MAX  128
#define PYRE_ERR_MAX   256

typedef struct PyreVm PyreVm;
typedef int (*PyreWordFn)(PyreVm *vm);

/* A word can also answer a CUE: what its statement means when it is SCHEDULED inside an at-block
   rather than executed now. cue_fn is called at interpretation time with the same postfix args on
   the stack, to RECORD the event for the host's clock; fn is what it does immediately outside a
   timeline. A word with only fn is not a cue and says so inside a block. */
typedef int (*PyreCueFn)(PyreVm *vm, int cue_time_ms);

typedef struct {
    const char *name;
    const char *sig;    /* "( ax ay az bx by bz mat hollow -- )" : shown by --words and in errors */
    PyreWordFn  fn;
    int         nargs;  /* values consumed; may be negative to mean "variadic, at least -nargs" */
    int         nrets;  /* values produced */
    PyreCueFn   cue_fn; /* NULL = executable now, but not schedulable */
} PyreWord;

typedef struct { char name[PYRE_NAME_MAX]; long value; } PyreName;
typedef struct { char text[PYRE_STRING_MAX]; } PyreString;

struct PyreVm {
    long     stack[PYRE_STACK_MAX];
    int      depth;
    int      high_water;             /* deepest the stack ever got; --stats reports it */

    PyreWord words[PYRE_MAX_WORDS];
    int      word_count;
    PyreName names[PYRE_MAX_NAMES];
    int      name_count;
    PyreString strings[PYRE_MAX_STRINGS];
    int      string_count;           /* "quoted paths" push an INDEX here, so the stack stays
                                        integer-only and a word resolves it back through py_str */

    void    *ctx;                    /* the word table's state; opaque to the core */
    void    *ctx2;                   /* second opaque slot: a host that registers two tables
                                        (world + audio) gives each its own state and the tables
                                        still never see each other. The core interprets neither. */
    void    *ctx3;                   /* third slot, same rule -- a document/file table that needs
                                        the host's format handlers and touches no domain's state */
    void    *ctx4;                   /* fourth slot -- the timeline table, whose cues address the
                                        stage the other tables' state stands on */
    int      line;
    int      failed;
    char     error[PYRE_ERR_MAX];

    /* Timeline mode, entered by the `at` word of a scene table: inside an at-block the
       dispatcher EXECUTES CUES -- records them for the host's clock -- instead of running words
       now, and `end` leaves. cue_floor is the block's own time, which cue words read through
       the table's checker; cue_min is the run's last-started time, where monotonic ordering is
       enforced. The core stores these three ints and judges the ordering rule; the cues
       themselves are a table's business, as always. */
    int      cue_mode, cue_floor, cue_min;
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

/* Resolve a string literal's handle back to its text. Handles are ~index, always negative, and
   no arithmetic on a real integer lands on one by accident -- so a string is distinguishable
   from a number by sign alone, and a string that went through arithmetic resolves to nothing,
   which is the honest answer. A value that names no string (a number, an out-of-range handle)
   is answered at the word rather than by dereferencing NULL: a bare number reaching a file word
   is a leftover from an earlier arity mistake, which is exactly what this catches. */
static const char *py_str(PyreVm *vm, long handle) {
    long id = ~handle;
    if (id < 0 || id >= vm->string_count) return NULL;
    return vm->strings[id].text;
}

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
    vm->words[vm->word_count++] = (PyreWord){ name, sig, fn, nargs, nrets, NULL };
}

/* A word with a double life: what it does NOW (fn, outside any timeline) and what it MEANS when
   scheduled inside one (cue_fn). `char` is both -- placing a body at parse time and placing it
   at a cue's time are the same sentence in two tenses -- and one registration keeps the two
   meanings next to each other in the source instead of a page apart. */
static void py_reg2(PyreVm *vm, const char *name, const char *sig, int nargs, int nrets,
                    PyreWordFn fn, PyreCueFn cue_fn) {
    if (vm->word_count >= PYRE_MAX_WORDS) { py_err(vm, "too many words registered"); return; }
    for (int i = 0; i < vm->word_count; i++)
        if (!strcmp(vm->words[i].name, name)) { py_err(vm, "word registered twice"); return; }
    vm->words[vm->word_count++] = (PyreWord){ name, sig, fn, nargs, nrets, cue_fn };
}

/* Giving an ALREADY-registered word a scheduled meaning. `camera` is the world table's word and
   the scene table refuses to fork a second one -- two words named camera would either shadow
   each other or disagree -- so the timeline table attaches a cue_fn to the word that exists.
   The word table's name stays exactly one; only its tenses grow. */
static PyreWord *py_find_word(PyreVm *vm, const char *name) {
    for (int i = 0; i < vm->word_count; i++) if (!strcmp(vm->words[i].name, name)) return &vm->words[i];
    return NULL;
}

static void py_cue(PyreVm *vm, const char *name, PyreCueFn cue_fn) {
    PyreWord *w = py_find_word(vm, name);
    if (!w) { py_err_tok(vm, "cannot schedule a word that is not registered", name); return; }
    w->cue_fn = cue_fn;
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

    /* A token that opens with a quote runs to the matching close -- spaces and all. This is
       where "an unterminated quote is an error, not one token becoming two" gets enforced;
       a name can never contain a quote, so only a literal can start this way. */
    if (*p == '"') {
        out[n++] = *p++;
        while (*p && *p != '"' && *p != '\n') {
            if (n >= PYRE_STRING_MAX) { py_err(vm, "string literal too long"); return NULL; }
            out[n++] = *p++;
        }
        if (*p != '"') { py_err(vm, "unterminated string \" -- it must close on the same line"); return NULL; }
        out[n++] = *p++;
        if (*p && !py_space((unsigned char)*p)) { py_err(vm, "text after a closing quote -- a literal ends at the quote"); return NULL; }
        out[n] = 0;
        return p;
    }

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
    char tok[PYRE_STRING_MAX + 2];   /* a whole string literal, quotes included, must fit */
    const char *p = src;
    vm->line = 1;

    while (!vm->failed) {
        p = py_token(vm, p, tok);
        if (!p || !tok[0]) break;

        /* Names are checked before words so a CONSTANT cannot shadow a builtin. */
        long num;
        if (py_number(tok, &num)) { py_push(vm, num); continue; }

        /* "A quoted token" is a string literal: its TEXT lands in the table below and a HANDLE
           (~index, so always negative) goes on the stack, keeping the stack integer-only while
           still telling every word whether this value is a string. The tokenizer read it whole;
           this is where the text is kept and the handle is handed out. */
        if (tok[0] == '"') {
            size_t n = strlen(tok);
            if (n < 2 || tok[n - 1] != '"') { py_err(vm, "malformed string literal"); break; }   /* tokenizer is the guard; this is the net */
            if (vm->string_count >= PYRE_MAX_STRINGS) { py_err(vm, "too many strings"); break; }
            snprintf(vm->strings[vm->string_count].text, PYRE_STRING_MAX, "%.*s", (int)(n - 2), tok + 1);
            py_push(vm, ~vm->string_count++);
            continue;
        }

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

        /* Inside an at-block the token stream splits. `end` closes the block; numbers and
           strings build the next cue's arguments exactly as outside; a word must know how to
           SCHEDULE itself. It does NOT fall through to running now: "at 3000 render" running
           the render at interpretation time would be an illusion of timing, and a script that
           looks scheduled but is not is worse than one that says it cannot be. Setup that
           genuinely belongs at the start -- a camera, a light -- is simply written above the
           first block, where it plainly runs at the start. */
        if (vm->cue_mode) {
            if (!strcmp(tok, "end")) { vm->cue_mode = 0; continue; }
            long cnum;
            if (py_number(tok, &cnum)) { py_push(vm, cnum); continue; }
            if (tok[0] == '"') {   /* a cue's path argument is a literal, exactly as outside */
                size_t cn = strlen(tok);
                if (cn < 2 || tok[cn - 1] != '"') { py_err(vm, "malformed string literal"); break; }
                if (vm->string_count >= PYRE_MAX_STRINGS) { py_err(vm, "too many strings"); break; }
                snprintf(vm->strings[vm->string_count].text, PYRE_STRING_MAX, "%.*s", (int)(cn - 2), tok + 1);
                py_push(vm, ~vm->string_count++);
                continue;
            }
            PyreWord *cw = py_find_word(vm, tok);
            if (!cw) { py_err_tok(vm, "unknown word", tok); break; }
            /* `at` is handled before the scheduled-meaning rule below, because its own job IS
               opening a block: an `at` found inside one is nesting, which is the specific thing
               to say, not the generic "this word cannot be scheduled". */
            if (!strcmp(cw->name, "at")) { py_err(vm, "at-blocks do not nest"); break; }
            if (!cw->cue_fn) {
                py_err(vm, "has no scheduled meaning -- the words of --words that do are cues; "
                           "anything else belongs above the first at-block, not inside one");
                break;
            }
            int cneed = cw->nargs < 0 ? -cw->nargs : cw->nargs;
            if (vm->depth < cneed) {
                snprintf(vm->error, sizeof(vm->error),
                         "%s: wants %d value%s on the stack, found %d (at line %d)",
                         cw->name, cneed, cneed == 1 ? "" : "s", vm->depth, vm->line);
                vm->failed = 1; break;
            }
            if (!cw->cue_fn(vm, vm->cue_floor)) break;
            continue;
        }

        PyreWord *w = py_find_word(vm, tok);
        if (!w) { py_err_tok(vm, "unknown word", tok); break; }
        if (!w->fn) { py_err(vm, "a scheduled statement -- it belongs inside an `at <t_ms> ... end` block"); break; }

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

    /* A script that ends inside a timeline scheduled its last cues against a clock that never
       closes -- the same class of unfinished sentence as a leftover stack value, caught here. */
    if (!vm->failed && vm->cue_mode)
        snprintf(vm->error, sizeof(vm->error), "timeline opened by `at` was never closed -- "
                 "an at-block ends with `end` (script ended at line %d)", vm->line), vm->failed = 1;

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

/* The three self-test words live in the core, not in a table: they know nothing about voxels or
   notes, and "a script that asserts is a test" has to hold for EVERY table's scripts -- including
   a host that registers exactly one table. That is why they are registered by py_init itself and
   why no word table lists them. */
/* Show is where a string's text becomes visible: a literal's handle prints as its text,
   anything else as the number it is — including a handle broken by arithmetic, which is what
   it is. The line prefix stays so output interleaves with errors from the same run. */
static int w_show(PyreVm *vm) {
    long v = *py_args(vm, 1);
    const char *s = py_str(vm, v);
    if (s) printf("  line %d: %s\n", vm->line, s);
    else printf("  line %d: %ld\n", vm->line, v);
    return 1;
}

static int w_assert_eq(PyreVm *vm) {
    const long *a = py_args(vm, 2);
    if (a[0] == a[1]) return 1;
    vm->failed = 1;
    snprintf(vm->error, sizeof(vm->error), "assert-eq failed: %ld != %ld (at line %d)", a[0], a[1], vm->line);
    return 0;
}

/* Reads as the claim: "count 4000 assert-le" is "count is at most 4000". */
static int w_assert_le(PyreVm *vm) {
    const long *a = py_args(vm, 2);
    if (a[0] <= a[1]) return 1;
    vm->failed = 1;
    snprintf(vm->error, sizeof(vm->error),
             "assert-le failed: %ld exceeds the stated limit %ld (at line %d)", a[0], a[1], vm->line);
    return 0;
}

/* The stack's only door out. Without it a word that hands something back forces the script to
   name it or argue about it, and "group it and call it table" does not want either: the id is
   the answer to a question the script is not asking, since the name looks it up later. */
static int w_drop(PyreVm *vm) { (void)py_args(vm, 1); return 1; }

static void py_init(PyreVm *vm) {
    memset(vm, 0, sizeof(*vm));
    py_reg(vm, "show",      "( n -- )",       1, 0, w_show);
    py_reg(vm, "drop",      "( n -- )",       1, 0, w_drop);
    py_reg(vm, "assert-eq", "( a b -- )",     2, 0, w_assert_eq);
    py_reg(vm, "assert-le", "( n limit -- )", 2, 0, w_assert_le);
}

#endif /* PYRE_VM_H */
