/*
 * Wizardry VII zh-TW overlay: proxy SDL.dll for DOSBox 0.74-3 (output=surface, scaler=none, aspect=false).
 *
 * DOSBox renders into an off-screen "fake" screen at the game's own resolution. On every present we read
 * the English text back from those pixels (exact match against the game's VBFONT0 6x6 glyphs), enlarge the
 * frame to the real window and draw the Chinese text at window resolution. The overlay is rebuilt from the
 * current frame each time, so text that leaves the game screen leaves the overlay too. Game files are not
 * modified.
 */
#define WIN32_LEAN_AND_MEAN
#include <limits.h>
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <wctype.h>
#include <stdlib.h>
#include <string.h>
#include <emmintrin.h>
#ifndef OFFLINE
#include "sdl_exports.h"
#endif

/* ------------------------------------------------------------------ SDL 1.2 ABI (only what we touch) */
typedef struct { int16_t x, y; uint16_t w, h; } SDL_Rect;
typedef struct SDL_Surface {
    uint32_t flags; void *format; int w, h; uint16_t pitch; void *pixels; int offset; void *hwdata;
    SDL_Rect clip_rect; uint32_t unused1, locked; void *map; unsigned format_version; int refcount;
} SDL_Surface;
typedef struct { uint8_t type, which, state; uint16_t x, y; int16_t xrel, yrel; } SDL_Motion;
typedef struct { uint8_t type, which, button, state; uint16_t x, y; } SDL_Button;
typedef struct { uint8_t type, which, state; struct { uint8_t scancode; int sym, mod; uint16_t unicode; } keysym; } SDL_Key;
#define SDLK_F7 288
#define SDLK_BACKQUOTE 96
#define SDLK_F8 289
#define KMOD_CTRL 0x00C0
#define KMOD_ALT 0x0300

static SDL_Surface *(*r_SetVideoMode)(int, int, int, uint32_t);
static SDL_Surface *(*r_CreateRGBSurface)(uint32_t, int, int, int, uint32_t, uint32_t, uint32_t, uint32_t);
static void (*r_FreeSurface)(SDL_Surface *);
static int (*r_UpperBlit)(SDL_Surface *, SDL_Rect *, SDL_Surface *, SDL_Rect *);
static int (*r_Flip)(SDL_Surface *);
static void (*r_UpdateRects)(SDL_Surface *, int, SDL_Rect *);
static void (*r_Quit)(void);
static void (*r_QuitSubSystem)(uint32_t);
static int (*r_PollEvent)(void *);
static int (*r_LockSurface)(SDL_Surface *);
static void (*r_UnlockSurface)(SDL_Surface *);
static int (*r_putenv)(const char *);

/* ------------------------------------------------------------------ settings and data */
#define GW 320
#define GH 200
#define CELL 6
#define BUTTON_FACE 0xE3BA10                    /* the gold of the game's command buttons */
#define MAXENT 4096
#define MAXREF 100000
#define MAXHIT 96
#define MAXMATCH 192

static HMODULE g_self;
static wchar_t g_dir[MAX_PATH];                 /* <dll folder>\zhtw */
static wchar_t g_gamedir[MAX_PATH], g_fontface[64];
static int g_story_cfg = 11, g_override, g_panels_cfg = 1, g_logsize_cfg = 17;
static int g_scale = 0, g_textsize = 8, g_aspect43 = 1, g_capture = 0, g_debug = 0, g_record = 0;

/* o1, o2: where each line starts in the box; both 0 in a list, uneven where a two-line name is centred */
typedef struct { char en[56], en2[24]; int n, n2, w, o1, o2; wchar_t zh[64]; uint8_t *cov, *edge; int bw, bh, px; } Entry;
static Entry g_ent[MAXENT];
static int g_nent;
static uint8_t g_isitem[MAXENT];                /* the entry is the name of a thing that can be carried */
/* where to look for an entry: by two neighbouring letters of its first line, or by one for very short words */
typedef struct { int next; uint16_t ent; uint8_t k; } Ref;
static Ref g_ref[MAXREF];
static int g_nref = 1, g_by1[128], g_by2[128][128];
static int g_gbits[128], g_maxbits;

static void add_ref(int *head, int ent, int k)
{
    if (g_nref >= MAXREF) return;
    Ref r = { *head, (uint16_t)ent, (uint8_t)k };
    g_ref[g_nref] = r;
    *head = g_nref++;
}

static void index_entry(int ent)
{
    const Entry *e = &g_ent[ent];
    int pairs = 0;
    for (int k = 0; e->n > 3 && k + 1 < e->n; k++) {
        int a = e->en[k] & 127, b = e->en[k + 1] & 127;
        if (g_gbits[a] < 4 || g_gbits[b] < 4) continue;
        add_ref(&g_by2[a][b], ent, k);
        pairs++;
    }
    for (int k = 0; !pairs && k < e->n; k++)
        if (g_gbits[e->en[k] & 127] >= 4) add_ref(&g_by1[e->en[k] & 127], ent, k);
}

static uint64_t g_glyph[128];                   /* bit (y*6+x) */
static int g_first[36], g_nfirst;               /* distinct "first set pixel" positions of the glyphs */
static struct { uint64_t key; uint8_t ch; } g_hash[512];

static unsigned hash36(uint64_t k) { return (unsigned)((k * 0x9E3779B97F4A7C15ULL) >> 55); }

typedef struct { int w, h; uint8_t px[32 * 32]; int d0, d1, s0, s1; } Sprite;   /* d: pixels that differ, s: that match */
static Sprite g_ptr[4];
static int g_nptr;

static void logf_(const char *fmt, ...)
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%ls\\log.txt", g_dir);
    FILE *f = _wfopen(path, L"ab");
    if (!f) return;
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputs("\r\n", f); fclose(f);
}

static uint8_t *read_file(const wchar_t *dir, const wchar_t *name, long *len)
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%ls\\%ls", dir, name);
    FILE *f = _wfopen(path, L"rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = calloc(n + 1, 1);
    if (fread(b, 1, n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (len) *len = n;
    return b;
}

/* The names in the 72-byte item records of SCENARIO.DBS, and the "?SWORD" of things not yet assayed: all that can be
 * in the player's hand. A name is stored as drawn, with "/" where it takes two lines. */
static void mark_items(void)
{
    long len = 0;
    uint8_t *f = read_file(g_gamedir, L"SCENARIO.DBS", &len);
    if (!f) logf_("cannot read SCENARIO.DBS from the game folder");
    static char names[1024][25];
    int n = 0;
    for (long o = 896; f && o + 72 <= len && o < 60000 && n < 1024; o += 72) {
        char *d = names[n];
        memcpy(d, f + o, 24);
        d[24] = 0;
        for (char *p = d; *p; p++)
            if (*p == '/') *p = ' ';
        n += d[0] != 0;
    }
    free(f);
    for (int i = 0; i < g_nent; i++) {
        const Entry *e = &g_ent[i];
        char full[96];
        snprintf(full, sizeof full, e->n2 ? "%s %s" : "%s", e->en, e->en2);
        for (char *p = full; *p; p++)
            if (*p == '/') *p = ' ';
        g_isitem[i] = full[0] == '?';
        for (int k = 0; k < n && !g_isitem[i]; k++) g_isitem[i] = !strcmp(full, names[k]);
    }
}

static void load_data(void)
{
    wchar_t ini[MAX_PATH], rel[MAX_PATH], tmp[MAX_PATH];
    _snwprintf(ini, MAX_PATH, L"%ls\\config.ini", g_dir);
    GetPrivateProfileStringW(L"overlay", L"gamedir", L"..\\..\\game", rel, MAX_PATH, ini);
    if (rel[1] == L':' || (rel[0] == L'\\' && rel[1] == L'\\')) wcscpy(tmp, rel);   /* a full path, as the installer writes it */
    else _snwprintf(tmp, MAX_PATH, L"%ls\\%ls", g_dir, rel);
    if (!g_override) GetFullPathNameW(tmp, MAX_PATH, g_gamedir, NULL);
    GetPrivateProfileStringW(L"overlay", L"font", L"Microsoft JhengHei", g_fontface, 64, ini);
    g_textsize = GetPrivateProfileIntW(L"overlay", L"textsize", 8, ini);
    g_story_cfg = GetPrivateProfileIntW(L"overlay", L"storysize", 11, ini);
    g_scale = GetPrivateProfileIntW(L"overlay", L"scale", 0, ini);
    g_aspect43 = GetPrivateProfileIntW(L"overlay", L"aspect43", 1, ini);
    g_capture = GetPrivateProfileIntW(L"overlay", L"capture", 0, ini);
    g_debug = GetPrivateProfileIntW(L"overlay", L"debug", 0, ini);
    g_record = GetPrivateProfileIntW(L"overlay", L"record", 0, ini);
    g_panels_cfg = GetPrivateProfileIntW(L"overlay", L"panels", 1, ini);
    g_logsize_cfg = GetPrivateProfileIntW(L"overlay", L"logsize", 17, ini);

    long len = 0;
    uint8_t *f = read_file(g_gamedir, L"VBFONT0.VGA", &len);
    if (f && len >= 16 + 256 + 128 * CELL) {
        const uint8_t *g = f + 16 + 256;
        for (int c = 33; c < 127; c++) {
            uint64_t m = 0; int first = -1, bits = 0;
            for (int y = 0; y < CELL; y++)
                for (int x = 0; x < CELL; x++)
                    if (g[c * CELL + y] & (0x80 >> x)) {
                        m |= 1ULL << (y * CELL + x); bits++;
                        if (first < 0) first = y * CELL + x;
                    }
            g_glyph[c] = m; g_gbits[c] = bits;
            if (bits < 4) continue;             /* dots and dashes match noise everywhere */
            if (bits > g_maxbits) g_maxbits = bits;
            unsigned h = hash36(m);
            while (g_hash[h].key && g_hash[h].key != m) h = (h + 1) & 511;
            if (!g_hash[h].key) { g_hash[h].key = m; g_hash[h].ch = (uint8_t)c; }
            int k = 0;
            while (k < g_nfirst && g_first[k] != first) k++;
            if (k == g_nfirst) g_first[g_nfirst++] = first;
        }
    } else logf_("cannot read VBFONT0.VGA from the game folder");
    free(f);

    /* the ordinary arrow is not in VMPNTR*.VGA; its shape as seen on screen (same letter = same colour) */
    static const char *arrow[10] = { "KKKKKKK", "KfggggK", "KfijgK", "KfjlgK", "KfgfgoK",
                                     "KfKKfgoK", "KK  KfgoK", "     KfgoK", "      KfsK", "       KK" };
    Sprite *a = &g_ptr[g_nptr++];
    a->w = 10; a->h = 10;
    memset(a->px, 0xFF, sizeof a->px);
    for (int y = 0; y < 10; y++)
        for (int x = 0; arrow[y][x]; x++)
            if (arrow[y][x] != ' ') a->px[y * 10 + x] = (uint8_t)arrow[y][x];

    for (int i = 0; i < 3; i++) {
        wchar_t name[32];
        _snwprintf(name, 32, L"VMPNTR%d.VGA", i);
        f = read_file(g_gamedir, name, &len);
        if (f && len >= 2 && f[0] <= 32 && f[1] <= 32 && len >= 2 + f[0] * f[1]) {
            Sprite *s = &g_ptr[g_nptr++];
            s->w = f[0]; s->h = f[1];
            memcpy(s->px, f + 2, s->w * s->h);
        }
        free(f);
    }

    for (int i = 0; i < g_nptr; i++) {
        Sprite *s = &g_ptr[i];
        s->d0 = s->d1 = s->s0 = s->s1 = -1;
        for (int k = 0; k < s->w * s->h; k++) {
            if (s->px[k] == 0xFF) continue;
            if (s->d0 < 0) s->d0 = k;
            else if (s->d1 < 0 && s->px[k] != s->px[s->d0]) s->d1 = k;
            if (s->s0 < 0 && k % s->w + 1 < s->w && s->px[k + 1] == s->px[k]) { s->s0 = k; s->s1 = k + 1; }
        }
    }

    uint8_t *d = read_file(g_dir, L"dict.txt", &len);
    if (!d) { logf_("cannot read dict.txt"); return; }
    char *p = (char *)d;
    if (len >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    while (*p && g_nent < MAXENT) {
        char *eol = p + strcspn(p, "\r\n");
        char *next = eol + strspn(eol, "\r\n");
        *eol = 0;
        char *tab = strchr(p, '\t');
        if (*p != '#' && tab && tab > p && tab - p < 56) {
            Entry *e = &g_ent[g_nent];
            memcpy(e->en, p, tab - p);
            char *slash = memchr(e->en, '/', tab - p);
            e->n = (int)(tab - p);
            if (slash && e->en + e->n - slash - 1 < 24) {       /* "A/B": two lines on screen */
                e->n2 = (int)(e->en + e->n - slash - 1);
                memcpy(e->en2, slash + 1, e->n2);
                e->n = (int)(slash - e->en);
                *slash = 0;
            }
            e->w = (e->n > e->n2 ? e->n : e->n2) * CELL;
            if (MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, e->zh, 64) > 0) {
                index_entry(g_nent++);
                /* the heading of the item window centres the two lines; the lists set them under one another */
                if (e->n2 && e->n != e->n2 && g_nent < MAXENT) {
                    Entry *c = &g_ent[g_nent];
                    *c = *e;
                    c->o1 = (c->w - c->n * CELL) / 2; c->o2 = (c->w - c->n2 * CELL) / 2;
                    index_entry(g_nent++);
                }
            }
        }
        p = next;
    }
    free(d);
    mark_items();
    logf_("loaded %d entries, %d pointer sprites", g_nent, g_nptr);
}

/* ------------------------------------------------------------------ screen reading */
static uint32_t F[GH][GW + 8], Fprev[GH][GW + 8];   /* 8 spare columns for 128-bit loads */
static uint32_t Fraw[GH][GW + 8];                /* the screen itself; F may have the item and pointer taken out */
static int g_fresh;                             /* a picture not looked at yet */
static uint8_t C[GH][GW];                       /* 1 = covered by the mouse pointer */
typedef struct { int16_t x; uint8_t ch; uint32_t col; } Hit;
static Hit g_hit[GH][MAXHIT];
static int g_nhit[GH];
typedef struct { int ent, x, y; uint32_t col; int left; } Match;
static Match g_match[MAXMATCH];
static int g_nmatch;
static int g_pseen, g_px = -1000, g_py = -1000;  /* pointer found on this frame; where it was last found */

static void find_pointer(void)
{
    memset(C, 0, sizeof C);
    g_pseen = 0;
    for (int i = 0; i < g_nptr; i++) {
        const Sprite *s = &g_ptr[i];
        if (s->d1 < 0 || s->s0 < 0) continue;
        int dx0 = s->d0 % s->w, dy0 = s->d0 / s->w, dx1 = s->d1 % s->w, dy1 = s->d1 / s->w;
        int sx0 = s->s0 % s->w, sy0 = s->s0 / s->w, sx1 = s->s1 % s->w, sy1 = s->s1 / s->w;
        for (int oy = 0; oy < GH; oy++)
            for (int ox = 0; ox < GW; ox++) {
                if (oy + dy1 < GH && ox + dx1 < GW && ox + dx0 < GW && F[oy + dy0][ox + dx0] == F[oy + dy1][ox + dx1]) continue;
                if (oy + sy0 < GH && ox + sx1 < GW && F[oy + sy0][ox + sx0] != F[oy + sy1][ox + sx1]) continue;
                uint32_t col[8]; uint8_t id[8]; int n = 0, checked = 0, ok = 1;
                for (int y = 0; ok && y < s->h && oy + y < GH; y++)
                    for (int x = 0; x < s->w && ox + x < GW; x++) {
                        uint8_t v = s->px[y * s->w + x];
                        if (v == 0xFF) continue;
                        uint32_t c = F[oy + y][ox + x];
                        int k = 0;
                        while (k < n && id[k] != v) k++;
                        if (k < n) { if (col[k] != c) { ok = 0; break; } }
                        else {
                            for (int j = 0; j < n; j++) if (col[j] == c) ok = 0;   /* indices differ => colours differ */
                            if (!ok || n == 8) { ok = 0; break; }
                            id[n] = v; col[n++] = c;
                        }
                        checked++;
                    }
                if (!ok || checked < 20 || n < 3) continue;
                for (int y = 0; y < s->h && oy + y < GH; y++)
                    for (int x = 0; x < s->w && ox + x < GW; x++)
                        if (s->px[y * s->w + x] != 0xFF) C[oy + y][ox + x] = 1;
                g_pseen = 1; g_px = ox; g_py = oy;
                return;
            }
    }
}

/*
 * An item being carried hangs from the pointer: a small red corner, then its picture, name and number, all moving
 * as one. The number is white like most labels, so over a button it looks like stray lettering; knowing where the
 * carried thing is tells that it is in front.
 */
#define CARRY_H 18
#define CARRY_NAME 16                          /* the item's name starts this far right of the corner */
#define CARRY_INK 0xFF4545
static int g_cx = -1000, g_cy = -1000;
static int g_cgone;                             /* pictures in a row without the corner */

static void find_carried(void)
{
    if (++g_cgone > 3) g_cx = g_cy = -1000;      /* the game rubs it out and draws it again: it is still there */
    for (int y = 1; y < GH - 3; y++)
        for (int x = 1; x < GW - 3; x++) {
#define RED(u, v) ((F[y + (v)][x + (u)] & 0xFFFFFF) == CARRY_INK)
            if (!RED(0, 0)) continue;
            if (RED(1, 0) && RED(2, 0) && RED(0, 1) && RED(1, 1) && RED(0, 2) && !RED(3, 0) && !RED(2, 1) &&
                !RED(1, 2) && !RED(0, 3) && !RED(-1, 0) && !RED(0, -1)) { g_cx = x; g_cy = y; g_cgone = 0; return; }
#undef RED
        }
}

/* bit (row*6+x) set where the 6x6 cell at (x,y) has colour col */
static uint64_t cell_mask(int x, int y, uint32_t col)
{
    __m128i c = _mm_set1_epi32((int)col);
    uint64_t m = 0;
    for (int r = 0; r < CELL; r++) {
        __m128i a = _mm_loadu_si128((const __m128i *)&F[y + r][x]);
        __m128i b = _mm_loadu_si128((const __m128i *)&F[y + r][x + 4]);
        int bits = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(a, c))) |
                   (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(b, c))) & 3) << 4;
        m |= (uint64_t)bits << (r * CELL);
    }
    return m;
}

static uint8_t D[GH][GW + 8];                   /* 1 = pixel differs from its right neighbour */

/* rescan cells whose left edge lies in [from,to]; hits elsewhere on the row are still valid */
static void scan_row(int y, int from, int to)
{
    Hit old[MAXHIT];
    int nold = g_nhit[y], n = 0, i = 0;
    memcpy(old, g_hit[y], nold * sizeof *old);
    while (i < nold && old[i].x < from) g_hit[y][n++] = old[i++];
    while (i < nold && old[i].x <= to) i++;
    if (from < 0) from = 0;
    if (to > GW - CELL) to = GW - CELL;
    int last = -100;                            /* last column with a colour change in this band */
    for (int x = from; x < from + CELL - 1; x++)
        for (int r = 0; r < CELL; r++) if (D[y + r][x]) last = x;
    for (int x = from; x <= to && n < MAXHIT; x++) {
        int e = x + CELL - 2;
        for (int r = 0; r < CELL; r++) if (D[y + r][e]) { last = e; break; }
        if (last < x) continue;                 /* flat cell: no glyph can be there */
        int best = 0; uint32_t bcol = 0;
        for (int k = 0; k < g_nfirst; k++) {
            int f = g_first[k];
            uint32_t col = F[y + f / CELL][x + f % CELL];
            if (f && F[y][x] == col) continue;  /* nothing before the first set pixel may have that colour */
            uint64_t m = cell_mask(x, y, col);
            if ((m & ((1ULL << f) - 1)) || __builtin_popcountll(m) > g_maxbits) continue;
            for (unsigned h = hash36(m); g_hash[h].key; h = (h + 1) & 511)
                if (g_hash[h].key == m) {
                    int c = g_hash[h].ch;
                    if (!best || g_gbits[c] > g_gbits[best]) { best = c; bcol = col; }
                    break;
                }
        }
        if (best) { g_hit[y][n].x = (int16_t)x; g_hit[y][n].ch = (uint8_t)best; g_hit[y][n].col = bcol; n++; }
    }
    while (i < nold && n < MAXHIT) g_hit[y][n++] = old[i++];
    g_nhit[y] = n;
}

static int hit_at(int y, int x, uint32_t col)
{
    for (int i = 0; i < g_nhit[y]; i++)
        if (g_hit[y][i].x == x && g_hit[y][i].col == col) return 1;
    return 0;
}

/* the "?" the game puts in front of an item nobody has identified: "?ARMOR (U)" */
static int unknown_mark(int y, int x, uint32_t col)
{
    if (x < 0 || (x >= CELL && hit_at(y, x - CELL, col))) return 0;
    for (int i = 0; i < g_nhit[y]; i++)
        if (g_hit[y][i].x == x && g_hit[y][i].col == col) return g_hit[y][i].ch == '?';
    return 0;
}

static int word_at(int y, int x, uint32_t col)
{
    for (int i = 0; i < CELL * CELL; i++)       /* a digit half under the pointer can read as a letter */
        if (x >= 0 && x + CELL <= GW && C[y + i / CELL][x + i % CELL]) return 0;
    for (int i = 0; i < g_nhit[y]; i++)
        if (g_hit[y][i].x == x && g_hit[y][i].col == col) return !strchr("0123456789+-(,", g_hit[y][i].ch);
    return 0;
}

static int is_word(const char *s, int n)
{
    for (int i = 0; i < g_nent; i++)
        if (g_ent[i].n == n && !memcmp(g_ent[i].en, s, n)) return 1;
    return 0;
}

/* A label the game prints hard against its value when the value is long, with no room for a space:
 * "RNKEXECUTIONER". Both halves are read where they stand. */
static const char *const g_glued[] = { "RNK" };

static int is_glued(const char *s, int n)
{
    for (int i = 0; i < (int)(sizeof g_glued / sizeof *g_glued); i++)
        if ((int)strlen(g_glued[i]) == n && !memcmp(g_glued[i], s, n)) return 1;
    return 0;
}

/* is such a label written in the cells ending at x? */
static int glued_before(int y, int x, uint32_t col)
{
    for (int i = 0; i < (int)(sizeof g_glued / sizeof *g_glued); i++) {
        int n = (int)strlen(g_glued[i]), k = 0;
        while (k < n && x >= n * CELL && cell_mask(x - (n - k) * CELL, y, col) == g_glyph[g_glued[i][k] & 127]) k++;
        if (k == n) return 1;
    }
    return 0;
}

/* Is the line s drawn with its left edge at (x0,y) in colour col? Pixels under the pointer are ignored. */
static int verify_line(const char *s, int n, int x0, int y, uint32_t col)
{
    int w = n * CELL, total = 0, seen = 0;
    if (x0 < 0 || x0 + w > GW || y >= GH) return 0;       /* a lower line may be cut by the edge, see verify */
    for (int k = 0; k < n; k++) {
        uint64_t m = s[k] == ' ' ? 0 : g_glyph[s[k] & 127];
        int lit = 0, shown = 0;
        for (int i = 0; i < CELL * CELL; i++) {
            int px = x0 + k * CELL + i % CELL, py = y + i / CELL, on = (int)((m >> i) & 1);
            if (py >= GH) continue;
            total += on;
            lit += on;
            if (C[py][px]) continue;
            if ((F[py][px] == col) != on) return 0;
            seen += on;
            shown += on;
        }
        /* "USE" beside the pointer must not be read as "MUSE" or "USES": when an end letter is wholly hidden and
         * the rest is a word by itself, there is no telling that the letter is there */
        if ((k == 0 || k == n - 1) && lit && !shown && is_word(s + (k == 0), n - 1)) return 0;
    }
    if (seen * 2 < total) return 0;
    /* reject when the string is cut out of a longer word */
    if (x0 >= CELL && hit_at(y, x0 - CELL, col) && !unknown_mark(y, x0 - CELL, col) && !glued_before(y, x0, col)) return 0;
    if (hit_at(y, x0 + w, col) && !is_glued(s, n)) return 0;
    return 1;
}

static int verify(const Entry *e, int x0, int y, uint32_t col)
{
    if (!verify_line(e->en, e->n, x0 + e->o1, y, col)) return 0;
    if (!e->n2) return 1;
    int ly = y + CELL;
    if (ly > GH - 2 || !verify_line(e->en2, e->n2, x0 + e->o2, ly, col)) return 0;
    if (ly <= GH - CELL) return 1;
    /* the bottom edge cuts the lower line: the rows left must be enough to tell which name it is */
    for (int i = 0; i < g_nent; i++) {
        const Entry *o = &g_ent[i];
        if (o != e && o->n2 && o->n == e->n && !memcmp(o->en, e->en, e->n) && strcmp(o->en2, e->en2) &&
            verify_line(o->en2, o->n2, x0 + e->o1 - o->o1 + o->o2, ly, col)) return 0;
    }
    return 1;
}

static int ent_height(const Entry *e) { return e->n2 ? 2 * CELL : CELL; }

static void add_match(int ent, int x0, int y, uint32_t col)
{
    int w = g_ent[ent].w, h = ent_height(&g_ent[ent]);
    for (int i = 0; i < g_nmatch; i++) {
        Match *m = &g_match[i];
        int mw = g_ent[m->ent].w, mh = ent_height(&g_ent[m->ent]);
        if (x0 < m->x + mw && m->x < x0 + w && y < m->y + mh && m->y < y + h) {
            if (w * h > mw * mh) { m->ent = ent; m->x = x0; m->y = y; m->col = col; }
            return;
        }
    }
    if (g_nmatch < MAXMATCH) { Match m = { ent, x0, y, col, 0 }; g_match[g_nmatch++] = m; }
}

/*
 * The pointer passing over a label must not turn it back into English. A word read on the previous frame stays as
 * long as every pixel that can still be seen is unchanged. The game redraws its pointer in place, so a frame may
 * show it half drawn and unrecognised: differences close to where it just was are forgiven too.
 */
static Match g_prev[MAXMATCH];
static int g_nprev;

static int still_there(const Match *m)
{
    const Entry *e = &g_ent[m->ent];
    int lit = 0, covered = 0, odd = 0;
    for (int line = 0; line <= (e->n2 != 0); line++) {
        const char *s = line ? e->en2 : e->en;
        int n = line ? e->n2 : e->n, y = m->y + line * CELL, left = m->x + (line ? e->o2 : e->o1);
        for (int k = 0; k < n; k++) {
            uint64_t g = s[k] == ' ' ? 0 : g_glyph[s[k] & 127];
            for (int i = 0; i < CELL * CELL; i++) {
                int px = left + k * CELL + i % CELL, py = y + i / CELL, on = (int)((g >> i) & 1);
                if (py >= GH) continue;
                if (C[py][px]) { covered++; continue; }
                if ((F[py][px] == m->col) != on) {
                    if (g_pseen || px < g_px - 12 || px > g_px + 24 || py < g_py - 12 || py > g_py + 24) return 0;
                    odd++;
                    continue;
                }
                lit += on;
            }
        }
        if (left >= CELL && hit_at(y, left - CELL, m->col) && !unknown_mark(y, left - CELL, m->col) && !glued_before(y, left, m->col)) return 0;
        if (hit_at(y, left + n * CELL, m->col) && !is_glued(s, n)) return 0;
    }
    /* nothing in the way: the normal reading of the frame stands */
    return (covered || odd) && odd <= 30 && lit >= 6;
}

static void keep_covered(void)
{
    for (int i = 0; i < g_nprev; i++) {
        const Match *p = &g_prev[i];
        if (!still_there(p)) continue;
        int w = g_ent[p->ent].w, h = ent_height(&g_ent[p->ent]);
        for (int k = 0; k < g_nmatch; k++) {
            const Match *m = &g_match[k];
            if (p->x < m->x + g_ent[m->ent].w && m->x < p->x + w && p->y < m->y + ent_height(&g_ent[m->ent]) && m->y < p->y + h)
                g_match[k--] = g_match[--g_nmatch];
        }
        if (g_nmatch < MAXMATCH) g_match[g_nmatch++] = *p;
    }
}

/*
 * A word may stand next to other text only if that text is a number ("1 BITTERBUG", "STR 15") or is itself
 * translated ("SWINGS KATANA"). Anything else means it is part of a sentence we do not have: drop it.
 */
#define MSGTOP 145
static void prune_matches(void)
{
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < g_nmatch; i++) {
            Match *m = &g_match[i];
            int named = !strncmp(g_ent[m->ent].en, "INCREASED ", 10);   /* always follows a character's name */
            int w = g_ent[m->ent].n * CELL, at = m->x + g_ent[m->ent].o1, lx = at - 2 * CELL, rx = at + w + CELL, ok = 1;
            if (!named && !glued_before(m->y, at, m->col) && lx >= 0 && hit_at(m->y, lx, m->col)) {
                if (word_at(m->y, lx, m->col)) {
                    ok = 0;
                    for (int k = 0; k < g_nmatch; k++)
                        if (g_match[k].y == m->y && g_match[k].x + g_ent[g_match[k].ent].o1 + g_ent[g_match[k].ent].n * CELL == at - CELL) ok = 1;
                } else m->left = 1;
            }
            if (ok && !is_glued(g_ent[m->ent].en, g_ent[m->ent].n) && word_at(m->y, rx, m->col)) {
                int nx = unknown_mark(m->y, rx, m->col) ? rx + CELL : rx;
                ok = 0;
                for (int k = 0; k < g_nmatch; k++)
                    if (g_match[k].y == m->y && g_match[k].x == nx) ok = 1;
            }
            if (unknown_mark(m->y, at - CELL, m->col)) m->left = 1;   /* keep the Chinese against its "?" */
            if (!ok) { *m = g_match[--g_nmatch]; i--; again = 1; }
        }
    }
    /* words that start in the same column but differ in width are a left-aligned list, and so is every word
     * of that column, including neighbours of equal width (SWIMMING above CLIMBING) */
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < g_nmatch; i++) {
            /* a line of the message window standing in the middle of the screen stays there: it may start in the
             * same column as the line under it (a monster's name above "BODY 2 DAMAGE") without being a list */
            const Entry *e = &g_ent[g_match[i].ent];
            if (g_match[i].y >= 145 && !e->n2 && abs(2 * g_match[i].x + e->n * CELL - GW) <= CELL) continue;
            if (e->o1 || e->o2) continue;                       /* centred by its own two lines */
            for (int k = 0; k < g_nmatch; k++)
                if (!g_match[i].left && g_match[i].x == g_match[k].x && g_match[i].y != g_match[k].y &&
                    abs(g_match[i].y - g_match[k].y) <= 14 &&
                    (g_match[k].left || g_ent[g_match[i].ent].w != g_ent[g_match[k].ent].w)) g_match[i].left = again = 1;
        }
    }
    /* the spell and item windows list from fixed columns; a list of one entry gives no hint by itself */
    for (int i = 0; i < g_nmatch; i++)
        if ((g_match[i].x == 157 || g_match[i].x == 177) && g_match[i].y >= 100) g_match[i].left = 1;
    /* a merchant's goods, told by the price column: what a thing is for and its name stand either side of it. When
     * the three rows on show say the same word, nothing else tells that this is a list */
    for (int k = 0; k < g_nmatch; k++) {
        if (g_match[k].x != 163 || g_match[k].y < MSGTOP || strcmp(g_ent[g_match[k].ent].en, "GP")) continue;
        for (int i = 0; i < g_nmatch; i++)
            if ((g_match[i].x == 115 || g_match[i].x == 197) && g_match[i].y >= MSGTOP) g_match[i].left = 1;
        break;
    }
    /* the class under each party member's name starts where the name does */
    for (int i = 0; i < g_nmatch; i++)
        if ((g_match[i].x == 9 || g_match[i].x == 261) && (g_match[i].y == 56 || g_match[i].y == 101 || g_match[i].y == 146))
            g_match[i].left = 1;
}

/*
 * A character may be named after a dictionary word ("WARRIOR"). Names must stay as typed, so they are told apart
 * by where they stand; the name of a party member stays English in white (combat messages) too.
 *
 * What is learned lasts the whole session, so only the party panels teach, where a class stands under every name. A
 * single wrong reading anywhere else left the word GIVE in English on its button until the game was restarted.
 */
static uint8_t g_isname[MAXENT];

static int teaches_name(const Match *m)
{
    if (!((m->x == 9 || m->x == 261) && (m->y == 50 || m->y == 95 || m->y == 140))) return 0;
    for (int i = 0; i < g_nmatch; i++)
        if (g_match[i].x == m->x && g_match[i].y == m->y + CELL) return 1;
    return 0;
}

/* a word on the gold face of a button is a command, whatever a character may be called */
static int on_button(const Match *m)
{
    int ground = 0, gold = 0;
    for (int y = m->y; y < m->y + CELL && y < GH; y++)
        for (int x = m->x; x < m->x + g_ent[m->ent].w && x < GW; x++) {
            if (C[y][x] || F[y][x] == m->col) continue;
            ground++;
            gold += (F[y][x] & 0xFFFFFF) == BUTTON_FACE;
        }
    return gold * 2 > ground;
}

static int in_name_place(const Match *m)
{
    /* party panels: the name above the class */
    if ((m->x == 9 || m->x == 261) && (m->y == 50 || m->y == 95 || m->y == 140)) return 1;
    /* nameplate under the portrait on the character sheet */
    if (m->y == 76 && m->x < 64 && !(m->col & 0xFFFFFF)) return 1;
    /* roster: sex and class follow the name ("M-NIN") */
    const Hit *h = g_hit[m->y];
    for (int i = 0; i + 1 < g_nhit[m->y]; i++)
        if (h[i].x >= m->x + g_ent[m->ent].n * CELL + CELL && h[i].col == m->col && (h[i].ch == 'M' || h[i].ch == 'F'))
            for (int k = i + 1; k < g_nhit[m->y] && h[k].x <= h[i].x + CELL; k++)
                if (h[k].x == h[i].x + CELL && h[k].ch == '-' && h[k].col == m->col) return 1;
    return 0;
}

/* runs after prune_matches, so the words next to a name are translated exactly as before */
static void drop_names(void)
{
    for (int i = 0; i < g_nmatch; i++)          /* learn first: the order of the matches means nothing */
        if (teaches_name(&g_match[i])) g_isname[g_match[i].ent] = 1;
    for (int i = 0; i < g_nmatch; i++) {
        Match *m = &g_match[i];
        /* the pointer may hide the roster's "M-NIN", so a known name in the roster column counts too */
        if (in_name_place(m) ||
            (g_isname[m->ent] && !on_button(m) && ((m->col & 0xFFFFFF) == 0xFFFFFF || (m->x == 150 && m->y >= 150)))) {
            *m = g_match[--g_nmatch]; i--;
        }
    }
}

/*
 * A menu can appear with the pointer already resting on a label, leaving no two whole neighbouring letters to find
 * it by ("MOVE" with the middle covered). Around the pointer, try every word from any one letter that can be read.
 */
static void under_pointer(void)
{
    if (!g_pseen) return;
    for (int y = g_py > CELL ? g_py - CELL + 1 : 0; y <= GH - CELL && y < g_py + 11; y++)
        for (int h = 0; h < g_nhit[y]; h++) {
            const Hit *a = &g_hit[y][h];
            if (a->x < g_px - 20 * CELL || a->x > g_px + 20 * CELL) continue;
            for (int i = 0; i < g_nent; i++) {
                const Entry *e = &g_ent[i];
                for (int k = 0; k < e->n; k++) {
                    int x0 = a->x - k * CELL;
                    if (e->en[k] != a->ch || x0 + e->n * CELL <= g_px || x0 >= g_px + 16) continue;
                    if (verify(e, x0 - e->o1, y, a->col)) add_match(i, x0 - e->o1, y, a->col);
                }
            }
        }
}

#include "clean.h"
#include "hand.h"
#include "covered.h"

static int recognise(void)
{
    int lo[GH], hi[GH];                        /* changed columns of each pixel row */
    if (!g_fresh) return 0;
    for (int y = 0; y < GH; y++) memcpy(F[y], Fraw[y], GW * 4);
    /* the pointer and the carried item are looked for on the screen as it is, then taken out of the picture */
    find_pointer();
    find_carried();
    hand_find();
    clean_apply();
    for (int y = 0; y < GH; y++) {
        lo[y] = GW; hi[y] = -1;
        if (!memcmp(F[y], Fprev[y], GW * 4)) continue;
        int a = 0, b = GW - 1;
        while (F[y][a] == Fprev[y][a]) a++;
        while (F[y][b] == Fprev[y][b]) b--;
        lo[y] = a; hi[y] = b;
        for (int x = 0; x < GW; x++) D[y][x] = x + 1 < GW && F[y][x] != F[y][x + 1];
    }
    memcpy(Fprev, F, sizeof F);
    for (int y = 0; y <= GH - CELL; y++) {
        int a = GW, b = -1;
        for (int k = 0; k < CELL; k++) {
            if (lo[y + k] < a) a = lo[y + k];
            if (hi[y + k] > b) b = hi[y + k];
        }
        if (b >= 0) scan_row(y, a - CELL + 1, b);
    }
    memcpy(g_prev, g_match, g_nmatch * sizeof *g_match);
    g_nprev = g_nmatch;
    g_nmatch = 0;
    for (int y = 0; y <= GH - CELL; y++)
        for (int h = 0; h < g_nhit[y]; h++) {
            const Hit *a = &g_hit[y][h];
            for (int r = g_by1[a->ch & 127]; r; r = g_ref[r].next) {
                int x0 = a->x - g_ref[r].k * CELL - g_ent[g_ref[r].ent].o1;
                if (verify(&g_ent[g_ref[r].ent], x0, y, a->col)) add_match(g_ref[r].ent, x0, y, a->col);
            }
            for (int j = h + 1; j < g_nhit[y] && g_hit[y][j].x <= a->x + CELL; j++) {
                if (g_hit[y][j].x != a->x + CELL || g_hit[y][j].col != a->col) continue;
                for (int r = g_by2[a->ch & 127][g_hit[y][j].ch & 127]; r; r = g_ref[r].next) {
                    int x0 = a->x - g_ref[r].k * CELL - g_ent[g_ref[r].ent].o1;
                    if (verify(&g_ent[g_ref[r].ent], x0, y, a->col)) add_match(g_ref[r].ent, x0, y, a->col);
                }
            }
        }
    under_pointer();
    keep_covered();
    prune_matches();
    drop_names();
    hand_words();
    covered_words();
    return 1;
}

/* ------------------------------------------------------------------ lines of the message window */
#define MAXLINE 8
#define MAXSEG 12
typedef struct { int16_t y, x0, x1; } Line;

/* anything of this colour in the cell: a comma or full stop, too small to be read as a glyph */
static int mark_at(int y, int x, uint32_t col)
{
    for (int i = 0; i < CELL * CELL; i++)
        if (F[y + i / CELL][x + i % CELL] == col) return 1;
    return 0;
}

/* a full stop or comma: a few pixels of the ink and no more */
static int dot_at(int y, int x, uint32_t col)
{
    int n = 0;
    for (int i = 0; i < CELL * CELL; i++) n += F[y + i / CELL][x + i % CELL] == col;
    return n > 0 && n <= 4;
}

/* text centred on the screen below the 3-D view, whatever its colours: "SUN-C SWINGS KATANA" */
static int find_lines(Line *out)
{
    int n = 0;
    for (int y = MSGTOP; y <= GH - CELL; y++)
        for (int i = 0; i < g_nhit[y];) {
            int x0 = g_hit[y][i].x, x = x0, letters = g_hit[y][i].ch >= 'A' && g_hit[y][i].ch <= 'Z';
            uint32_t ink = g_hit[y][i].col;
            for (int k = i + 1; k < g_nhit[y]; k++) {
                int dx = g_hit[y][k].x - x;
                if (dx < CELL) continue;
                if (dx != CELL && dx != 2 * CELL && !(dx == 3 * CELL && mark_at(y, x + CELL, g_hit[y][i].col))) break;
                x = g_hit[y][k].x; ink = g_hit[y][k].col;
                letters += g_hit[y][k].ch >= 'A' && g_hit[y][k].ch <= 'Z';
            }
            /* "LEAVES...": the dots are too small to be read but are part of the line, and of where its middle is */
            for (int k = 0; k < 3 && x + 2 * CELL <= 280 && dot_at(y, x + CELL, ink); k++) x += CELL;
            if (letters >= 2 && x0 >= 40 && x + CELL <= 280 && abs(x0 + x + CELL - GW) <= 12 && n < MAXLINE) {
                out[n].y = (int16_t)y; out[n].x0 = (int16_t)x0; out[n].x1 = (int16_t)(x + CELL);
                n++;
            }
            while (i < g_nhit[y] && g_hit[y][i].x <= x) i++;
        }
    return n;
}

/* ------------------------------------------------------------------ Chinese glyph bitmaps (GDI) */
static void render_text(const wchar_t *zh, int len, int px, uint8_t **pcov, uint8_t **pedge, int *bw, int *bh, int *right)
{
    int radius = px >= 28 ? 2 : 1;
    HDC dc = CreateCompatibleDC(NULL);
    HFONT font = CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, g_fontface);
    HGDIOBJ oldf = SelectObject(dc, font);
    SIZE sz;
    GetTextExtentExPointW(dc, zh, len, 0, NULL, right, &sz);
    for (int i = 0; right && i < len; i++) right[i] += radius;
    int w = sz.cx + 2 * radius, h = sz.cy + 2 * radius;
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB } };
    uint32_t *bits = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    HGDIOBJ oldb = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)w * h * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    TextOutW(dc, radius, radius, zh, len);
    GdiFlush();
    uint8_t *cov = calloc((size_t)w * h, 1), *edge = calloc((size_t)w * h, 1);
    for (int i = 0; i < w * h; i++) cov[i] = (uint8_t)(bits[i] >> 8);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int m = 0;
            for (int dy = -radius; dy <= radius; dy++)
                for (int dx = -radius; dx <= radius; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx >= 0 && yy >= 0 && xx < w && yy < h && cov[yy * w + xx] > m) m = cov[yy * w + xx];
                }
            edge[y * w + x] = (uint8_t)m;
        }
    *pcov = cov; *pedge = edge; *bw = w; *bh = h;
    SelectObject(dc, oldb); SelectObject(dc, oldf);
    DeleteObject(bmp); DeleteObject(font); DeleteDC(dc);
}

static void render_entry(Entry *e, int px)
{
    render_text(e->zh, (int)wcslen(e->zh), px, &e->cov, &e->edge, &e->bw, &e->bh, NULL);
}

static uint32_t blend(uint32_t bg, uint32_t fg, int a)
{
    uint32_t r = (((fg >> 16) & 255) * a + ((bg >> 16) & 255) * (255 - a)) / 255;
    uint32_t g = (((fg >> 8) & 255) * a + ((bg >> 8) & 255) * (255 - a)) / 255;
    uint32_t b = ((fg & 255) * a + (bg & 255) * (255 - a)) / 255;
    return r << 16 | g << 8 | b;
}

#include "audio.h"
#include "pace.h"
#include "mail.h"
#include "retain.h"
#include "message.h"

static int g_W, g_H;
#include "story.h"
#include "panel.h"

/* ------------------------------------------------------------------ frame capture (for adding translations) */
#define MAXCAPTURE 600
static uint32_t g_saved[GH][GW + 8];
static DWORD g_changed_at, g_saved_at;
static int g_pending, g_capno = -1;

/* Save the game's own 320x200 picture (never the desktop) as zhtw\captures\NNNN.bmp */
static void save_capture(void)
{
    int diff = 0;
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++)
            diff += Fraw[y][x] != g_saved[y][x] && !C[y][x] && !g_arrow[y][x];
    if (diff < 200) return;                     /* only the pointer or a tiny detail moved */
    wchar_t path[MAX_PATH];
    if (g_capno < 0) {
        _snwprintf(path, MAX_PATH, L"%ls\\captures", g_dir);
        CreateDirectoryW(path, NULL);
        for (g_capno = 0; g_capno < MAXCAPTURE; g_capno++) {
            _snwprintf(path, MAX_PATH, L"%ls\\captures\\%04d.bmp", g_dir, g_capno);
            if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) break;
        }
    }
    if (g_capno >= MAXCAPTURE) return;
    _snwprintf(path, MAX_PATH, L"%ls\\captures\\%04d.bmp", g_dir, g_capno);
    FILE *f = _wfopen(path, L"wb");
    if (!f) return;
    BITMAPFILEHEADER fh = { 0x4D42, 54 + GW * GH * 4, 0, 0, 54 };
    BITMAPINFOHEADER ih = { sizeof ih, GW, -GH, 1, 32, BI_RGB };
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    for (int y = 0; y < GH; y++) fwrite(Fraw[y], 4, GW, f);
    fclose(f);
    memcpy(g_saved, Fraw, sizeof g_saved);
    g_saved_at = GetTickCount();
    g_capno++;
}

/* While capturing, remember the last frames in which something moved in the script area, and write them to
 * zhtw\\anim when a paragraph gets translated: they show what led up to it, should English still flash. */
#define RING 30
#define MAXANIM 600
static uint32_t g_ring[RING][GH][GW];
static DWORD g_ringtick[RING];
static int g_ringpos, g_ringn;

static void record_frame(void)
{
    if (!g_capture) return;
    for (int y = 0; y < GH; y++) memcpy(g_ring[g_ringpos][y], Fraw[y], GW * 4);
    g_ringtick[g_ringpos] = GetTickCount();
    g_ringpos = (g_ringpos + 1) % RING;
    if (g_ringn < RING) g_ringn++;
}

static void record_dump(void)
{
    static int count;
    if (!g_capture || !g_ringn || count >= MAXANIM) return;
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%ls\\anim", g_dir);
    CreateDirectoryW(path, NULL);
    for (int i = (g_ringpos + RING - g_ringn) % RING; g_ringn && count < MAXANIM; i = (i + 1) % RING, g_ringn--) {
        _snwprintf(path, MAX_PATH, L"%ls\\anim\\%04d.bmp", g_dir, count);
        FILE *f = _wfopen(path, L"wb");
        if (!f) return;
        BITMAPFILEHEADER fh = { 0x4D42, 54 + GW * GH * 4, 0, 0, 54 };
        BITMAPINFOHEADER ih = { sizeof ih, GW, -GH, 1, 32, BI_RGB };
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&ih, sizeof ih, 1, f);
        fwrite(g_ring[i], sizeof g_ring[i], 1, f);
        fclose(f);
        logf_("anim %04d at %lu", count++, g_ringtick[i]);
    }
}

/* called from the event loop: save once a picture has stayed still, or every few seconds if it never does */
static void capture_tick(void)
{
    if (!g_capture || !g_pending) return;
    DWORD now = GetTickCount();
    if (now - g_changed_at < 700 && now - g_saved_at < 5000) return;
    g_pending = 0;
    save_capture();
}

/* ------------------------------------------------------------------ presentation */
static SDL_Surface *g_real, *g_fake, *g_stage;
static int g_W, g_H;                            /* the picture: always 4:3 (or 8:5) */
static int g_winW, g_winH;                      /* its size when DOSBox runs in a window */
static int g_ox, g_oy;                          /* full screen: where the picture sits, black bars around it */
#define SDL_FULLSCREEN 0x80000000u
static int g_xmap[8192];
/* a position in the window, as a position in the picture (the black bars count as its edge) */
static int in_picture_x(int x) { x -= g_ox; return x < 0 ? 0 : x >= g_W ? g_W - 1 : x; }
static int in_picture_y(int y) { y -= g_oy; return y < 0 ? 0 : y >= g_H ? g_H - 1 : y; }
static char g_lastlog[1024] = "-";

/* the colour behind a label, when one colour clearly dominates its box (button face, highlight bar, black) */
static int flat_background(const Match *m, int w, int h, uint32_t *out)
{
    uint32_t col[6];
    int cnt[6], nc = 0, total = 0;
    for (int y = m->y; y < m->y + h && y < GH; y++)
        for (int x = m->x; x < m->x + w; x++) {
            uint32_t c = F[y][x];
            if (c == m->col || C[y][x] || g_front[y][x]) continue;
            total++;
            int k = 0;
            while (k < nc && col[k] != c) k++;
            if (k == nc) { if (nc == 6) continue; col[nc] = c; cnt[nc++] = 0; }
            cnt[k]++;
        }
    for (int k = 0; k < nc; k++)
        if (cnt[k] * 10 >= total * 6) { *out = col[k]; return 1; }
    return 0;
}

/* is colour bg to be seen at all around the letter in this cell? */
static int shade_in(const Match *m, int x0, int y0, uint32_t bg)
{
    int n = 0, total = 0;
    for (int y = y0; y < y0 + CELL && y < GH; y++)
        for (int x = x0; x < x0 + CELL; x++) {
            if (F[y][x] == m->col || C[y][x] || g_front[y][x]) continue;
            total++;
            n += F[y][x] == bg;
        }
    return !total || n * 4 >= total;
}

static void erase_box(uint32_t E[GH][GW + 8], const Match *m, int w, int h)
{
    uint32_t bg = 0;
    int flat = flat_background(m, w, h, &bg);
    for (int y = m->y; y < m->y + h && y < GH; y++)
        for (int x = m->x; x < m->x + w; x++) {
            if (C[y][x] || F[y][x] != m->col) continue;
            /* the colour most of the word stands on, unless this letter is on other ground altogether: a long
             * word can run from black onto a lit stretch of wall and would be left standing there in black */
            if (flat && shade_in(m, x - (x - m->x) % CELL, y - (y - m->y) % CELL, bg)) { E[y][x] = bg; continue; }
            for (int d = 1; d <= CELL; d++) {
                /* from E: a letter of the word underneath, already wiped, must not be copied back */
                if (y - d >= 0 && F[y - d][x] != m->col && !C[y - d][x] && !g_front[y - d][x]) { E[y][x] = E[y - d][x]; break; }
                if (y + d < GH && F[y + d][x] != m->col && !C[y + d][x] && !g_front[y + d][x]) { E[y][x] = E[y + d][x]; break; }
            }
        }
}

static void erase_english(uint32_t E[GH][GW + 8])
{
    for (int i = 0; i < g_nmatch; i++)
        erase_box(E, &g_match[i], g_ent[g_match[i].ent].w, ent_height(&g_ent[g_match[i].ent]));
    for (int l = 0; l < g_nsent; l++)                      /* every letter of a rewritten line */
        for (int k = 0; k < g_ntext; k++) {
            const Text *t = &g_text[k];
            for (int c = 0; t->at.y == g_sent[l].at.y && c < t->n; c++) {
                Match m = { 0, t->at.x0 + c * CELL, t->at.y, t->col[c], 0 };
                if (t->ch[c] != ' ') erase_box(E, &m, CELL, CELL);
            }
        }
}

static int digit_at(int y, int x)
{
    for (int i = 0; i < g_nhit[y]; i++)
        if (g_hit[y][i].x == x) return g_hit[y][i].ch >= '0' && g_hit[y][i].ch <= '9';
    return 0;
}

/* the columns a label takes, in game pixels: the English box, or the Chinese where that is narrower ("WEAPON (S)") */
static void label_span(const Match *m, int *x0, int *x1)
{
    const Entry *e = &g_ent[m->ent];
    int zw = (int)wcslen(e->zh) * g_textsize;
    *x0 = m->x; *x1 = m->x + e->w;
    if (zw >= e->w) return;
    if (!m->left) *x0 += (e->w - zw) / 2;
    *x1 = *x0 + zw;
}

static int word_px(void)
{
    int px = g_textsize * g_H / 240;            /* textsize is in game pixels of the 4:3 picture */
    return g_aspect43 ? px : g_textsize * g_H / GH;
}

/* a rendered entry, its letters in colour col with a dark edge */
static void blit_word(uint8_t *dst, int pitch, const Entry *e, int x0, int y0, uint32_t col)
{
    for (int y = 0; y < e->bh; y++) {
        int ty = y0 + y;
        if (ty < 0 || ty >= g_H) continue;
        uint32_t *row = (uint32_t *)(dst + ty * pitch);
        for (int x = 0; x < e->bw; x++) {
            int tx = x0 + x;
            if (tx < 0 || tx >= g_W) continue;
            int ea = e->edge[y * e->bw + x], ca = e->cov[y * e->bw + x];
            if (!ea) continue;
            uint32_t v = blend(row[tx], 0x3C2800, ea * 230 / 255);
            row[tx] = blend(v, col, ca);
        }
    }
}

/* the name in the player's hand: in front of everything, so drawn after it, and never retain_note()d */
static void hand_draw(uint8_t *dst, int pitch)
{
    if (g_hand < 0) return;
    Entry *e = &g_ent[g_hand];
    int px = word_px();
    if (e->bh == 0 || e->px != px) { free(e->cov); free(e->edge); render_entry(e, px); e->px = px; }
    int cy = (g_handy * 2 + ent_height(e) - 1) * g_H / (2 * GH);
    blit_word(dst, pitch, e, (g_cx + CARRY_NAME) * g_W / GW - 1, cy - e->bh / 2, g_handcol);
}

static void draw_chinese(uint8_t *dst, int pitch)
{
    int px = word_px();
    int sizes[MAXMATCH], wide[MAXMATCH];        /* one word may be on screen twice, at two sizes */
    for (int i = 0; i < g_nmatch; i++) {
        const Match *m = &g_match[i];
        Entry *e = &g_ent[m->ent];
        int size = px;
        for (int k = 0; k < g_nmatch; k++) {   /* labels packed closer than the text is tall: shrink */
            const Match *o = &g_match[k];
            int a0, a1, b0, b1;
            label_span(m, &a0, &a1); label_span(o, &b0, &b1);
            if (k != i && !e->n2 && !g_ent[o->ent].n2 && abs(o->y - m->y) < (m->y >= MSGTOP && o->y >= MSGTOP ? 7 : 9) && b0 < a1 && a0 < b1) size = px * 7 / 8;
        }
        if (e->bh == 0 || e->px != size) { free(e->cov); free(e->edge); render_entry(e, size); e->px = size; }
        sizes[i] = size;
        wide[i] = e->bw;
    }
    draw_sentences(dst, pitch, px);
    for (int i = 0; i < g_nmatch; i++) {
        const Match *m = &g_match[i];
        Entry *e = &g_ent[m->ent];
        if (in_sentence(m)) continue;
        if (e->px != sizes[i]) { free(e->cov); free(e->edge); render_entry(e, sizes[i]); e->px = sizes[i]; }
        int cx = (m->x * 2 + e->w - 1) * g_W / (2 * GW);
        int cy = (m->y * 2 + ent_height(e) - 1) * g_H / (2 * GH);
        int x0 = m->left ? m->x * g_W / GW - 1 : cx - e->bw / 2, y0 = cy - e->bh / 2;
        for (int k = 0; k < g_nmatch; k++)  /* a rank title is a value like the figures under it: same right edge */
            if (g_match[k].y == m->y && g_match[k].x < m->x && !strcmp(g_ent[g_match[k].ent].en, "RNK"))
                x0 = (m->x + e->w) * g_W / GW - e->bw;
        if (e->bw > e->w * g_W / GW) {      /* "15GP": the Chinese is wider and would sit on the figures */
            int before = m->x >= CELL && digit_at(m->y, m->x - CELL), after = digit_at(m->y, m->x + e->n * CELL);
            if (before && !after) x0 = m->x * g_W / GW;
            if (after && !before) x0 = (m->x + e->w) * g_W / GW - e->bw;
        }
        g_noting = e->zh;
        if (!at_carried_name(m->x, m->y))
            retain_note(m->x, m->y, m->x + e->w, m->y + ent_height(e), x0, y0, x0 + e->bw, y0 + e->bh);
        g_noting = NULL;
        blit_word(dst, pitch, e, x0, y0, m->col);
    }
}

static void log_matches(void)
{
    char s[1024];
    int n = 0;
    if (!g_debug) return;
    s[0] = 0;
    for (int i = 0; i < g_nmatch && n < 900; i++)
        n += snprintf(s + n, sizeof s - n, " [%s @%d,%d]", g_ent[g_match[i].ent].en, g_match[i].x, g_match[i].y);
    if (strcmp(s, g_lastlog)) {
        strcpy(g_lastlog, s);
        logf_("%lu screen:%s", GetTickCount(), s[0] ? s : " (no translated text)");
    }
}

/* what stands in front of a covered word goes back over its Chinese (but not over the panels) */
static void front_draw(uint8_t *dst, int pitch)
{
    for (int y = 0; y < g_H; y++) {
        int sy = y * GH / g_H;
        uint32_t *d = (uint32_t *)(dst + y * pitch);
        for (int x = 0; x < g_W; x++)
            if (g_front[sy][g_xmap[x]]) d[x] = F[sy][g_xmap[x]];
    }
}

/* the item taken out of the picture goes back over the Chinese, but for the English of its name */
static void item_draw(uint8_t *dst, int pitch)
{
    if (!g_cleaned) return;
    for (int y = 0; y < g_H; y++) {
        int sy = y * GH / g_H;
        uint32_t *d = (uint32_t *)(dst + y * pitch);
        for (int x = 0; x < g_W; x++)
            if (g_moving[sy][g_xmap[x]] && !hand_letter_at(g_xmap[x], sy)) d[x] = Fraw[sy][g_xmap[x]];
    }
}

/* enlarge the game picture into dst (g_W x g_H, 32 bit) and put the Chinese on top */
static void compose(uint8_t *dst, int pitch, const uint8_t *src, int spitch, int fw, int fh, int game)
{
    uint32_t (*E)[GW + 8] = g_E;
    if (game) {
        memcpy(E, F, sizeof F);
        plan_messages();
        hand_erase(E);                          /* first: other words copy ground from beside their letters */
        erase_english(E);
        story_erase(E);
        src = (const uint8_t *)E; spitch = (GW + 8) * 4;
    }
    int lastsy = -1;
    for (int x = 0; x < g_W; x++) g_xmap[x] = x * fw / g_W;
    for (int y = 0; y < g_H; y++) {
        int sy = y * fh / g_H;
        uint32_t *d = (uint32_t *)(dst + y * pitch);
        if (sy == lastsy) { memcpy(d, dst + (y - 1) * pitch, (size_t)g_W * 4); continue; }
        const uint32_t *s = (const uint32_t *)(src + sy * spitch);
        for (int x = 0; x < g_W; x++) d[x] = s[g_xmap[x]];
        lastsy = sy;
    }
    if (game) {
        draw_chinese(dst, pitch);
        story_draw(dst, pitch);
        front_draw(dst, pitch);
        retain_apply(dst, pitch);
        item_draw(dst, pitch);
        hand_draw(dst, pitch);
        panels_draw(dst, pitch);
        /* keep the mouse pointer on top of the new text */
        for (int y = 0; y < g_H; y++) {
            int sy = y * GH / g_H;
            uint32_t *d = (uint32_t *)(dst + y * pitch);
            for (int x = 0; x < g_W; x++)
                if (C[sy][g_xmap[x]] || g_arrow[sy][g_xmap[x]]) d[x] = Fraw[sy][g_xmap[x]];
        }
    }
}

/*
 * A flight recorder for pictures that go wrong for a moment, too short to be described: with record=1 the last
 * distinct pictures are kept in memory and F8 writes them to zhtw\\flash\\N. offline.exe --seq plays them back.
 */
#define BOXLEN 300
static uint32_t (*g_box)[GH][GW];
static uint8_t (*g_boxclean)[CLEAN_SIZE];       /* and the game's clean picture that came with each */
static uint8_t g_boxhas[BOXLEN];
static int g_boxpos, g_boxn;

static void box_add(void)
{
    if (!g_record) return;
    if (!g_box && !(g_box = malloc((size_t)BOXLEN * sizeof *g_box))) return;
    if (!g_boxclean) g_boxclean = malloc((size_t)BOXLEN * sizeof *g_boxclean);
    for (int y = 0; y < GH; y++) memcpy(g_box[g_boxpos][y], Fraw[y], GW * 4);  /* Fraw has spare columns */
    g_boxhas[g_boxpos] = g_boxclean && g_has_clean;
    if (g_boxhas[g_boxpos]) memcpy(g_boxclean[g_boxpos], g_clean, CLEAN_SIZE);
    g_boxpos = (g_boxpos + 1) % BOXLEN;
    if (g_boxn < BOXLEN) g_boxn++;
}

/* the number of the folder written, -1 if nothing was */
static int box_dump(void)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    int no = 0;
    if (!g_box || !g_boxn) return -1;
    _snwprintf(path, MAX_PATH, L"%ls\\flash", g_dir);
    CreateDirectoryW(path, NULL);
    for (;; no++) {
        _snwprintf(dir, MAX_PATH, L"%ls\\flash\\%d", g_dir, no);
        if (CreateDirectoryW(dir, NULL)) break;
        if (GetLastError() != ERROR_ALREADY_EXISTS || no >= 99) return -1;
    }
    for (int k = 0; k < g_boxn; k++) {
        _snwprintf(path, MAX_PATH, L"%ls\\%04d.bmp", dir, k);
        FILE *f = _wfopen(path, L"wb");
        if (!f) return -1;
        BITMAPFILEHEADER fh = { 0x4D42, 54 + GW * GH * 4, 0, 0, 54 };
        BITMAPINFOHEADER ih = { sizeof ih, GW, -GH, 1, 32, BI_RGB };
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&ih, sizeof ih, 1, f);
        int slot = (g_boxpos - g_boxn + k + BOXLEN) % BOXLEN;
        fwrite(g_box[slot], sizeof *g_box, 1, f);
        fclose(f);
        if (!g_boxhas[slot]) continue;
        _snwprintf(path, MAX_PATH, L"%ls\\%04d.idx", dir, k);
        if (!(f = _wfopen(path, L"wb"))) return -1;
        fwrite(g_boxclean[slot], CLEAN_SIZE, 1, f);
        fclose(f);
    }
    logf_("flash %d: %d pictures written", no, g_boxn);
    return no;
}

/* take the 320x200 frame, recognise the text on it */
static void read_frame(const uint8_t *src, int spitch)
{
    static uint8_t was[CLEAN_SIZE];
    static int had;
    uint32_t changed = 0;
    for (int y = 0; y < GH; y++) {
        const uint32_t *r = (const uint32_t *)(src + y * spitch);
        for (int x = 0; x < GW; x++) {
            uint32_t c = r[x] & 0xFFFFFF;
            changed |= c ^ Fraw[y][x];
            Fraw[y][x] = c;
        }
    }
    g_fresh = changed || had != g_has_clean || (g_has_clean && memcmp(was, g_clean, CLEAN_SIZE));
    had = g_has_clean;
    if (g_has_clean) memcpy(was, g_clean, CLEAN_SIZE);
    if (recognise()) {
        box_add();
        story_animate();
        story_recognise();
        g_pending = 1; g_changed_at = GetTickCount();
    }
    log_matches();
}

#include "worker.h"

static void resolve(void)
{
    if (r_SetVideoMode) return;
    HMODULE h = LoadLibraryW(L"SDL_orig.dll");
#define R(v, n) v = (void *)GetProcAddress(h, n)
    R(r_SetVideoMode, "SDL_SetVideoMode"); R(r_CreateRGBSurface, "SDL_CreateRGBSurface");
    R(r_FreeSurface, "SDL_FreeSurface"); R(r_UpperBlit, "SDL_UpperBlit"); R(r_Flip, "SDL_Flip");
    R(r_UpdateRects, "SDL_UpdateRects"); R(r_PollEvent, "SDL_PollEvent");
    R(r_OpenAudio, "SDL_OpenAudio"); R(r_AudioDriverName, "SDL_AudioDriverName");
    R(r_Delay, "SDL_Delay");
    R(r_Quit, "SDL_Quit"); R(r_QuitSubSystem, "SDL_QuitSubSystem");
    R(r_LockSurface, "SDL_LockSurface"); R(r_UnlockSurface, "SDL_UnlockSurface"); R(r_putenv, "SDL_putenv");
#undef R
}

static void init_once(void)
{
    static int done;
    if (done) return;
    done = 1;
    resolve();
    SetProcessDPIAware();                       /* otherwise Windows stretches (and blurs) the window */
    GetModuleFileNameW(g_self, g_dir, MAX_PATH);
    wchar_t *slash = wcsrchr(g_dir, L'\\');
    if (slash) wcscpy(slash + 1, L"zhtw");
    wchar_t lp[MAX_PATH];
    _snwprintf(lp, MAX_PATH, L"%ls\\log.txt", g_dir);
    DeleteFileW(lp);
    load_data();
    g_story_size = g_story_cfg;
    story_load();
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int k = g_scale;
    if (k <= 0) {
        int th = g_aspect43 ? 240 : 200;
        k = (wa.right - wa.left) / GW;
        int kh = (wa.bottom - wa.top - GetSystemMetrics(SM_CYCAPTION) - 8) / th;
        if (kh < k) k = kh;
    }
    if (k < 2) k = 2;
    if (k > 8) k = 8;
    g_W = GW * k;
    g_H = (g_aspect43 ? 240 : 200) * k;
    g_winW = g_W; g_winH = g_H;
    if (!getenv("SDL_VIDEO_WINDOW_POS")) r_putenv("SDL_VIDEO_CENTERED=1");
    logf_("window %dx%d", g_W, g_H);
}

__declspec(dllexport) SDL_Surface *SDL_SetVideoMode(int w, int h, int bpp, uint32_t flags)
{
    init_once();
    g_main_thread = GetCurrentThreadId();
    if (getenv("WIZ7_PLAIN")) return r_SetVideoMode(w, h, bpp, flags);   /* for comparisons: no overlay at all */
    if (bpp == 0) bpp = 32;
    worker_start();
    work_hold();                                /* the overlay thread must not be drawing while surfaces change */
    g_have = 0;
    mail_open()->frame = 0;
    mail_close();
    if (flags & SDL_FULLSCREEN) {               /* the whole screen; the picture keeps its shape, bars fill the rest */
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), th = g_aspect43 ? 240 : 200;
        g_real = r_SetVideoMode(sw, sh, 32, SDL_FULLSCREEN);
        if (g_real) {
            sw = g_real->w; sh = g_real->h;
            g_H = sh; g_W = g_H * GW / th;
            if (g_W > sw) { g_W = sw; g_H = g_W * th / GW; }
            g_ox = (sw - g_W) / 2; g_oy = (sh - g_H) / 2;
        }
    } else {
        g_W = g_winW; g_H = g_winH; g_ox = g_oy = 0;
        g_real = r_SetVideoMode(g_W, g_H, 32, 0);   /* windowed software surface */
    }
    if (!g_real) { work_release(); return NULL; }
    if (g_ox || g_oy) for (int y = 0; y < g_real->h; y++) memset((uint8_t *)g_real->pixels + (size_t)y * g_real->pitch, 0, (size_t)g_real->w * 4);
    if (g_fake) r_FreeSurface(g_fake);
    if (g_stage) r_FreeSurface(g_stage);
    uint32_t rm = 0, gm = 0, bm = 0;
    if (bpp == 32 || bpp == 24) { rm = 0xFF0000; gm = 0xFF00; bm = 0xFF; }
    else if (bpp == 16) { rm = 0xF800; gm = 0x07E0; bm = 0x001F; }
    else if (bpp == 15) { rm = 0x7C00; gm = 0x03E0; bm = 0x001F; }
    g_fake = r_CreateRGBSurface(0, w, h, bpp, rm, gm, bm, 0);
    g_stage = r_CreateRGBSurface(0, w, h, 32, 0xFF0000, 0xFF00, 0xFF, 0);
    memset(Fprev, 0xFF, sizeof Fprev);          /* 0xFFFFFFFF never equals a masked pixel: full rescan */
    memset(Fraw, 0xFF, sizeof Fraw);
    memset(g_nhit, 0, sizeof g_nhit);
    g_nmatch = 0;
    logf_("video mode %dx%d %dbpp flags %08x; picture %dx%d at %d,%d on %dx%d", w, h, bpp, (unsigned)flags, g_W, g_H, g_ox, g_oy,
          g_real->w, g_real->h);
    work_release();
    return g_fake;
}

/* the window is about to go away: the overlay thread lets go of it first */
static void forget_window(void)
{
    work_hold();
    g_real = NULL;
    g_have = 0;
    work_release();
}

__declspec(dllexport) int SDL_OpenAudio(AudioSpec *want, AudioSpec *got)
{
    resolve();
    return open_audio(want, got);
}

__declspec(dllexport) void SDL_Delay(uint32_t ms)
{
    resolve();
    pace_sleep(ms);
}

__declspec(dllexport) void SDL_Quit(void)
{
    resolve();
    forget_window();
    r_Quit();
}

__declspec(dllexport) void SDL_QuitSubSystem(uint32_t what)
{
    resolve();
    if (what & 0x20) forget_window();           /* SDL_INIT_VIDEO */
    r_QuitSubSystem(what);
}

__declspec(dllexport) int SDL_Flip(SDL_Surface *s)
{
    resolve();
    if (s && s == g_fake) { present(); return 0; }
    return r_Flip(s);
}

__declspec(dllexport) void SDL_UpdateRects(SDL_Surface *s, int n, SDL_Rect *rects)
{
    resolve();
    if (s && s == g_fake) { present(); return; }
    r_UpdateRects(s, n, rects);
}

__declspec(dllexport) int SDL_PollEvent(void *ev)
{
    resolve();
    int r = r_PollEvent(ev);
    if (r && ev && g_fake && g_W) {
        uint8_t type = *(uint8_t *)ev;
        if (type == 4) {                         /* mouse motion: window pixels -> game pixels */
            SDL_Motion *m = ev;
            static int ax, ay;
            map_drag(m->xrel, m->yrel, m->state & 1);      /* the game still gets it, so its pointer follows */
            m->x = (uint16_t)(in_picture_x(m->x) * g_fake->w / g_W);
            m->y = (uint16_t)(in_picture_y(m->y) * g_fake->h / g_H);
            ax += m->xrel * g_fake->w; ay += m->yrel * g_fake->h;
            m->xrel = (int16_t)(ax / g_W); m->yrel = (int16_t)(ay / g_H);
            ax -= m->xrel * g_W; ay -= m->yrel * g_H;
        } else if (type == 2 || type == 3) {      /* F7 and ` are ours; with Ctrl or Alt they stay DOSBox's */
            SDL_Key *k = ev;
            if ((k->keysym.sym == SDLK_F7 || k->keysym.sym == SDLK_BACKQUOTE) && !(k->keysym.mod & (KMOD_CTRL | KMOD_ALT))) {
                if (type == 2) { mail_open()->f7++; mail_close(); }
                *(uint8_t *)ev = 0;
            } else if (k->keysym.sym == SDLK_F8 && g_record && !(k->keysym.mod & (KMOD_CTRL | KMOD_ALT))) {
                if (type == 2) { mail_open()->f8 = 1; mail_close(); }
                *(uint8_t *)ev = 0;
            }
        } else if (type == 5 || type == 6) {
            SDL_Button *b = ev;
            if (b->button == 4 || b->button == 5) {     /* the wheel turns the log */
                if (type == 5) { mail_open()->wheel += b->button == 4 ? 3 : -3; mail_close(); }
                *(uint8_t *)ev = 0;                  /* the game has no use for it */
                return r;
            }
            if (map_button(type == 5, b->button, in_picture_x(b->x), in_picture_y(b->y))) {     /* dragging the map */
                *(uint8_t *)ev = 0;
                return r;
            }
            b->x = (uint16_t)(in_picture_x(b->x) * g_fake->w / g_W);
            b->y = (uint16_t)(in_picture_y(b->y) * g_fake->h / g_H);
        }
    }
    return r;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) { g_self = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}
