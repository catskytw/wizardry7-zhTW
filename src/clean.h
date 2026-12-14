/*
 * The game's own picture, with nothing in the player's hand.
 *
 * DS.EXE puts most of what it shows together in a 320x200 buffer of palette indices in its conventional memory, and
 * draws the mouse pointer and the item being carried straight onto the screen, over it. So what they hide is not a
 * matter of guessing: it is there to be read. Everything that looks for words is shown the picture with the buffer's
 * pixels in their places, and the pointer and the item are drawn back on top at the end; nothing else needs to know
 * that there is such a thing as a carried item.
 *
 * Not everything goes through the buffer (the title's lettering, the main menu's buttons, the compass, monsters in
 * motion), so it is believed only where it agrees with the screen all around the thing it is asked about. Where it
 * does not, or has not been found, the picture is left as it is: no pixel is ever made up from what was seen before.
 */
#define CLEAN_SIZE (GW * GH)
#define CLEAN_GOOD 2000                        /* so few pixels off the screen is the buffer; look no further */
#define CLEAN_LOST 16000                       /* so many, and what was found before is surely something else */
#define CLEAN_SPAN 112                         /* how far right of its corner an item and its name reach */

static uint8_t g_clean[CLEAN_SIZE];            /* the buffer as it was when this picture was handed over */
static int g_has_clean;
static const uint8_t *volatile g_clean_at;     /* where it lies; DOSBox's thread copies from there */
static uint8_t g_moving[GH][GW];               /* 1 = a pixel of the item, drawn back over the Chinese */
static uint8_t g_arrow[GH][GW];                /* 1 = a pixel of the pointer, drawn back over everything */
static int g_cleaned;                          /* the item has been taken out of this picture */

static const uint8_t *guest_data(void);        /* panel.h: the game's data segment */

/* each palette index stands for the colour most of its pixels have on screen; lut[i] = UINT32_MAX: not seen */
static void clean_colours(const uint8_t *buf, uint32_t lut[256])
{
    int count[256] = { 0 };
    for (int i = 0; i < 256; i++) lut[i] = 0xFFFFFFFF;
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) {
            int i = buf[y * GW + x];
            if (!count[i]) { lut[i] = Fraw[y][x]; count[i] = 1; }
            else count[i] += lut[i] == Fraw[y][x] ? 1 : -1;
        }
}

static int clean_misses(const uint8_t *buf)
{
    uint32_t lut[256];
    int n = 0;
    clean_colours(buf, lut);
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) n += lut[buf[y * GW + x]] != Fraw[y][x];
    return n;
}

/* Find the buffer in conventional memory, by what is in it: it lies at another address each time the game starts.
 * Candidates are refused quickly by pairs of screen pixels that share a colour and pairs that do not. */
#define CLEAN_PAIRS 48
#define CLEAN_TRY 60
static void clean_locate(void)
{
    static DWORD tried, searched;
    static uint8_t mem[0xC0000];
    DWORD now = GetTickCount();
    if (tried && now - tried < 2000) return;
    tried = now;
    const uint8_t *at_now = g_clean_at;
    int have = at_now ? clean_misses(at_now) : CLEAN_SIZE;
    if (have <= CLEAN_GOOD) return;
    /* monsters in motion leave a found buffer well off the screen: do not comb the memory all through a fight */
    if (have < CLEAN_LOST && searched && now - searched < 30000) return;
    searched = now;
    const uint8_t *ds = guest_data();
    if (!ds) return;

    int same[CLEAN_PAIRS][2], other[CLEAN_PAIRS][2], nsame = 0, nother = 0;
    const uint32_t *px = &Fraw[0][0];
    for (int y = 3; y < GH; y += 9)
        for (int x = 2; x < GW - 40; x += 13) {
            int a = y * (GW + 8) + x, b = a + 2, c = a + 37;
            int p = y * GW + x;
            if (nsame < CLEAN_PAIRS && px[a] == px[b]) { same[nsame][0] = p; same[nsame++][1] = p + 2; }
            if (nother < CLEAN_PAIRS && px[a] != px[c]) { other[nother][0] = p; other[nother++][1] = p + 37; }
        }
    if (nsame < 8 || nother < 32) return;           /* too plain a picture to tell anything by */

    const uint8_t *from = ds - 0x20000;
    for (size_t at = 0; at < sizeof mem; at += 0x1000) {
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), from + at, mem + at, 0x1000, &got) || got != 0x1000)
            memset(mem + at, 0, 0x1000);
    }
    size_t cand[CLEAN_TRY];
    int score[CLEAN_TRY], n = 0;
    for (size_t o = 0; o + CLEAN_SIZE <= sizeof mem; o += 16) {
        const uint8_t *b = mem + o;
        int s = 0, d = 0;
        for (int i = 0; i < nsame; i++) s += b[same[i][0]] == b[same[i][1]];
        if (s * 2 < nsame) continue;
        for (int i = 0; i < nother; i++) d += b[other[i][0]] != b[other[i][1]];
        if (d * 2 < nother) continue;
        int k = n < CLEAN_TRY ? n++ : CLEAN_TRY;
        if (k == CLEAN_TRY) {                       /* full: replace the weakest if this one is better */
            k = 0;
            for (int i = 1; i < CLEAN_TRY; i++) if (score[i] < score[k]) k = i;
            if (score[k] >= s + d) continue;
        }
        cand[k] = o; score[k] = s + d;
    }
    int best = CLEAN_GOOD + 1;
    size_t where = 0;
    for (int i = 0; i < n; i++) {
        int m = clean_misses(mem + cand[i]);
        if (m < best) { best = m; where = cand[i]; }
    }
    if (best <= CLEAN_GOOD && best < have && from + where != at_now) {
        g_clean_at = from + where;
        logf_("clean picture found %d bytes from the data segment, %d pixels off the screen", (int)(from + where - ds), best);
    }
}

/* may the buffer be believed for this box? nearly all of the two pixels around it must be as on screen */
static int clean_agrees(const uint32_t lut[256], int x0, int y0, int x1, int y1)
{
    int n = 0, ok = 0;
    for (int y = y0 - 2; y < y1 + 2; y++)
        for (int x = x0 - 2; x < x1 + 2; x++) {
            if (x < 0 || x >= GW || y < 0 || y >= GH || (x >= x0 && x < x1 && y >= y0 && y < y1) || C[y][x]) continue;
            n++;
            ok += lut[g_clean[y * GW + x]] == F[y][x];
        }
    return n && ok * 10 >= n * 9;
}

/* put the buffer's pixels into the box; mark: what stood there is the item, to be drawn back */
static void clean_box(const uint32_t lut[256], int x0, int y0, int x1, int y1, int mark)
{
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < GH; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x1 && x < GW; x++) {
            uint32_t c = lut[g_clean[y * GW + x]];
            if (c == 0xFFFFFFFF || c == F[y][x]) continue;
            if (mark) g_moving[y][x] = 1;
            F[y][x] = c;
        }
}

/* Take the pointer and the carried item out of F, where the buffer can be believed. After find_pointer(),
 * find_carried() and the reading of the name in the hand, which all look at the screen as it is. */
static void clean_apply(void)
{
    static int lx = -1000, ly = -1000;           /* where the item was on the picture before */
    memset(g_moving, 0, sizeof g_moving);
    memset(g_arrow, 0, sizeof g_arrow);
    g_cleaned = 0;
    if (!g_has_clean) { lx = ly = -1000; return; }
    uint32_t lut[256];
    clean_colours(g_clean, lut);
    if (g_pseen) {
        int x0 = GW, y0 = GH, x1 = 0, y1 = 0;
        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++)
                if (C[y][x]) {
                    if (x < x0) x0 = x;
                    if (x >= x1) x1 = x + 1;
                    if (y < y0) y0 = y;
                    if (y >= y1) y1 = y + 1;
                }
        if (x1 && clean_agrees(lut, x0, y0, x1, y1))
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    if (!C[y][x] || lut[g_clean[y * GW + x]] == 0xFFFFFFFF) continue;
                    F[y][x] = lut[g_clean[y * GW + x]];
                    g_arrow[y][x] = 1;
                    C[y][x] = 0;
                }
    }
    if (g_cx >= 0 && clean_agrees(lut, g_cx, g_cy - 2, g_cx + CLEAN_SPAN, g_cy + CARRY_H)) {
        clean_box(lut, g_cx, g_cy, g_cx + CLEAN_SPAN, g_cy + CARRY_H, 1);
        clean_box(lut, g_cx, g_cy - 2, g_cx + CLEAN_SPAN, g_cy, 0);       /* above the corner there is no item */
        g_cleaned = 1;
    }
    /* where it was a moment ago may not be rubbed out yet: those leftovers go, and are not drawn back */
    if (lx >= 0 && (lx != g_cx || ly != g_cy) && clean_agrees(lut, lx, ly - 2, lx + CLEAN_SPAN, ly + CARRY_H))
        clean_box(lut, lx, ly - 2, lx + CLEAN_SPAN, ly + CARRY_H, 0);
    lx = g_cx; ly = g_cy;
}
