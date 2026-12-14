/*
 * The name of the thing in the player's hand: a red corner, its picture, name and number, moving as one in front of
 * everything. clean.h takes the item out of the picture before words are looked for, so all that is left to do here is
 * to tell its name, by its letters alone at their one place beside the corner, and to draw it in Chinese over the item.
 * While the clean picture cannot be had, the name's English is filled over and what is read there is not remembered.
 */
static int g_hand = -1;                      /* the name in the hand; -1 = nothing there, or not known */
static int g_handy;                          /* its first row */
static uint32_t g_handcol;
/* is (x, y) part of the box of the name in the hand? */
static int in_hand_name(int x, int y)
{
    if (g_hand < 0) return 0;
    const Entry *e = &g_ent[g_hand];
    return x >= g_cx + CARRY_NAME && x < g_cx + CARRY_NAME + e->w && y >= g_handy && y < g_handy + (e->n2 ? 2 * CELL : CELL);
}

/* is the pixel part of a letter of this entry, written from (g_cx + CARRY_NAME, y0)? */
static int hand_lit(const Entry *e, int y0, int x, int y)
{
    int dx = x - g_cx - CARRY_NAME, dy = y - y0;
    if (dx < 0 || dy < 0 || dy >= (e->n2 ? 2 * CELL : CELL)) return 0;
    const char *s = dy < CELL ? e->en : e->en2;
    if (dx / CELL >= (dy < CELL ? e->n : e->n2) || s[dx / CELL] == ' ') return 0;
    return (int)((g_glyph[s[dx / CELL] & 127] >> (dy % CELL * CELL + dx % CELL)) & 1);
}

/* One letter at one place beside the corner: how many of its pixels can be seen and how many of them share a colour.
 * Hundreds of names begin at that place, so each letter is looked at once for all of them. */
typedef struct { uint32_t col, stamp; uint8_t top, seen; } Letter;
static Letter g_letter[2][GW / CELL][128];
static uint32_t g_stamp;                     /* goes up when the place looked at changes */

static const Letter *hand_letter(int y0, int line, int k, int c)
{
    Letter *l = &g_letter[line][k][c];
    if (l->stamp == g_stamp) return l;
    uint32_t col[6] = { 0 };
    int cnt[6] = { 0 }, n = 0;
    uint64_t g = g_glyph[c];
    l->stamp = g_stamp; l->col = 0; l->top = l->seen = 0;
    for (int i = 0; i < CELL * CELL; i++) {
        int x = g_cx + CARRY_NAME + k * CELL + i % CELL, y = y0 + line * CELL + i / CELL;
        if (!((g >> i) & 1) || x >= GW || y >= GH || C[y][x]) continue;
        l->seen++;
        int j = 0;
        while (j < n && col[j] != F[y][x]) j++;
        if (j == n) { if (n == 6) continue; col[n++] = F[y][x]; }
        if (++cnt[j] > l->top) { l->top = (uint8_t)cnt[j]; l->col = col[j]; }
    }
    return l;
}

/* how well the pixels say that this entry is written there, if better than `best`; 0 = it is not. Something may lie
 * over a part of it (the ornaments of the character sheet are drawn again on top of a carried item), so not every
 * letter pixel has to show. */
static int hand_reads(const Entry *e, int y0, int best, uint32_t *col)
{
    int lit = 0, shown = 0, votes = 0, ground = 0, same = 0, all = 0, letters = 0, whole = 0;
    for (int pass = 0; pass < 2; pass++)          /* the commonest colour of the letters, then how many have it */
        for (int line = 0; line <= (e->n2 != 0); line++) {
            const char *s = line ? e->en2 : e->en;
            int n = line ? e->n2 : e->n;
            for (int k = 0; k < n && k < GW / CELL; k++) {
                int c = s[k] & 127;
                if (s[k] == ' ' || g_gbits[c] < 4) continue;      /* dots and dashes are found anywhere */
                const Letter *l = hand_letter(y0, line, k, c);
                if (pass) {
                    int rows = GH - y0 - line * CELL;          /* what lies below the screen is not missed */
                    if (rows > 0) all += __builtin_popcountll(g_glyph[c] & (rows >= CELL ? ~0ULL : (1ULL << rows * CELL) - 1));
                    lit += l->seen; letters += l->seen != 0;
                    if (l->col == *col) { shown += l->top; whole += l->seen && l->top == l->seen; }
                }
                else if (l->col == *col) votes += l->top;
                else if (l->top > votes) { *col = l->col; votes = l->top - votes; }
                else votes -= l->top;
            }
            /* most entries are wrong: give up after a few letters that are nowhere to be seen */
            if (pass && lit >= 24 && shown * 2 < lit) return 0;
        }
    /* half of the whole name at least: run off the edge of the screen, two letters would fit many names */
    if (shown < 10 || shown * 4 < lit * 3 || shown * 2 < all) return 0;
    /* most letters untouched: over other lettering of its colour a wrong name can gather many stray pixels, but not
     * whole letters; and a short name ("BO", "SAI") fits the start of too many to forgive it anything. Nor is any name
     * written in the black of the background. */
    if (whole * 2 < letters || (letters < 6 && whole < letters) || (!(*col & 0xC0C000) && !(*col & 0xC0))) return 0;
    if (g_cx + CARRY_NAME + e->w > GW && whole < 4) return 0;     /* off the edge: a letter or two name nothing */
    int score = shown - 2 * (lit - shown);        /* a longer name must earn its extra letters */
    if (score <= 0 || score < best) return 0;
    /* and that colour is not simply what everything there is */
    for (int y = y0; y < y0 + (e->n2 ? 2 * CELL : CELL) && y < GH; y++)
        for (int x = g_cx + CARRY_NAME; x < g_cx + CARRY_NAME + e->w && x < GW; x++) {
            if (C[y][x] || hand_lit(e, y0, x, y)) continue;
            ground++;
            same += F[y][x] == *col;
        }
    return same * 2 < ground ? score : 0;
}

/* where the name of a carried item is written, whether or not it could be told. What is read there is never
 * remembered: it is somewhere else a moment later. */
static int at_carried_name(int x, int y)
{
    return !g_cleaned && g_cx >= 0 && x == g_cx + CARRY_NAME && y >= g_cy && y < g_cy + CARRY_H;
}

/* the name beside a corner at (g_cx, g_cy), if it says more than `best`; g_tied: two names say as much, as when
 * only the first line of "LEATHER/..." is above the edge of the screen */
static int g_tied;
static int hand_search(int best)
{
    for (int dy = 1; dy <= 2; dy++) {
        g_stamp++;
        for (int i = 0; i < g_nent; i++) {
            uint32_t col;
            if (!g_isitem[i]) continue;                    /* only a thing can be held */
            if (g_ent[i].o1 || g_ent[i].o2) continue;      /* headings are centred; the hand's name is not */
            int score = hand_reads(&g_ent[i], g_cy + dy, best, &col);
            if (score > best) { best = score; g_hand = i; g_handy = g_cy + dy; g_handcol = col; g_tied = 0; }
            else if (score && score == best && g_hand >= 0 && wcscmp(g_ent[i].zh, g_ent[g_hand].zh)) g_tied = 1;
        }
    }
    return best;
}

/* look for the name in the hand: on the screen as it is, before clean.h takes the item out */
static void hand_find(void)
{
    g_hand = -1;
    g_tied = 0;
    if (g_cx < 0) return;
    if (!g_cgone) hand_search(0);
    else {
        /* The corner was not found: touching a red line of the inventory it loses its shape, and the item has moved
         * on. Look nearby for its red pixels with an item's name beside them. */
#define RED(u, v) ((F[y + (v)][x + (u)] & 0xFFFFFF) == CARRY_INK)
        int ox = g_cx, oy = g_cy, bx = g_cx, by = g_cy, best = 0;
        for (int y = oy > 33 ? oy - 32 : 1; y < oy + 32 && y < GH - 3; y++)
            for (int x = ox > 33 ? ox - 32 : 1; x < ox + 32 && x < GW - 3; x++) {
                if (!(RED(0, 0) && RED(1, 0) && RED(2, 0) && RED(0, 1) && RED(1, 1) && RED(0, 2))) continue;
                g_cx = x; g_cy = y;
                int score = hand_search(best);
                if (score > best) { best = score; bx = x; by = y; }
            }
#undef RED
        g_cx = bx; g_cy = by;
        if (best) g_cgone = 0;
    }
    if (g_tied) g_hand = -1;
}

/* with the item still in the picture, whatever was read out of its name is taken away again */
static void hand_words(void)
{
    if (g_cleaned) return;
    for (int k = 0; g_hand >= 0 && k < g_nmatch; k++) {
        const Match *m = &g_match[k];
        if (at_carried_name(m->x, m->y) ||
            (in_hand_name(m->x, m->y) && in_hand_name(m->x + g_ent[m->ent].w - 1, m->y + (g_ent[m->ent].n2 ? 2 * CELL : CELL) - 1)))
            g_match[k--] = g_match[--g_nmatch];
    }
}

/* is the pixel of the screen a letter of the name in the hand? */
static int hand_letter_at(int x, int y)
{
    return g_hand >= 0 && Fraw[y][x] == g_handcol && hand_lit(&g_ent[g_hand], g_handy, x, y);
}

/* The item could not be taken out: fill over the English of its name with the colour found beside each pixel. */
static void hand_erase(uint32_t E[GH][GW + 8])
{
    if (g_hand < 0) return;
    const Entry *e = &g_ent[g_hand];
    for (int y = g_handy; y < g_handy + 2 * CELL && y < GH; y++)
        for (int x = g_cx + CARRY_NAME; x < g_cx + CARRY_NAME + e->w && x < GW; x++) {
            if (C[y][x] || g_moving[y][x] || !hand_letter_at(x, y)) continue;
            int nearest = 100;
            uint32_t beside = 0;
            for (int v = y - 2; v <= y + 2; v++)
                for (int u = x - 2; u <= x + 2; u++) {
                    if (u < 0 || u >= GW || v < 0 || v >= GH || C[v][u] || hand_lit(e, g_handy, u, v)) continue;
                    int d = abs(u - x) + abs(v - y);
                    if (d < nearest && F[v][u] != g_handcol) { nearest = d; beside = F[v][u]; }
                }
            E[y][x] = beside;
        }
}
