/*
 * Lines of the message window ("EMMA THRUSTS SPEAR", "HEAD 1 DAMAGE"). Translating them word by word leaves Chinese
 * with English word order and the game's blocky letters for names and numbers in between. Here the whole line is read,
 * rewritten as a Chinese sentence (combat.txt) and drawn with one font at one size, each part in its own colour.
 */
static int g_W, g_H;                         /* size of the window picture */

#define MAXCHARS 40
#define MAXRULE 200
#define MAXPART 40
#define MAXOUT 96

typedef struct { Line at; int n; char ch[MAXCHARS]; uint32_t col[MAXCHARS]; } Text;   /* what the game wrote */
typedef struct { char en[56]; wchar_t zh[64]; } Rule;
typedef struct {
    Line at;
    int len, px, bw, bh;
    wchar_t zh[MAXOUT];
    uint32_t col[MAXOUT];
    int right[MAXOUT];                       /* right edge of each character in the bitmap */
    uint8_t *cov, *edge;
} Sentence;

static Rule g_rule[MAXRULE], g_part[MAXPART];
static int g_nrule, g_npart, g_rules_read;
static Text g_text[MAXLINE];
static int g_ntext;
static Sentence g_sent[MAXLINE];
static int g_nsent;

static void load_rules(void)
{
    long len = 0;
    uint8_t *d = read_file(g_dir, L"combat.txt", &len);
    g_rules_read = 1;
    if (!d) { logf_("cannot read combat.txt"); return; }
    char *p = (char *)d;
    if (len >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3)) p += 3;
    while (*p) {
        char *eol = p + strcspn(p, "\r\n");
        char *next = eol + strspn(eol, "\r\n");
        *eol = 0;
        int part = !strncmp(p, "PART\t", 5);
        if (part) p += 5;
        char *tab = strchr(p, '\t');
        if (*p != '#' && tab && tab > p && tab - p < 56) {
            Rule *r = part ? (g_npart < MAXPART ? &g_part[g_npart] : NULL) : (g_nrule < MAXRULE ? &g_rule[g_nrule] : NULL);
            if (r) {
                memcpy(r->en, p, tab - p);
                r->en[tab - p] = 0;
                if (MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, r->zh, 64) > 0) { if (part) g_npart++; else g_nrule++; }
            }
        }
        p = next;
    }
    free(d);
}

/* every character of a line, the small marks the scanner skips included; 0 if some of it cannot be made out */
static int read_line(const Line *found, Text *t)
{
    Line whole = *found, *at = &whole;
    for (int i = 0; i < g_nmatch; i++) {              /* a word kept from under the pointer may reach further */
        const Match *m = &g_match[i];
        int end = m->x + g_ent[m->ent].n * CELL;
        if (m->y != at->y || g_ent[m->ent].n2 || m->x > at->x1 + CELL || end < at->x0 - CELL) continue;
        if (m->x < at->x0) at->x0 = (int16_t)m->x;
        if (end > at->x1) at->x1 = (int16_t)end;
    }
    int y = at->y, n = (at->x1 - at->x0) / CELL;
    if (n < 1 || n > MAXCHARS) return 0;
    memset(t, 0, sizeof *t);
    t->at = *at;
    t->n = n;
    for (int i = 0; i < g_nmatch; i++) {              /* a word already known may be partly under the pointer */
        const Match *m = &g_match[i];
        const Entry *e = &g_ent[m->ent];
        if (m->y != y || e->n2 || m->x < at->x0 || (m->x - at->x0) % CELL) continue;
        for (int k = 0, c = (m->x - at->x0) / CELL; k < e->n && c < n; k++, c++) { t->ch[c] = e->en[k]; t->col[c] = m->col; }
    }
    uint32_t col = 0;
    for (int i = 0; i < g_nhit[y]; i++)
        if (g_hit[y][i].x == at->x0) col = g_hit[y][i].col;
    for (int c = 0; c < n; c++) {
        int x = at->x0 + c * CELL, covered = 0;
        if (t->ch[c]) { col = t->col[c]; continue; }
        for (int i = 0; i < CELL * CELL; i++) covered |= C[y + i / CELL][x + i % CELL];
        if (covered) return 0;
        for (int i = 0; i < g_nhit[y]; i++)
            if (g_hit[y][i].x == x) { t->ch[c] = (char)g_hit[y][i].ch; col = g_hit[y][i].col; }
        if (!t->ch[c]) {
            uint64_t m = cell_mask(x, y, col);
            if (!m) t->ch[c] = ' ';
            for (int g = 33; !t->ch[c] && g < 127; g++)
                if (g_glyph[g] == m) t->ch[c] = (char)g;
            if (!t->ch[c]) return 0;
        }
        t->col[c] = col;
    }
    return 1;
}

/* the line read before is still there although the pointer is on it */
static int still_text(const Text *t)
{
    int covered = 0, odd = 0, lit = 0, y = t->at.y;
    for (int c = 0; c < t->n; c++) {
        uint64_t g = t->ch[c] == ' ' ? 0 : g_glyph[t->ch[c] & 127];
        for (int i = 0; i < CELL * CELL; i++) {
            int px = t->at.x0 + c * CELL + i % CELL, py = y + i / CELL, on = (int)((g >> i) & 1);
            if (C[py][px]) { covered++; continue; }
            if ((F[py][px] == t->col[c]) != on) {
                if (g_pseen || px < g_px - 12 || px > g_px + 24 || py < g_py - 12 || py > g_py + 24) return 0;
                odd++;
                continue;
            }
            lit += on;
        }
    }
    if (t->at.x0 >= CELL && hit_at(y, t->at.x0 - CELL, t->col[0])) return 0;
    if (hit_at(y, t->at.x1, t->col[t->n - 1])) return 0;
    return (covered || odd) && odd <= 30 && lit >= 6;
}

typedef struct { int from, to; } Word;                  /* character positions */
typedef struct { int nword; Word word[MAXCHARS / 2 + 1]; int a[5], b[5], head[5], tail[5], literal; } Parse;   /* a..b: words bound to {} */

static const char *g_slot[5] = { "{who}", "{x}", "{n}", "{part}", "{item}" };

static const wchar_t *part_name(const Text *t, int from, int to)
{
    for (int i = 0; i < g_npart; i++)
        if ((int)strlen(g_part[i].en) == to - from && !memcmp(g_part[i].en, t->ch + from, to - from)) return g_part[i].zh;
    return NULL;
}

static int match_rule(const Text *t, const char *pat, int w, Parse *p)
{
    while (*pat == ' ') pat++;
    if (!*pat) return w == p->nword;
    if (w >= p->nword) return 0;
    int len = (int)strcspn(pat, " ");
    for (int s = 0; s < 5; s++) {
        int n = (int)strlen(g_slot[s]), head = 0;     /* punctuation may be stuck on: "({who}", "{item}?" */
        while (head + n <= len && memcmp(pat + head, g_slot[s], n)) head++;
        int tail = len - head - n;
        if (tail < 0 || memcmp(t->ch + p->word[w].from, pat, head)) continue;
        for (int end = w + 1; end <= p->nword; end++) {
            int from = p->word[w].from + head, to = p->word[end - 1].to - tail, ok = 1;
            if (to <= from || memcmp(t->ch + to, pat + head + n, tail)) continue;
            if (s == 2) {
                ok = end == w + 1;
                for (int i = from; ok && i < to; i++) ok = t->ch[i] >= '0' && t->ch[i] <= '9';
            }
            if (s == 3) ok = part_name(t, from, to) != NULL;
            if (!ok) continue;
            p->a[s] = w; p->b[s] = end; p->head[s] = head; p->tail[s] = tail;
            if (match_rule(t, pat + len, end, p)) return 1;
        }
        return 0;
    }
    if (p->word[w].to - p->word[w].from != len || memcmp(pat, t->ch + p->word[w].from, len)) return 0;
    if (!match_rule(t, pat + len, w + 1, p)) return 0;
    p->literal = w;                                    /* the first fixed word gives the colour of the sentence */
    return 1;
}

static void add_wide(Sentence *s, const wchar_t *w, uint32_t col)
{
    for (; *w && s->len < MAXOUT - 2; w++) { s->col[s->len] = col; s->zh[s->len++] = *w; }
}

static void add_chars(Sentence *s, const Text *t, int from, int to)
{
    for (int i = from; i < to && s->len < MAXOUT - 2; i++) { s->col[s->len] = t->col[i]; s->zh[s->len++] = (unsigned char)t->ch[i]; }
}

/* a name or thing: characters' names are written in white and stay as typed, unless the line says it is a thing */
static void add_name(Sentence *s, const Text *t, int from, int to, int thing)
{
    if (to - from > 1 && t->ch[from] == '?') {
        /* an unidentified thing has its own word: "?SWORD" is not the skill SWORD behind a question mark */
        for (int i = 0; i < g_nent; i++)
            if (!g_ent[i].n2 && g_ent[i].n == to - from && !memcmp(g_ent[i].en, t->ch + from, to - from)) {
                add_wide(s, g_ent[i].zh, t->col[from]);
                return;
            }
        add_chars(s, t, from, from + 1); from++;
    }
    if (thing || (t->col[from] & 0xF0F0F0) != 0xF0F0F0)
        for (int i = 0; i < g_nent; i++)
            if (!g_ent[i].n2 && g_ent[i].n == to - from && !memcmp(g_ent[i].en, t->ch + from, to - from)) {
                add_wide(s, g_ent[i].zh, t->col[from]);
                return;
            }
    add_chars(s, t, from, to);
}

/* no space between Chinese characters, one space between Chinese and letters or figures */
static void tidy_spaces(Sentence *s)
{
    wchar_t zh[MAXOUT];
    uint32_t col[MAXOUT];
    int n = 0;
    for (int i = 0; i < s->len; i++) {
        wchar_t c = s->zh[i];
        if (c == ' ' && n && zh[n - 1] == ',' && i + 1 < s->len && s->zh[i + 1] > 127) { zh[n - 1] = 0xFF0C; continue; }
        if (c == ' ') {
            if (!n || i + 1 >= s->len || zh[n - 1] > 127 || s->zh[i + 1] > 127) {
                int latin = n && i + 1 < s->len && (zh[n - 1] < 128 || s->zh[i + 1] < 128);
                int punct = n && i + 1 < s->len && ((zh[n - 1] >= 0x3000 && zh[n - 1] < 0x3040) || zh[n - 1] >= 0xFF00 ||
                                                    s->zh[i + 1] >= 0xFF00);
                if (!latin || punct) continue;
            }
        } else if (n && zh[n - 1] != ' ') {
            int cjk0 = zh[n - 1] >= 0x3400 && zh[n - 1] < 0xA000, cjk1 = c >= 0x3400 && c < 0xA000;
            if (((cjk0 && c < 128 && iswalnum(c)) || (cjk1 && zh[n - 1] < 128 && iswalnum(zh[n - 1]))) && n < MAXOUT - 2) {
                col[n] = s->col[i]; zh[n++] = ' ';
            }
        }
        if (n < MAXOUT - 1) { col[n] = s->col[i]; zh[n++] = c; }
    }
    zh[n] = 0;
    memcpy(s->zh, zh, (n + 1) * sizeof *zh);
    memcpy(s->col, col, n * sizeof *col);
    s->len = n;
}

/* the Chinese of rule r for a line it matched */
static void apply_rule(const Text *t, const Parse *p, int r, Sentence *s)
{
    uint32_t col = t->col[p->word[p->literal < 0 ? 0 : p->literal].from];
    for (const wchar_t *z = g_rule[r].zh; *z && s->len < MAXOUT - 2;) {
        int slot = -1;
        for (int k = 0; k < 5 && slot < 0; k++) {
            int n = 0;
            while (g_slot[k][n] && z[n] == (wchar_t)g_slot[k][n]) n++;
            if (!g_slot[k][n]) { slot = k; z += n; }
        }
        if (slot < 0) { wchar_t one[2] = { *z++, 0 }; add_wide(s, one, col); continue; }
        int from = p->word[p->a[slot]].from + p->head[slot], to = p->word[p->b[slot] - 1].to - p->tail[slot];
        if (p->head[slot]) { wchar_t open[8] = { 0 }; for (int i = 0; i < p->head[slot] && i < 7; i++) open[i] = (unsigned char)t->ch[from - p->head[slot] + i]; if (wcscmp(open, L"(")) add_wide(s, open, col); }
        if (slot == 2) add_chars(s, t, from, to);
        else if (slot == 3) add_wide(s, part_name(t, from, to), t->col[from]);
        else add_name(s, t, from, to, slot == 4);
    }
    tidy_spaces(s);
}

static int make_sentence(const Text *t, Sentence *s)
{
    Parse p = { 0 };
    for (int i = 0; i < t->n;) {
        if (t->ch[i] == ' ') { i++; continue; }
        int from = i;
        while (i < t->n && t->ch[i] != ' ') i++;
        p.word[p.nword].from = from;
        p.word[p.nword++].to = i;
    }
    if (p.nword == 1) {
        /* a single word is drawn well enough where it stands, except a character's name among translated lines:
         * it takes the same font as the rest */
        int others = 0;
        if ((t->col[0] & 0xF0F0F0) != 0xF0F0F0) return 0;
        for (int i = 0; i < g_nmatch; i++) {
            const Match *m = &g_match[i];
            if (m->y == t->at.y && m->x >= t->at.x0 && m->x < t->at.x1) return 0;
            if (m->y >= MSGTOP && m->x >= 40 && m->x < 230) others = 1;      /* not the classes beside the window */
        }
        if (!others) return 0;
        s->at = t->at;
        s->len = 0;
        add_chars(s, t, 0, t->n);
        s->zh[s->len] = 0;
        return 1;
    }
    for (int i = 0; i < g_nmatch; i++)                  /* and so is a line that is one entry: a button, a title */
        if (g_match[i].y == t->at.y && g_match[i].x == t->at.x0 && g_ent[g_match[i].ent].n == t->n && !g_ent[g_match[i].ent].n2)
            return 0;
    s->at = t->at;
    s->len = 0;
    for (int r = 0; r < g_nrule; r++) {
        p.literal = -1;
        if (!match_rule(t, g_rule[r].en, 0, &p)) continue;
        apply_rule(t, &p, r, s);
        return 1;
    }
    /* no sentence for it: the words recognised on screen, the rest as written, closely set */
    int used = 0;
    for (int w = 0; w < p.nword; w++) {
        int x = t->at.x0 + p.word[w].from * CELL, m = -1;
        for (int i = 0; i < g_nmatch; i++)
            if (g_match[i].y == t->at.y && g_match[i].x == x && !g_ent[g_match[i].ent].n2) m = i;
        if (w) add_wide(s, L" ", t->col[p.word[w].from]);
        if (m < 0) { add_chars(s, t, p.word[w].from, p.word[w].to); continue; }
        add_wide(s, g_ent[g_match[m].ent].zh, g_match[m].col);
        used = 1;
        int end = p.word[w].from + g_ent[g_match[m].ent].n;
        while (w + 1 < p.nword && p.word[w + 1].from < end) w++;
    }
    tidy_spaces(s);
    return used;
}

static void plan_messages(void)
{
    static Text now[MAXLINE];
    Line line[MAXLINE];
    int n = find_lines(line), count = 0;
    if (!g_rules_read) load_rules();
    for (int k = 0; k < g_ntext; k++)
        if (still_text(&g_text[k])) now[count++] = g_text[k];
    for (int l = 0; l < n && count < MAXLINE; l++) {
        int kept = 0;
        for (int k = 0; k < count; k++) kept |= now[k].at.y == line[l].y;
        if (!kept && read_line(&line[l], &now[count])) count++;
    }
    memcpy(g_text, now, count * sizeof *now);
    g_ntext = count;
    g_nsent = 0;
    for (int k = 0; k < count; k++) {
        static Sentence s;
        if (!make_sentence(&g_text[k], &s)) continue;
        Sentence *d = &g_sent[g_nsent++];
        int same = d->cov && d->len == s.len && !memcmp(d->zh, s.zh, s.len * sizeof *s.zh);
        d->at = s.at;
        memcpy(d->col, s.col, sizeof s.col);
        if (!same) {
            memcpy(d->zh, s.zh, sizeof s.zh);
            d->len = s.len;
            free(d->cov); free(d->edge);
            d->cov = d->edge = NULL;
        }
    }
}

/* is this word part of a line that is drawn as a sentence? */
static int in_sentence(const Match *m)
{
    for (int i = 0; i < g_nsent; i++)
        if (m->y == g_sent[i].at.y && m->x >= g_sent[i].at.x0 && m->x < g_sent[i].at.x1) return 1;
    return 0;
}

static void draw_sentences(uint8_t *dst, int pitch, int px)
{
    for (int i = 0; i < g_nsent; i++) {
        Sentence *s = &g_sent[i];
        if (!s->cov || s->px != px) {
            free(s->cov); free(s->edge);
            render_text(s->zh, s->len, px, &s->cov, &s->edge, &s->bw, &s->bh, s->right);
            s->px = px;
        }
        int x0 = (s->at.x0 + s->at.x1) * g_W / (2 * GW) - s->bw / 2;
        int y0 = (s->at.y * 2 + CELL - 1) * g_H / (2 * GH) - s->bh / 2;
        retain_note(s->at.x0, s->at.y, s->at.x1, s->at.y + CELL, x0, y0, x0 + s->bw, y0 + s->bh);
        for (int y = 0; y < s->bh; y++) {
            int ty = y0 + y;
            if (ty < 0 || ty >= g_H) continue;
            uint32_t *row = (uint32_t *)(dst + ty * pitch);
            for (int x = 0, c = 0; x < s->bw; x++) {
                int tx = x0 + x;
                while (c + 1 < s->len && x >= s->right[c]) c++;
                if (tx < 0 || tx >= g_W) continue;
                int ea = s->edge[y * s->bw + x], ca = s->cov[y * s->bw + x];
                if (!ea) continue;
                row[tx] = blend(blend(row[tx], 0x3C2800, ea * 230 / 255), s->col[c], ca);
            }
        }
    }
}
