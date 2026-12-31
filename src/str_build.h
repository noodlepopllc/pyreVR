#ifndef STR_BUILD_H
#define STR_BUILD_H
/* str_build.h -- build a string one piece at a time.
 *
 * tcc's printf-family calls go wrong when a long argument list mixes doubles, `%%` and `%s`: the
 * arguments land in the wrong slots, so a HUD that should read `100%` reads `1768750%` and a path
 * reads as `(null)`, and the frame pointer is left unbalanced, which segfaults several calls later in
 * whatever function happens to be next. It reproduces at every optimisation level and only in a loop,
 * which makes it look like a bug in the code far away from the format string.
 *
 * So: one value per call, and no double conversion sharing a call with a string. These three helpers
 * make that readable, and formatting a time as integer milliseconds is as fast to read as `%.3fs`.
 */

#include <string.h>
#include <stdio.h>

static char *put(char *p, const char *text) { strcpy(p, text); return p + strlen(text); }
static char *puti(char *p, const char *fmt, int a) { return p + sprintf(p, fmt, a); }
/* Two integers in one format, for the common "K3 of 8" shape. Plain int args are the boring case the
   variadic bug never touches - it is doubles mixed with %s that go wrong. */
static char *putii(char *p, const char *fmt, int a, int b) { return p + sprintf(p, fmt, a, b); }
static char *puts_(char *p, const char *fmt, const char *a) { return p + sprintf(p, fmt, a); }

/* Milliseconds instead of seconds with three decimals, for the same reason as everything else here. */
static char *put_ms(char *p, const char *fmt, float seconds) {
    return puti(p, fmt, (int)(seconds * 1000.0f));
}

#endif
