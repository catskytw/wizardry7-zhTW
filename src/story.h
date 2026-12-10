/*
 * Story text: the game's proportional script font VBFONT2 (14 rows, advance = width - 1), drawn in yellow,
 * centred, one line every 12 pixel rows. Lines are decoded from the pixels, joined, looked up among the
 * translated paragraphs (zhtw\story.idx: place in the game's messages<TAB>Chinese, see msgdb.h) and redrawn
 * as wrapped Chinese.
 * Included by sdl_proxy.c (uses F, C, GW, GH, g_W, g_H).
 */
#define SROWS 14
#define SMID 0x0FFE                             /* rows 1..11 belong to one line only */
#define MAXSLINE 10
#define MAXPARA 16000

static uint16_t s_col[128][12];                 /* glyph columns, bit r = row r */
static int s_adv[128], s_w[128], s_bits[128];
static char s_canon[128];                       /* glyphs with identical pixels share one letter */
static int g_story_size = 11;

typedef struct { char *key; int len; wchar_t *zh; } Para;
static Para *s_para;
static int s_npara;

typedef struct { int y, x0, x1; char text[96]; } SLine;
typedef struct { int x0, y0, x1, y1; wchar_t zh[600]; } SBlock;
static SBlock s_block[3];
static int s_nblock;
static uint32_t s_ink;                          /* colour of the story text on the current frame */
static uint8_t s_bin[GH][GW];                   /* pixels of that colour */

static int story_key(const char *in, char *out, int max)
{
    int n = 0;
    for (; *in && n < max - 1; in++) {
        unsigned char c = (unsigned char)*in;
        if (c >= 'A' && c <= 'Z') c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = s_canon[c];
    }
    out[n] = 0;
    return n;
}

#include "msgdb.h"

static void story_load(void)
{
    long len = 0;
    uint8_t *f = read_file(g_gamedir, L"VBFONT2.VGA", &len);
    if (!f || len < 0x110 + 128 * 28 || f[1] != SROWS) { logf_("cannot read VBFONT2.VGA"); free(f); return; }
    for (int c = 33; c < 127; c++) {
        int idx = f[16 + 2 * c], w = f[16 + 2 * c + 1];
        if (idx > 127 || w < 2 || w > 12) continue;
        const uint8_t *g = f + 0x110 + idx * 28;
        int bits = 0;
        for (int r = 0; r < SROWS; r++) {
            int row = g[2 * r] << 8 | g[2 * r + 1];
            for (int x = 0; x < w; x++)
                if (row & (0x8000 >> x)) { s_col[c][x] |= (uint16_t)(1 << r); bits++; }
        }
        s_w[c] = w; s_adv[c] = w - 1; s_bits[c] = bits;
    }
    free(f);
    for (int c = 0; c < 128; c++) {
        int low = c >= 'A' && c <= 'Z' ? c + 32 : c;
        s_canon[c] = (char)low;
        for (int d = '0'; d < c; d++)
            if (s_bits[c] && s_adv[c] == s_adv[d] && !memcmp(s_col[c], s_col[d], sizeof s_col[c])) {
                s_canon[low] = s_canon[d];
                break;
            }
    }

    uint8_t *d = read_file(g_dir, L"story.idx", &len);
    if (!d) { logf_("no story.idx"); return; }
    if (!msg_load()) { logf_("cannot read MSG.DBS from the game folder"); free(d); return; }
    s_para = calloc(MAXPARA, sizeof *s_para);
    char *p = (char *)d;
    int unknown = 0;
    while (*p && s_npara < MAXPARA) {
        char *eol = p + strcspn(p, "\r\n");
        char *next = eol + strspn(eol, "\r\n");
        *eol = 0;
        char *tab = strchr(p, '\t');
        if (tab && *p != '#') {
            *tab = 0;
            static char en[1800], key[1800];
            int n = msg_piece(p, en, sizeof en) ? story_key(en, key, sizeof key) : 0;
            unknown += !n;
            int wn = MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, NULL, 0);
            if (n >= 3 && wn > 1) {
                Para *q = &s_para[s_npara++];
                q->key = _strdup(key); q->len = n;
                q->zh = malloc(wn * sizeof(wchar_t));
                MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, q->zh, wn);
            }
        }
        p = next;
    }
    free(d);
    msg_free();
    logf_("loaded %d story paragraphs", s_npara);
    if (unknown) logf_("%d story pieces are not in this copy of the game", unknown);
}

/* ---- reading one line of script text whose glyph box starts at row y */
static int story_line(int y, SLine *out)
{
    static uint16_t col[GW + 16];
    static int best[GW + 16], pick[GW + 16];
    int ink = 0;
    for (int x = 0; x < GW + 16; x++) {
        uint16_t m = 0;
        if (x < GW)
            for (int r = 0; r < SROWS && y + r < GH; r++) m |= (uint16_t)(s_bin[y + r][x] << r);
        col[x] = m;
        ink += __builtin_popcount(m & 0x03FC);  /* rows 2..9 */
    }
    if (ink < 10) return 0;
    best[GW + 15] = 0;
    for (int x = GW + 14; x >= 0; x--) {
        best[x] = best[x + 1] - __builtin_popcount(col[x] & SMID);
        pick[x] = 0;
        if (x >= GW) continue;
        for (int c = 33; c < 127; c++) {
            if (!s_bits[c] || x + s_w[c] > GW + 15) continue;
            int i = 0;
            for (; i < s_w[c]; i++) {
                if (s_col[c][i] & ~col[x + i]) break;
                if (i >= 1 && i < s_adv[c] && (col[x + i] & ~s_col[c][i] & SMID)) break;
            }
            if (i < s_w[c]) continue;
            int v = 2 * s_bits[c] - 1 + best[x + s_adv[c]];
            if (v > best[x]) { best[x] = v; pick[x] = c; }
        }
    }
    static uint8_t used[GW + 16][SROWS];
    memset(used, 0, sizeof used);
    int n = 0, end = -100, glyphs = 0, first = -1, last = 0;
    for (int x = 0; x < GW && n < 94;) {
        int c = pick[x];
        if (!c) { x++; continue; }
        if (glyphs && x - end >= 3) out->text[n++] = ' ';
        out->text[n++] = (char)c;
        glyphs++;
        if (first < 0) first = x;
        for (int i = 0; i < s_w[c]; i++)
            for (int r = 0; r < SROWS; r++)
                if (s_col[c][i] >> r & 1) used[x + i][r] = 1;
        end = x + s_adv[c];
        last = x + s_w[c];
        x += s_adv[c];
    }
    out->text[n] = 0;
    if (glyphs < 3) return 0;
    int total = 0, hit = 0;
    for (int x = first; x < last; x++)
        for (int r = 2; r < 11; r++)
            if (col[x] >> r & 1) { total++; hit += used[x][r]; }
    if (hit * 10 < total * 8) return 0;
    out->y = y; out->x0 = first; out->x1 = last;
    return hit;
}

/* smallest edit distance between pattern p and any substring of s; *endpos = where it ends */
static int sub_distance(const char *p, int m, const char *s, int n, int *endpos)
{
    static int row[700];
    if (m >= 700) return m;
    for (int i = 0; i <= m; i++) row[i] = i;
    int best = m;
    *endpos = 0;
    for (int j = 1; j <= n; j++) {
        int diag = row[0];
        row[0] = 0;
        for (int i = 1; i <= m; i++) {
            int v = diag + (p[i - 1] != s[j - 1]);
            diag = row[i];
            if (row[i] + 1 < v) v = row[i] + 1;
            if (row[i - 1] + 1 < v) v = row[i - 1] + 1;
            row[i] = v;
        }
        if (row[m] < best) { best = row[m]; *endpos = j; }
    }
    return best;
}

/* a page break in the middle: the screen ends with the start of p, or starts with the end of p */
static int overlap(const char *s, int n, const Para *p, int *from, int *to)
{
    char g[9];
    if (n < 16 || p->len < 16) return 0;
    memcpy(g, p->key, 8); g[8] = 0;
    const char *q = strstr(s, g);
    if (q && q > s) {
        int at = (int)(q - s), len = n - at, bad = 0;
        if (len >= 12 && len < p->len) {
            for (int i = 0; i < len; i++) bad += s[at + i] != p->key[i];
            if (bad <= len / 12) { *from = at; *to = n; return 1; }
        }
    }
    memcpy(g, p->key + p->len - 8, 8);
    q = strstr(s, g);
    if (q) {
        int len = (int)(q - s) + 8, bad = 0;
        if (len >= 12 && len < p->len && len < n) {
            for (int i = 0; i < len; i++) bad += s[i] != p->key[p->len - len + i];
            if (bad <= len / 12) { *from = 0; *to = len; return 1; }
        }
    }
    return 0;
}

static int has_gram(const char *hay, const char *needle_start)
{
    char g[7];
    memcpy(g, needle_start, 6); g[6] = 0;
    return strstr(hay, g) != NULL;
}

/* Chinese for the screen text s (normalised); returns 0 when too little of it is known */
static int story_lookup(const char *s, int n, wchar_t *zh, int zmax)
{
    typedef struct { int para, from, to; } M;
    M m[32];
    int nm = 0, partials = 0;
    static int last = -1;                       /* paragraph of the previous screen: its next page */
    if (last >= 0 && n >= 8 && s_para[last].len > n && strstr(s_para[last].key, s)) {
        wcsncpy(zh, s_para[last].zh, zmax - 1);
        zh[zmax - 1] = 0;
        return 1;
    }
    for (int i = 0; i < s_npara; i++) {
        const Para *p = &s_para[i];
        int end;
        if (p->len == n && !memcmp(p->key, s, n)) { m[0].para = i; m[0].from = 0; m[0].to = n; nm = 1; break; }
        if (n < 8 || p->len < 8) continue;
        M cand = { i, 0, 0 };
        int found = 0;
        if (p->len <= n + n / 10) {
            if ((has_gram(s, p->key) || has_gram(s, p->key + p->len / 2 - 3) || has_gram(s, p->key + p->len - 6)) &&
                sub_distance(p->key, p->len, s, n, &end) <= p->len / 10) {
                cand.to = end; cand.from = end > p->len ? end - p->len : 0;
                found = 1;
            }
        } else if ((has_gram(p->key, s) || has_gram(p->key, s + n / 2 - 3) || has_gram(p->key, s + n - 6)) &&
                   sub_distance(s, n, p->key, p->len, &end) <= n / 10) {
            cand.to = n;                        /* this screen shows only part of a longer paragraph */
            found = 1;
            partials++;
        }
        if (!found && !overlap(s, n, p, &cand.from, &cand.to)) continue;
        int clash = 0;
        for (int k = 0; k < nm; k++) {
            int lo = cand.from > m[k].from ? cand.from : m[k].from, hi = cand.to < m[k].to ? cand.to : m[k].to;
            if (hi - lo > 3) {
                clash = 1;
                if (cand.to - cand.from > m[k].to - m[k].from) m[k] = cand;
                break;
            }
        }
        if (!clash && nm < 32) m[nm++] = cand;
    }
    /* the last word or two of a paragraph spill onto a page of their own ("sweet..."): too few letters to tell
     * paragraphs apart, but they are the end of the one just shown */
    if (!nm && n < 8 && last >= 0 && s_para[last].len > n && !strcmp(s_para[last].key + s_para[last].len - n, s)) {
        wcsncpy(zh, s_para[last].zh, zmax - 1);
        zh[zmax - 1] = 0;
        return 1;
    }
    int covered = 0;
    for (int k = 0; k < nm; k++) covered += m[k].to - m[k].from;
    if (covered * 100 < n * 85) return 0;
    /* a few words that several paragraphs contain: wait until more of the text is there */
    if (nm == 1 && n < 24 && partials > 1 && s_para[m[0].para].len > n + n / 10) return 0;
    last = m[nm - 1].para;
    for (int a = 0; a < nm; a++)                /* screen order */
        for (int b = a + 1; b < nm; b++)
            if (m[b].from < m[a].from) { M t = m[a]; m[a] = m[b]; m[b] = t; }
    int len = 0;
    for (int k = 0; k < nm; k++) {
        int w = (int)wcslen(s_para[m[k].para].zh);
        if (len + w + 2 >= zmax) break;
        wcscpy(zh + len, s_para[m[k].para].zh);
        len += w;
    }
    zh[len] = 0;
    return len > 0;
}

/* the script is drawn in yellow; fades use darker shades with green a little below red */
static int story_colour(uint32_t c)
{
    int r = c >> 16 & 0xFF, g = c >> 8 & 0xFF;
    return (c & 0xFF) == 0 && r >= 40 && g <= r && r - g <= 16;
}

/* Rebuild s_block from the current frame. Cheap when the yellow pixels did not change. */
static void record_dump(void);

static void story_recognise(void)
{
    static uint8_t prev[GH][GW];
    static uint32_t previnc;
    int hist[256] = { 0 };
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++)
            if (story_colour(F[y][x])) hist[F[y][x] >> 16 & 0xFF]++;
    /* during a cross-fade the new text is the brighter one: keep only the top shades */
    int ref = 255, seen = 0;
    for (; ref >= 40; ref--)
        if ((seen += hist[ref]) >= 60) break;
    uint32_t col[8];
    int cnt[8], nc = 0;
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) {
            uint32_t c = F[y][x];
            s_bin[y][x] = ref >= 40 && story_colour(c) && (int)(c >> 16 & 0xFF) * 4 >= ref * 3;
            if (!s_bin[y][x]) continue;
            int k = 0;
            while (k < nc && col[k] != c) k++;
            if (k == nc) { if (nc == 8) continue; col[nc] = c; cnt[nc++] = 0; }
            cnt[k]++;
        }
    int best = -1;
    for (int k = 0; k < nc; k++)
        if (best < 0 || cnt[k] > cnt[best]) best = k;
    s_ink = best < 0 ? 0 : col[best];
    if (!memcmp(prev, s_bin, sizeof prev) && previnc == s_ink) return;
    memcpy(prev, s_bin, sizeof prev);
    previnc = s_ink;
    s_nblock = 0;
    if (!s_ink || !s_npara) return;

    static SLine cand[GH];
    static int score[GH];
    int rows[GH];
    for (int y = 0; y < GH; y++) {
        rows[y] = 0;
        for (int x = 0; x < GW; x++) rows[y] += s_bin[y][x];
    }
    for (int y = 0; y < GH; y++) {
        int band = 0;
        for (int r = 2; r < 10 && y + r < GH; r++) band += rows[y + r];
        score[y] = band >= 10 ? story_line(y, &cand[y]) : 0;
    }
    SLine line[MAXSLINE];
    int nl = 0;
    while (nl < MAXSLINE) {
        int b = -1;
        for (int y = 0; y < GH; y++)
            if (score[y] > 0 && (b < 0 || score[y] > score[b])) b = y;
        if (b < 0) break;
        line[nl++] = cand[b];
        for (int y = b - 9; y <= b + 9; y++)
            if (y >= 0 && y < GH) score[y] = 0;
    }
    for (int a = 0; a < nl; a++)
        for (int b = a + 1; b < nl; b++)
            if (line[b].y < line[a].y) { SLine t = line[a]; line[a] = line[b]; line[b] = t; }

    for (int i = 0; i < nl && s_nblock < 3;) {
        int j = i + 1;
        while (j < nl && line[j].y - line[j - 1].y <= 15) j++;
        char text[1024], key[700];
        int len = 0;
        SBlock *bk = &s_block[s_nblock];
        bk->x0 = GW; bk->x1 = 0; bk->y0 = line[i].y; bk->y1 = line[j - 1].y + SROWS;
        for (int k = i; k < j; k++) {
            len += snprintf(text + len, sizeof text - len, "%s ", line[k].text);
            if (line[k].x0 < bk->x0) bk->x0 = line[k].x0;
            if (line[k].x1 > bk->x1) bk->x1 = line[k].x1;
        }
        int n = story_key(text, key, sizeof key);
        int ok = n >= 2 && story_lookup(key, n, bk->zh, 600);
        if (g_debug) logf_("story %s: %s", ok ? "translated" : "UNTRANSLATED", text);
        if (ok) { s_nblock++; record_dump(); }
        i = j;
    }
}

/*
 * The game fades, wipes or types its script text in. Below the picture, a change that only turns dark pixels
 * into shades of the script yellow (or back) is such an animation: those pixels are not shown until they have
 * been translated, or have stayed still for a while (text we have no translation for).
 */
#define ANIM_TOP 146                            /* the pictures reach row 145, the script starts here */
#define ANIM_BAND 12                            /* line pitch of the script */
#define ANIM_HOLD 700
static uint8_t s_hide[GH][GW];
static int s_hiding;
static DWORD s_anim_at;

static int anim_shade(uint32_t c)
{
    int r = c >> 16 & 0xFF, g = c >> 8 & 0xFF;
    return (c & 0xFF) == 0 && r >= 8 && g <= r && r - g <= 16 && g * 2 >= r;
}

static int dim(uint32_t c) { return (c >> 16 & 0xFF) <= 48 && (c >> 8 & 0xFF) <= 48 && (c & 0xFF) <= 48; }

static void record_frame(void);
static void record_dump(void);

static void story_animate(void)
{
    static uint32_t before[GH][GW];
    int any = 0;
    /* judged line by line, so that something moving elsewhere does not uncover the others */
    for (int top = ANIM_TOP; top < GH; top += ANIM_BAND) {
        int end = top + ANIM_BAND < GH ? top + ANIM_BAND : GH, changed = 0, like = 0;
        for (int y = top; y < end; y++)
            for (int x = 0; x < GW; x++) {
                uint32_t o = before[y][x], n = F[y][x];
                if (o == n || C[y][x]) continue;
                changed++;
                like += (anim_shade(n) && (dim(o) || anim_shade(o))) || (anim_shade(o) && dim(n));
            }
        if (!changed) continue;
        any = 1;
        int text = like * 10 >= changed * 9;
        for (int y = top; y < end; y++)
            for (int x = 0; x < GW; x++) {
                if (!text || !anim_shade(F[y][x])) s_hide[y][x] = 0;
                else if (F[y][x] != before[y][x] && !C[y][x]) { s_hide[y][x] = 1; s_hiding = 1; s_anim_at = GetTickCount(); }
            }
    }
    for (int y = ANIM_TOP; y < GH; y++) memcpy(before[y], F[y], sizeof before[y]);
    if (any) record_frame();
}

/* true once, when text that was held back should be shown after all */
static int story_reveal(void)
{
    if (!s_hiding || GetTickCount() - s_anim_at < ANIM_HOLD) return 0;
    s_hiding = 0;
    memset(s_hide, 0, sizeof s_hide);
    return 1;
}

/*
 * The stamina bars of the two lower party members are as yellow as the script and reach down to row 150, into the
 * text area. A bar is three pixels wide at a fixed place and fills from the bottom: it must never be erased.
 */
#define BAR_BOTTOM 150
static int stamina_bar(int x, int y)
{
    int left = x >= 57 && x < 60 ? 57 : x >= 309 && x < 312 ? 309 : 0;
    if (!left || y > BAR_BOTTOM) return 0;
    const uint32_t *r = F[BAR_BOTTOM];
    return story_colour(r[left]) && r[left + 1] == r[left] && r[left + 2] == r[left] && r[left - 1] != r[left] &&
           r[left + 3] != r[left];
}

/* remove the English script (and what is left of a fading one) from the frame about to be enlarged */
static void story_erase(uint32_t E[GH][GW + 8])
{
    for (int y = ANIM_TOP; s_hiding && y < GH; y++)
        for (int x = 0; x < GW; x++) {
            if (!s_hide[y][x] || C[y][x] || stamina_bar(x, y)) continue;
            uint32_t fill = 0;
            for (int d = 1; d < 8; d++) {
                if (x - d >= 0 && !anim_shade(F[y][x - d])) { fill = F[y][x - d]; break; }
                if (x + d < GW && !anim_shade(F[y][x + d])) { fill = F[y][x + d]; break; }
            }
            E[y][x] = fill;
        }
    for (int i = 0; i < s_nblock; i++) {
        const SBlock *b = &s_block[i];
        int bottom = b->y1 > b->y0 + 40 ? b->y1 : b->y0 + 40;
        for (int y = b->y0; y < bottom && y < GH; y++)
            for (int x = 0; x < GW; x++) {
                if (!story_colour(F[y][x]) || C[y][x] || x < b->x0 - 60 || x >= b->x1 + 60 || stamina_bar(x, y)) continue;
                uint32_t fill = 0;
                for (int d = 1; d < 8; d++) {
                    if (x - d >= 0 && !story_colour(F[y][x - d])) { fill = F[y][x - d]; break; }
                    if (x + d < GW && !story_colour(F[y][x + d])) { fill = F[y][x + d]; break; }
                }
                E[y][x] = fill;
            }
    }
}

/* ---- wrapped Chinese at window resolution */
typedef struct { wchar_t zh[600]; int px, w, h; uint8_t *cov, *edge; } SBitmap;

static int no_line_start(wchar_t c) { return wcschr(L"，。、！？：；）」』…—", c) != NULL; }

static int story_wrap(HDC dc, const wchar_t *zh, int maxw, int *start, int *count)
{
    int lines = 0, n = (int)wcslen(zh), i = 0;
    while (i < n && lines < 24) {
        int j = i, width = 0;
        while (j < n && zh[j] != L'\n') {
            SIZE sz;
            GetTextExtentPoint32W(dc, zh + j, 1, &sz);
            if (width + sz.cx > maxw && j > i && !no_line_start(zh[j])) break;
            width += sz.cx; j++;
        }
        start[lines] = i; count[lines++] = j - i;
        i = j < n && zh[j] == L'\n' ? j + 1 : j;
    }
    return lines;
}

static void story_render(SBitmap *bm, const wchar_t *zh, int px, int maxw)
{
    int radius = px >= 28 ? 2 : 1, lineh = px * 6 / 5;
    HDC dc = CreateCompatibleDC(NULL);
    HFONT font = CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, g_fontface);
    HGDIOBJ oldf = SelectObject(dc, font);
    int start[24], count[24];
    /* narrow the measure while the number of lines stays the same, so no line is left with a few characters */
    int lines = story_wrap(dc, zh, maxw, start, count), limit = maxw;
    while (limit - px / 2 > px * 4 && story_wrap(dc, zh, limit - px / 2, start, count) == lines) limit -= px / 2;
    story_wrap(dc, zh, limit, start, count);
    int w = maxw + px + 2 * radius, h = lines * lineh + 2 * radius + px / 4;
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB } };
    uint32_t *bits = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    HGDIOBJ oldb = SelectObject(dc, bmp);
    memset(bits, 0, (size_t)w * h * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    for (int k = 0; k < lines; k++) {
        SIZE sz;
        GetTextExtentPoint32W(dc, zh + start[k], count[k], &sz);
        TextOutW(dc, (w - sz.cx) / 2, radius + k * lineh, zh + start[k], count[k]);
    }
    GdiFlush();
    free(bm->cov); free(bm->edge);
    bm->cov = calloc((size_t)w * h, 1);
    bm->edge = calloc((size_t)w * h, 1);
    for (int p = 0; p < w * h; p++) bm->cov[p] = (uint8_t)(bits[p] >> 8);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int m = 0;
            for (int dy = -radius; dy <= radius; dy++)
                for (int dx = -radius; dx <= radius; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx >= 0 && yy >= 0 && xx < w && yy < h && bm->cov[yy * w + xx] > m) m = bm->cov[yy * w + xx];
                }
            bm->edge[y * w + x] = (uint8_t)m;
        }
    bm->w = w; bm->h = h; bm->px = px;
    wcscpy(bm->zh, zh);
    SelectObject(dc, oldb); SelectObject(dc, oldf);
    DeleteObject(bmp); DeleteObject(font); DeleteDC(dc);
}


static void story_draw(uint8_t *dst, int pitch)
{
    static SBitmap cache[3];
    int px = g_story_size * g_H / 240;
    for (int i = 0; i < s_nblock; i++) {
        const SBlock *b = &s_block[i];
        SBitmap *bm = &cache[i];
        int boxw = b->x1 - b->x0;
        int maxw = (boxw < 190 ? 190 : boxw) * g_W / GW;    /* 190: the room between the party panels */
        if (!bm->cov || wcscmp(bm->zh, b->zh)) {
            int size = px;
            story_render(bm, b->zh, size, maxw);
            int room = (b->y1 - b->y0 + 12) * g_H / GH;
            while (bm->h > room && size > px * 3 / 4) story_render(bm, b->zh, --size, maxw);
        }
        int x0 = g_W / 2 - bm->w / 2;           /* the script is centred on the screen */
        int y0 = (b->y0 + 1) * g_H / GH;
        if (y0 + bm->h > g_H) y0 = g_H - bm->h;
        if (y0 < 0) y0 = 0;
        retain_note(b->x0, b->y0, b->x1, b->y1, x0, y0, x0 + bm->w, y0 + bm->h);
        for (int y = 0; y < bm->h && y0 + y < g_H; y++) {
            uint32_t *row = (uint32_t *)(dst + (y0 + y) * pitch);
            for (int x = 0; x < bm->w; x++) {
                int tx = x0 + x, a = bm->edge[y * bm->w + x];
                if (!a || tx < 0 || tx >= g_W) continue;
                row[tx] = blend(blend(row[tx], 0, a), s_ink, bm->cov[y * bm->w + x]);
            }
        }
    }
}
