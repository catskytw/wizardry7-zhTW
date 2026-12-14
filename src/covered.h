/*
 * A word with something in front of it that was never there while it could be read: a window or a screen still being
 * drawn over a button that lights up at that moment, or over a list the game has just redrawn. keep_covered() cannot help then, the word has changed colour or the previous frame is not like
 * this one. What can: the same word was read at this very place before, and what is missing from it now is hidden
 * by something that is neither its ink nor the colour behind it. A different word in that place would differ from it
 * in those two colours only, and is refused.
 *
 * The Chinese is larger than the English, so a window or a wipe in front of the word must also stay on top just
 * outside it. A picture of the surroundings is kept; whatever has changed there since is in front.
 */
#define MAXPLACE 256
#define MAXBG 8
#define AROUND 4
typedef struct {                          /* where a word has been read */
    int ent, x, y, left, nbg;
    uint32_t col;                          /* the colour it was read in */
    uint32_t bg[MAXBG];
    int x0, y0, x1, y1;                   /* the word with its surroundings, as it was: */
    uint32_t *was;
} Place;
static Place g_place[MAXPLACE];
static int g_nplace, g_placenext;
static uint8_t g_front[GH][GW];          /* what stands in front of a word found this way: it stays on top */
static uint8_t g_ontop[GH][GW];          /* where other words lie over the one being looked for */

static uint32_t g_newbg = 0xFFFFFFFF;    /* what the word being looked for stands on now, if that changed */

static int place_bg(const Place *s, uint32_t c)
{
    if (c == g_newbg) return 1;
    for (int i = 0; i < s->nbg; i++)
        if (s->bg[i] == c) return 1;
    return 0;
}

/* where line `line` starts, from the left of the word's box */
static int line_at(const Entry *e, int line) { return line ? e->o2 : e->o1; }

/* is pixel i of line `line` of the word part of a letter? */
static int place_lit(const Entry *e, int line, int x, int y)
{
    const char *s = line ? e->en2 : e->en;
    int n = line ? e->n2 : e->n;
    if (x / CELL >= n || s[x / CELL] == ' ') return 0;
    return (int)((g_glyph[s[x / CELL] & 127] >> (y * CELL + x % CELL)) & 1);
}

/* remember a word that can be read to the last pixel */
static void place_note(const Match *m)
{
    const Entry *e = &g_ent[m->ent];
    for (int line = 0; line <= (e->n2 != 0); line++)
        for (int y = 0; y < CELL && m->y + line * CELL + y < GH; y++)
            for (int x = 0; x < (line ? e->n2 : e->n) * CELL; x++) {
                int py = m->y + line * CELL + y;
                int px = m->x + line_at(e, line) + x;
                if (C[py][px] || (F[py][px] == m->col) != place_lit(e, line, x, y)) return;
            }
    Place *s = NULL;
    for (int i = 0; i < g_nplace && !s; i++)
        if (g_place[i].ent == m->ent && g_place[i].x == m->x && g_place[i].y == m->y) s = &g_place[i];
    if (!s) {
        s = &g_place[g_placenext];
        g_placenext = (g_placenext + 1) % MAXPLACE;
        if (g_nplace < MAXPLACE) g_nplace++;
    }
    s->ent = m->ent; s->x = m->x; s->y = m->y; s->left = m->left; s->col = m->col; s->nbg = 0;
    for (int line = 0; line <= (e->n2 != 0); line++)
        for (int y = 0; y < CELL && m->y + line * CELL + y < GH; y++)
            for (int x = 0; x < (line ? e->n2 : e->n) * CELL; x++) {
                uint32_t c = F[m->y + line * CELL + y][m->x + line_at(e, line) + x];
                if (c != m->col && !place_bg(s, c) && s->nbg < MAXBG) s->bg[s->nbg++] = c;
            }
    int x1 = m->x + e->w + AROUND, y1 = m->y + ent_height(e) + AROUND;
    s->x0 = m->x > AROUND ? m->x - AROUND : 0;
    s->y0 = m->y > AROUND ? m->y - AROUND : 0;
    s->x1 = x1 < GW ? x1 : GW;
    s->y1 = y1 < GH ? y1 : GH;
    uint32_t *was = realloc(s->was, (size_t)(s->x1 - s->x0) * (s->y1 - s->y0) * 4);
    if (!was) { free(s->was); s->was = NULL; return; }
    s->was = was;
    for (int y = s->y0; y < s->y1; y++, was += s->x1 - s->x0) memcpy(was, F[y] + s->x0, (size_t)(s->x1 - s->x0) * 4);
}

/* something foreign within two pixels: the edge of what is in front may happen to be of the ink or background */
static int near_front(const Place *s, int px, int py, uint32_t col)
{
    for (int y = py - 2; y <= py + 2; y++)
        for (int x = px - 2; x <= px + 2; x++)
            if (x >= 0 && x < GW && y >= 0 && y < GH &&
                (C[y][x] || g_ontop[y][x] || (F[y][x] != col && !place_bg(s, F[y][x])))) return 1;
    return 0;
}

/* is the word of this place there behind something? gives the colour it is written in now */
static int covered_at(const Place *s, uint32_t *out)
{
    const Entry *e = &g_ent[s->ent];
    uint32_t col[8], ink = 0;
    int cnt[8], nc = 0, best = 0;
    for (int line = 0; line <= (e->n2 != 0); line++)
        for (int y = 0; y < CELL && s->y + line * CELL + y < GH; y++)
            for (int x = 0; x < (line ? e->n2 : e->n) * CELL; x++) {
                int px = s->x + line_at(e, line) + x, py = s->y + line * CELL + y;
                uint32_t c = F[py][px];
                if (!place_lit(e, line, x, y) || g_ontop[py][px] || place_bg(s, c)) continue;
                int k = 0;
                while (k < nc && col[k] != c) k++;
                if (k == nc) { if (nc == 8) continue; col[nc] = c; cnt[nc++] = 0; }
                if (++cnt[k] > best) { best = cnt[k]; ink = c; }
            }
    /* A highlight bar changes the ground under a whole row. That is not something in front of the word: taken for
     * one, a longer word remembered here ("SAVANT GUARDS") was found "behind" the bar under the shorter one. */
    uint32_t most = 0;
    int ground = 0, votes = 0, same = 0, inked = 0;
    for (int pass = 0; pass < 2; pass++)         /* the majority colour, then how much of the ground it is */
        for (int line = 0; line <= (e->n2 != 0); line++)
            /* the letters are five rows high, and so is the game's highlight bar */
            for (int y = 0; y < CELL - 1 && s->y + line * CELL + y < GH; y++)
                for (int x = 0; x < (line ? e->n2 : e->n) * CELL; x++) {
                    int px = s->x + line_at(e, line) + x, py = s->y + line * CELL + y;
                    if (place_lit(e, line, x, y) || C[py][px] || g_ontop[py][px]) continue;
                    uint32_t c = F[py][px];
                    if (pass) { ground++; same += c == most; inked += c == ink; }
                    else if (!votes) { most = c; votes = 1; }
                    else votes += c == most ? 1 : -1;
                }
    /* "Letters" in the colour of much of what is around them are no letters, and no word turns black, the colour of
     * the background, that was not black. Such black lettering "found" behind a carried item painted a long gone CANCEL
     * button on the inventory. */
    if (ground && inked * 3 >= ground) return 0;
    if (!(ink & 0xFFFFFF) && (s->col & 0xFFFFFF)) return 0;
    if (most != ink && !place_bg(s, most) && same * 8 >= ground * 7) g_newbg = most;
    int total = 0, seen = 0, hidden = 0, stray = 0, shaped = 0;
    for (int line = 0; line <= (e->n2 != 0); line++)
        for (int y = 0; y < CELL && s->y + line * CELL + y < GH; y++)
            for (int x = 0; x < (line ? e->n2 : e->n) * CELL; x++) {
                int px = s->x + line_at(e, line) + x, py = s->y + line * CELL + y, on = place_lit(e, line, x, y);
                total += on;
                if (C[py][px]) continue;
                if (g_ontop[py][px]) { hidden++; continue; }
                uint32_t c = F[py][px];
                if ((c == ink) == on) {
                    seen += on;
                    /* ground beside a letter: without any of it the "letters" are only one colour all over, black
                     * lettering "read" on the black behind a list */
                    shaped += !on && place_bg(s, c);
                    continue;
                }
                if (c != ink && !place_bg(s, c)) { hidden++; continue; }
                /* on new ground a letter that is not there is simply not there: another word stands here now */
                if (on && c == g_newbg) return 0;
                if (!near_front(s, px, py, ink)) return 0;
                stray += !on;
            }
    /* enough of the lettering shows, and little of its colour where there should be none */
    if (hidden < 3 || seen < 10 || shaped < 10 || seen * 100 < total * 30 || stray * 8 > seen) return 0;
    *out = ink;
    return 1;
}

/* is m only a part of the word of this place ("NINJA" of "NINJA GARB (U)"), or that word itself? */
static int piece_of(const Match *m, const Place *s)
{
    const Entry *e = &g_ent[s->ent], *p = &g_ent[m->ent];
    int dx = m->x - s->x, dy = m->y - s->y;
    if (dy < 0 || dy % CELL) return 0;
    for (int line = 0; line <= (p->n2 != 0); line++) {
        int l = dy / CELL + line, n = line ? p->n2 : p->n;
        if (l > (e->n2 != 0)) return 0;
        int from = dx + line_at(p, line) - line_at(e, l);        /* from the start of that line of the whole */
        if (from < 0 || from % CELL || from / CELL + n > (l ? e->n2 : e->n)) return 0;
        if (memcmp((l ? e->en2 : e->en) + from / CELL, line ? p->en2 : p->en, n)) return 0;
    }
    return 1;
}

static int boxes_meet(const Match *m, const Place *s)
{
    return s->x < m->x + g_ent[m->ent].w && m->x < s->x + g_ent[s->ent].w &&
           s->y < m->y + ent_height(&g_ent[m->ent]) && m->y < s->y + ent_height(&g_ent[s->ent]);
}

/* the words read this frame, but for the one just put first; the name in the hand, if still there, is one of them */
static int in_another_word(int x, int y)
{
    if (!g_cleaned && in_hand_name(x, y)) return 1;
    for (int i = 1; i < g_nmatch; i++) {
        const Match *m = &g_match[i];
        if (x >= m->x && x < m->x + g_ent[m->ent].w && y >= m->y && y < m->y + ent_height(&g_ent[m->ent])) return 1;
    }
    return 0;
}

static void covered_words(void)
{
    memset(g_front, 0, sizeof g_front);
    for (int i = 0; i < g_nmatch; i++)
        if (!at_carried_name(g_match[i].x, g_match[i].y)) place_note(&g_match[i]);
    for (int i = 0; i < g_nplace; i++) {
        const Place *s = &g_place[i];
        const Entry *e = &g_ent[s->ent];
        int w = e->w, h = ent_height(e), blocked = 0;
        /* A word read now that is a part of this one gives way to it. One that holds all of it is what is really
         * there. Any other lies in front of it (the name of a carried item over a button): both are shown. */
        memset(g_ontop, 0, sizeof g_ontop);
        for (int k = 0; k < g_nmatch && !blocked; k++) {
            const Match *m = &g_match[k];
            int mw = g_ent[m->ent].w, mh = ent_height(&g_ent[m->ent]);
            if (!boxes_meet(m, s) || piece_of(m, s)) continue;
            if (m->x <= s->x && m->x + mw >= s->x + w && m->y <= s->y && m->y + mh >= s->y + h) { blocked = 1; continue; }
            for (int y = m->y; y < m->y + mh && y < GH; y++)
                for (int x = m->x; x < m->x + mw && x < GW; x++) g_ontop[y][x] = 1;
        }
        uint32_t ink;
        int here = !blocked && g_nmatch != MAXMATCH && covered_at(s, &ink);
        g_newbg = 0xFFFFFFFF;
        if (!here) continue;
        for (int k = 0; k < g_nmatch; k++)
            if (boxes_meet(&g_match[k], s) && piece_of(&g_match[k], s)) g_match[k--] = g_match[--g_nmatch];
        Match found = { s->ent, s->x, s->y, ink, s->left };
        memmove(g_match + 1, g_match, g_nmatch * sizeof *g_match);  /* first: what is in front is drawn over it */
        g_match[0] = found;
        g_nmatch++;
        /* in front is whatever is not as it was, the letters themselves apart (they may light up) */
        for (int y = s->y0; s->was && y < s->y1; y++)
            for (int x = s->x0; x < s->x1; x++) {
                int dx = x - s->x, dy = y - s->y;
                if (F[y][x] == s->was[(y - s->y0) * (s->x1 - s->x0) + x - s->x0] || in_another_word(x, y)) continue;
                if (F[y][x] == ink && dy >= 0 && dy < h) {
                    int in = dx - line_at(e, dy / CELL);
                    if (in >= 0 && in < (dy < CELL ? e->n : e->n2) * CELL && place_lit(e, dy / CELL, in, dy % CELL)) continue;
                }
                g_front[y][x] = 1;
            }
    }
}
