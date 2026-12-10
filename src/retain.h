/*
 * The life of a translation.
 *
 * The recognisers know whole words and lines, so anything standing on one (a window, an item being dragged, another
 * label) makes it unreadable, and the English still showing would come back. The rule here is therefore not "shown
 * while it can be read" but "shown until the game takes the English away". Whoever draws a translation reports it
 * with retain_note(); nothing below knows what kind of text it was or what is in front of it.
 *
 * Taken away or only covered? When the game wipes or rewrites text, the pixels its letters lose go back to
 * background. When something is put on top, they turn into something else. So a translation that can no longer be
 * read stays if the lost letter pixels are mostly not background and a piece of the old lettering is still intact.
 * It is painted only on game pixels that have not changed, which puts whatever is in front on top of it, whatever
 * its shape.
 */
#define MAXKEPT 320
#define MAXBACK 32
#define UNSEEN 0xFF000000u                   /* the pointer stood here: what was behind it is not known */

typedef struct { int x0, y0, x1, y1, ox0, oy0, ox1, oy1; } Drawn;   /* English: game pixels; o: window pixels */
typedef struct {
    Drawn at;
    int sx0, sy0, sx1, sy1;                  /* the game pixels behind the window pixels */
    uint32_t *src, *tile;                    /* those game pixels as they were, and what was shown */
    uint32_t *bare;                          /* over the English: those pixels with the letters removed */
    uint8_t *ink;                            /* over the English: 1 = a pixel of a letter */
    uint32_t back[MAXBACK];                  /* the colours behind the letters */
    int nback;
    int held;                                 /* the name of the carried item itself: it travels, never kept behind */
} Kept;

static int g_W, g_H;
static uint32_t g_E[GH][GW + 8];             /* the frame with the English removed */
static Kept g_kept[MAXKEPT];
static int g_nkept;
static Drawn g_drawn[MAXKEPT];
static int g_ndrawn;

/* a translation was drawn: the English it replaces, and the window rectangle the Chinese went into */
static void retain_note(int x0, int y0, int x1, int y1, int ox0, int oy0, int ox1, int oy1)
{
    if (g_ndrawn == MAXKEPT) return;
    Drawn d = { x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, x1 > GW ? GW : x1, y1 > GH ? GH : y1, ox0, oy0, ox1, oy1 };
    if (d.x0 >= d.x1 || d.y0 >= d.y1) return;
    /* the window rectangle takes in the English too: that is where it was wiped out */
    if (d.x0 * g_W / GW < d.ox0) d.ox0 = d.x0 * g_W / GW;
    if (d.y0 * g_H / GH < d.oy0) d.oy0 = d.y0 * g_H / GH;
    if ((d.x1 * g_W + GW - 1) / GW > d.ox1) d.ox1 = (d.x1 * g_W + GW - 1) / GW;
    if ((d.y1 * g_H + GH - 1) / GH > d.oy1) d.oy1 = (d.y1 * g_H + GH - 1) / GH;
    if (d.ox0 < 0) d.ox0 = 0;
    if (d.oy0 < 0) d.oy0 = 0;
    if (d.ox1 > g_W) d.ox1 = g_W;
    if (d.oy1 > g_H) d.oy1 = g_H;
    g_drawn[g_ndrawn++] = d;
}

static void kept_free(Kept *k)
{
    free(k->src); free(k->tile); free(k->ink); free(k->bare);
    memset(k, 0, sizeof *k);
}

static void add_back(Kept *k, uint32_t c)
{
    for (int i = 0; i < k->nback; i++)
        if (k->back[i] == c) return;
    if (k->nback < MAXBACK) k->back[k->nback++] = c;
}

static int is_back(const Kept *k, uint32_t c)
{
    for (int i = 0; i < k->nback; i++)
        if (k->back[i] == c) return 1;
    return 0;
}

static void kept_take(Kept *k, const Drawn *d, const uint8_t *dst, int pitch)
{
    k->at = *d;
    k->nback = 0;
    k->held = d->x0 == g_cx + CARRY_NAME && d->y0 >= g_cy && d->y1 <= g_cy + CARRY_H;
    k->sx0 = d->ox0 * GW / g_W; k->sx1 = (d->ox1 - 1) * GW / g_W + 1;
    k->sy0 = d->oy0 * GH / g_H; k->sy1 = (d->oy1 - 1) * GH / g_H + 1;
    int sw = k->sx1 - k->sx0, ow = d->ox1 - d->ox0, iw = d->x1 - d->x0;
    k->src = malloc((size_t)sw * (k->sy1 - k->sy0) * 4);
    k->tile = malloc((size_t)ow * (d->oy1 - d->oy0) * 4);
    k->ink = malloc((size_t)iw * (d->y1 - d->y0));
    k->bare = malloc((size_t)iw * (d->y1 - d->y0) * 4);
    for (int y = k->sy0; y < k->sy1; y++)
        for (int x = k->sx0; x < k->sx1; x++)
            k->src[(y - k->sy0) * sw + x - k->sx0] = C[y][x] ? UNSEEN : F[y][x];
    for (int y = d->y0; y < d->y1; y++)
        for (int x = d->x0; x < d->x1; x++) {
            int ink = !C[y][x] && F[y][x] != g_E[y][x];
            k->ink[(y - d->y0) * iw + x - d->x0] = (uint8_t)ink;
            k->bare[(y - d->y0) * iw + x - d->x0] = g_E[y][x];
            if (!C[y][x]) add_back(k, g_E[y][x]);
        }
    for (int y = d->oy0; y < d->oy1; y++)
        memcpy(k->tile + (size_t)(y - d->oy0) * ow, dst + y * pitch + d->ox0 * 4, (size_t)ow * 4);
}

/* 0 = the game has taken the English away; 1 = it is there as it was; 2 = it is there, partly behind something */
static int kept_state(const Kept *k)
{
    const Drawn *d = &k->at;
    int sw = k->sx1 - k->sx0, iw = d->x1 - d->x0, inked = 0, lost = 0, bare = 0, under = 0;
    int run = 0, run_ink = 0, intact = 0, columns = 0, flooded = 0;
    for (int x = d->x0; x < d->x1; x++) {
        int broken = 0, here = 0;
        uint32_t letter = UNSEEN;                          /* the colour of the letter in this column */
        for (int y = d->y0; y < d->y1; y++)
            if (k->ink[(y - d->y0) * iw + x - d->x0]) letter = k->src[(y - k->sy0) * sw + x - k->sx0];
        /* ground that turned into the letter's colour (a highlight bar of that colour): the letter is no more,
         * although every one of its pixels is as it was */
        if (letter != UNSEEN) {
            columns++;
            for (int y = d->y0; y < d->y1; y++)
                if (!k->ink[(y - d->y0) * iw + x - d->x0] && !C[y][x] && !carried(x, y) && F[y][x] == letter &&
                    k->src[(y - k->sy0) * sw + x - k->sx0] != letter) { flooded++; broken = 1; break; }
        }
        for (int y = d->y0; y < d->y1; y++) {
            if (!k->ink[(y - d->y0) * iw + x - d->x0]) continue;
            inked++;
            uint32_t was = k->src[(y - k->sy0) * sw + x - k->sx0];
            if (C[y][x]) { broken = 1; continue; }
            if (F[y][x] == was) { here++; continue; }
            if (!k->held && carried(x, y)) { under++; broken = 1; continue; }   /* hidden, whatever colour it shows */
            lost++;
            bare += is_back(k, F[y][x]);
            broken = 1;
        }
        if (broken) run = run_ink = 0;
        else { run++; run_ink += here; }
        if (run >= 5 && run_ink >= 6) intact = 1;          /* about one letter, whole */
    }
    if (!inked || flooded * 2 > columns) return 0;
    if (!lost) return under ? 2 : 1;
    return intact && bare * 2 <= lost ? 2 : 0;              /* a window's dark edges count as bare too */
}

/* Letters still showing beside a carried item are wiped, although the word cannot be read and its Chinese cannot be
 * painted there whole: no English peeps out around what the player holds. Before the other words are erased. */
static void retain_erase(uint32_t E[GH][GW + 8])
{
    for (int i = 0; i < g_nkept; i++) {
        const Kept *k = &g_kept[i];
        const Drawn *d = &k->at;
        if (k->held || !(d->x0 < g_cx + CARRY_W && g_cx < d->x1 && d->y0 < g_cy + CARRY_H && g_cy < d->y1) || !kept_state(k)) continue;
        int sw = k->sx1 - k->sx0, iw = d->x1 - d->x0;
        for (int y = d->y0; y < d->y1; y++)
            for (int x = d->x0; x < d->x1; x++) {
                int at = (y - d->y0) * iw + x - d->x0;
                if (k->ink[at] && !C[y][x] && F[y][x] == k->src[(y - k->sy0) * sw + x - k->sx0]) E[y][x] = k->bare[at];
            }
    }
}

static int inside(const Drawn *d, int x, int y) { return x >= d->ox0 && x < d->ox1 && y >= d->oy0 && y < d->oy1; }

static int in_front(const Drawn **front, int nfront, int x, int y)
{
    for (int i = 0; i < nfront; i++)
        if (inside(front[i], x, y)) return 1;
    return 0;
}

/* put a kept translation back, except where the screen has changed and under this frame's other translations */
static void kept_paint(const Kept *k, const Drawn **front, int nfront, uint8_t *dst, int pitch)
{
    static uint8_t gone[GH][GW];
    const Drawn *d = &k->at;
    int sw = k->sx1 - k->sx0, ow = d->ox1 - d->ox0;
    for (int y = k->sy0; y < k->sy1; y++)
        memset(gone[y] + k->sx0, 0, (size_t)sw);
    /* what has changed, and a pixel around it: an outline may happen to match what was there before */
    for (int y = k->sy0; y < k->sy1; y++)
        for (int x = k->sx0; x < k->sx1; x++) {
            uint32_t was = k->src[(y - k->sy0) * sw + x - k->sx0];
            if (was != UNSEEN && (C[y][x] || was == F[y][x])) continue;
            for (int v = y - 1; v <= y + 1; v++)
                for (int u = x - 1; u <= x + 1; u++)
                    if (v >= k->sy0 && v < k->sy1 && u >= k->sx0 && u < k->sx1) gone[v][u] = 1;
        }
    for (int y = d->oy0; y < d->oy1; y++) {
        int sy = y * GH / g_H;
        uint32_t *row = (uint32_t *)(dst + y * pitch);
        const uint32_t *tile = k->tile + (size_t)(y - d->oy0) * ow;
        for (int x = d->ox0; x < d->ox1; x++)
            if (!gone[sy][x * GW / g_W] && !in_front(front, nfront, x, y)) row[x] = tile[x - d->ox0];
    }
}

/* after all translations of this frame are drawn into dst: put back those that are still there but unreadable */
static void retain_apply(uint8_t *dst, int pitch)
{
    static Kept fresh[MAXKEPT];
    static const Drawn *front[MAXKEPT];
    static uint8_t partial[MAXKEPT];
    int nfresh = g_ndrawn, nfront = 0, n = 0;
    g_ndrawn = 0;
    for (int i = 0; i < nfresh; i++) kept_take(&fresh[i], &g_drawn[i], dst, pitch);   /* before any old one is painted */
    memset(partial, 0, sizeof partial);

    for (int i = 0; i < g_nkept; i++) {
        Kept *k = &g_kept[i];
        const Drawn *d = &k->at;
        int state = 1;
        for (int j = 0; state && j < nfresh; j++) {
            const Drawn *f = &fresh[j].at;
            if (f->x0 == d->x0 && f->y0 == d->y0 && f->x1 >= d->x1 && f->y1 >= d->y1) state = 0;      /* read again */
        }
        if (state) state = kept_state(k);
        for (int j = 0; state && j < nfresh; j++) {
            const Drawn *f = &fresh[j].at;
            if (!(f->x0 < d->x1 && d->x0 < f->x1 && f->y0 < d->y1 && d->y0 < f->y1)) continue;
            if (state == 1) state = 0;                                   /* nothing covers it: this has replaced it */
            else if (f->x0 >= d->x0 && f->x1 <= d->x1 && f->y0 >= d->y0 && f->y1 <= d->y1) partial[j] = 1;
        }
        if (!state) { kept_free(k); continue; }
        if (n != i) { g_kept[n] = *k; memset(k, 0, sizeof *k); }
        n++;
    }
    g_nkept = n;

    /* a "word" made out of what still shows of a covered one gives way to the whole: take it off again */
    for (int j = 0; j < nfresh; j++)
        if (!partial[j]) front[nfront++] = &fresh[j].at;
    for (int j = 0; j < nfresh; j++) {
        if (!partial[j]) continue;
        const Drawn *f = &fresh[j].at;
        for (int y = f->oy0; y < f->oy1; y++) {
            uint32_t *row = (uint32_t *)(dst + y * pitch);
            for (int x = f->ox0; x < f->ox1; x++)
                if (!in_front(front, nfront, x, y)) row[x] = F[y * GH / g_H][x * GW / g_W];
        }
    }
    for (int i = 0; i < g_nkept; i++) kept_paint(&g_kept[i], front, nfront, dst, pitch);

    for (int i = 0; i < nfresh; i++) {
        if (!partial[i] && g_nkept < MAXKEPT) {
            kept_free(&g_kept[g_nkept]);
            g_kept[g_nkept++] = fresh[i];
            memset(&fresh[i], 0, sizeof fresh[i]);
        } else kept_free(&fresh[i]);
    }
}
