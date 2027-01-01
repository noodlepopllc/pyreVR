#ifndef PICK_FILE_H
#define PICK_FILE_H
/* pick_file.h -- the standard Windows Open and Save As boxes, and nothing else.
 *
 * Every tool in this project reads and writes a plain-text file, and until now the only way to say
 * which one was to set PYRE_DATA or rename something behind the program's back. This is the normal
 * replacement: the same dialog Explorer uses, so a project folder anywhere on disk is one click away.
 *
 * Two things make this header longer than it would be anywhere else:
 *
 *  - tcc ships no commdlg.h, so OPENFILENAME and the flags are declared by hand below. The layout is
 *    the 32-bit one and is asserted at runtime by sizeof, because a field that drifts by four bytes
 *    does not fail to compile -- it makes the dialog read a pointer from where a length belongs.
 *
 *  - tcc ships no comdlg32.def either, and `tcc/` is git-ignored, so `-lcomdlg32` would work here and
 *    break on the next clone. comdlg32.dll is therefore resolved at runtime, which needs no import
 *    library, no extra flag in build.sh, and no file that a fresh checkout is missing. The cost is one
 *    LoadLibrary per call, which is nothing next to the dialog the user is about to open.
 */

#include <windows.h>

/* Declared by hand because commdlg.h is absent; the field order and sizes must match exactly. */
typedef struct {
    DWORD   lStructSize;
    HWND    hwndOwner;
    HINSTANCE hInstance;
    LPCSTR  lpstrFilter;
    LPSTR   lpstrCustomFilter;
    DWORD   nMaxCustFilter;
    DWORD   nFilterIndex;
    LPSTR   lpstrFile;
    DWORD   nMaxFile;
    LPSTR   lpstrFileTitle;
    DWORD   nMaxFileTitle;
    LPCSTR  lpstrInitialDir;
    LPCSTR  lpstrTitle;
    DWORD   Flags;
    WORD    nFileOffset;
    WORD    nFileExtension;
    LPCSTR  lpstrDefExt;
    LPARAM  lCustData;
    void    *lpfnHook;
    LPCSTR  lpTemplateName;
    void    *pvReserved;
    DWORD   dwReserved;
    DWORD   FlagsEx;
} PvrOpenFileName;

/* The flag values, from the documented constants. Written as numbers so nobody has to guess whether
   a header somewhere also defined them. */
#define OFN_OVERWRITEPROMPT   0x00000002u
#define OFN_HIDEREADONLY      0x00000004u
#define OFN_NOCHANGEDIR       0x00000008u
#define OFN_PATHMUSTEXIST     0x00000800u
#define OFN_FILEMUSTEXIST     0x00001000u
#define OFN_EXPLORER          0x00080000u

typedef int (WINAPI *PvrGetOpenFileName)(PvrOpenFileName *);
typedef int (WINAPI *PvrGetSaveFileName)(PvrOpenFileName *);
typedef DWORD (WINAPI *PvrCommDlgExtendedError)(void);

/* The last failure, for a banner that has to say more than "cancelled". Empty after a cancel, which
   is not an error -- the user changed their mind, and a tool that reports it as one teaches them to
   ignore the banner. */
static char g_pick_error[160] = "";

static const char *pick_error(void) { return g_pick_error; }

/* `filter` is the double-null-separated pair list Windows expects, e.g.
   "Character rigs\0*.char\0All files\0*.*\0". */
static int pick_file_dialog(HWND owner, int save, const char *title, const char *filter,
                            const char *def_ext, char *path, size_t cap) {
    static HMODULE comdlg = NULL;
    PvrGetOpenFileName get_open;
    PvrGetSaveFileName get_save;
    PvrCommDlgExtendedError ext_error;
    PvrOpenFileName of;
    int ok;

    g_pick_error[0] = 0;

    if (cap < 256) return snprintf(g_pick_error, sizeof g_pick_error,
                                   "the path buffer is too small for a file dialog"), 0;

    if (!comdlg) comdlg = LoadLibraryA("comdlg32.dll");
    if (!comdlg) return snprintf(g_pick_error, sizeof g_pick_error,
                                 "comdlg32.dll could not be loaded"), 0;

    if (sizeof(PvrOpenFileName) != 88)
        return snprintf(g_pick_error, sizeof g_pick_error,
                        "OPENFILENAME is %d bytes, expected 88: the declaration does not match this "
                        "Windows", (int)sizeof(PvrOpenFileName));

    /* NOCHANGEDIR matters here more than in most programs: every tool in this repo resolves assets
       relative to the current directory, so a dialog that left the CWD wherever the user browsed
       would quietly change what the NEXT load means. */
    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner   = owner;
    of.lpstrFilter = filter;
    of.lpstrFile   = path;
    of.nMaxFile    = (DWORD)cap;
    of.lpstrTitle  = title;
    of.lpstrDefExt = def_ext;
    of.Flags       = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR
                   | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);

    if (save) {
        get_save = (PvrGetSaveFileName)GetProcAddress(comdlg, "GetSaveFileNameA");
        if (!get_save) return snprintf(g_pick_error, sizeof g_pick_error,
                                       "GetSaveFileNameA is missing from comdlg32.dll"), 0;
        ok = get_save(&of);
    } else {
        get_open = (PvrGetOpenFileName)GetProcAddress(comdlg, "GetOpenFileNameA");
        if (!get_open) return snprintf(g_pick_error, sizeof g_pick_error,
                                       "GetOpenFileNameA is missing from comdlg32.dll"), 0;
        ok = get_open(&of);
    }

    if (!ok) {
        /* Zero means the user cancelled. Anything else is a real failure with a code worth showing. */
        ext_error = (PvrCommDlgExtendedError)GetProcAddress(comdlg, "CommDlgExtendedError");
        DWORD code = ext_error ? ext_error() : 0;
        if (code) snprintf(g_pick_error, sizeof g_pick_error, "file dialog error 0x%04X", (unsigned)code);
        return 0;
    }
    return 1;
}

/* Open an existing file. `path` keeps the chosen name, and is untouched when the user cancels. */
static int pick_file_open(HWND owner, const char *title, const char *filter, char *path, size_t cap) {
    return pick_file_dialog(owner, 0, title, filter, NULL, path, cap);
}

/* Choose where to write. Seeded with `path` so the dialog opens on the file already in use. */
static int pick_file_save(HWND owner, const char *title, const char *filter, const char *def_ext,
                          char *path, size_t cap) {
    return pick_file_dialog(owner, 1, title, filter, def_ext, path, cap);
}

#endif
