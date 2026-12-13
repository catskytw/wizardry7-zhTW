/*
 * Two panels in the corners beside the movement pad.
 *   left:  a log of what has been written on screen (story, talk, fighting, events), scrolled with the mouse wheel
 *   right: a map of the squares the party has walked, read live from the game's memory (read only); it can be
 *          dragged to look elsewhere, and comes back to the party on a right click or the party's next step
 * F7 or ` shows and hides them. They are put away for the whole of a fight, and whenever the game uses a corner itself.
 *
 * Where the game keeps its position and map data was learned from the notes of the automappers by
 * DungeonCrawl-Classics (Wizardry67_AutomapMod) and bleggett (wiz67-automapper); the code here is our own.
 * Included by sdl_proxy.c after story.h.
 */
#define PANEL_TOP 156                       /* game rows: below the party panels */
#define PANEL_W 53                          /* game columns on either side of the movement pad */

#define g_panels g_panels_cfg
#define g_logsize g_logsize_cfg

static int g_fight;                          /* from the first sign of a fight until the movement pad is back */

/* ------------------------------------------------------------------ canvas: a GDI bitmap blitted as it is */
typedef struct { HDC dc; HBITMAP bmp; uint32_t *bits; int w, h; } Canvas;

static void canvas_size(Canvas *c, int w, int h)
{
    if (c->dc && c->w == w && c->h == h) return;
    if (c->dc) { DeleteDC(c->dc); DeleteObject(c->bmp); }
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB } };
    c->dc = CreateCompatibleDC(NULL);
    c->bmp = CreateDIBSection(c->dc, &bi, DIB_RGB_COLORS, (void **)&c->bits, NULL, 0);
    SelectObject(c->dc, c->bmp);
    SetBkMode(c->dc, TRANSPARENT);
    c->w = w; c->h = h;
}

static void box(Canvas *c, int x0, int y0, int x1, int y1, COLORREF col)
{
    RECT r = { x0, y0, x1, y1 };
    HBRUSH b = CreateSolidBrush(col);
    FillRect(c->dc, &r, b);
    DeleteObject(b);
}

static HFONT panel_font(int px, int weight)
{
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, g_fontface);
}

static void write_at(Canvas *c, int x, int y, const wchar_t *s, int n, COLORREF col)
{
    SetTextColor(c->dc, col);
    TextOutW(c->dc, x, y, s, n < 0 ? (int)wcslen(s) : n);
}

#define COL_BACK RGB(10, 10, 18)
#define COL_GOLD RGB(190, 160, 40)

static void frame_canvas(Canvas *c)
{
    box(c, 0, 0, c->w, c->h, COL_GOLD);
    box(c, 2, 2, c->w - 2, c->h - 2, COL_BACK);
}

static void canvas_blit(const Canvas *c, uint8_t *dst, int pitch, int x0, int y0)
{
    GdiFlush();
    for (int y = 0; y < c->h && y0 + y < g_H; y++)
        memcpy(dst + (y0 + y) * pitch + x0 * 4, c->bits + y * c->w, (size_t)(x0 + c->w > g_W ? g_W - x0 : c->w) * 4);
}

/* ------------------------------------------------------------------ the log */
#define LOG_MAX 300
#define LOG_ROWS 3000
enum { K_STORY, K_TALK, K_FIGHT, K_EVENT, K_HINT };
typedef struct { int kind; DWORD at; wchar_t *text; } LogItem;
static LogItem g_log[LOG_MAX];
static int g_nlog, g_scroll, g_log_version = 1;

static const wchar_t *g_kind_name[5] = { L"劇情", L"對話", L"戰鬥", L"事件", L"提示" };
static const COLORREF g_kind_col[5] = { RGB(255, 232, 110), RGB(150, 232, 140), RGB(255, 142, 120), RGB(130, 208, 255),
                                        RGB(190, 160, 40) };

static void log_file(int kind, const wchar_t *text)
{
    wchar_t path[MAX_PATH];
    char u[2200];
    _snwprintf(path, MAX_PATH, L"%ls\\messages.txt", g_dir);
    FILE *f = _wfopen(path, L"ab");
    if (!f) return;
    fseek(f, 0, SEEK_END);                  /* in append mode the position is only known after this */
    if (!ftell(f))fputs("\xEF\xBB\xBF", f);
    WideCharToMultiByte(CP_UTF8, 0, g_kind_name[kind], -1, u, 32, NULL, NULL);
    fprintf(f, "[%s] ", u);
    if (WideCharToMultiByte(CP_UTF8, 0, text, -1, u, sizeof u, NULL, NULL)) fprintf(f, "%s\r\n", u);
    fclose(f);
}

static void log_add(int kind, const wchar_t *text, DWORD now)
{
    if (g_nlog == LOG_MAX) {
        free(g_log[0].text);
        memmove(g_log, g_log + 1, (--g_nlog) * sizeof *g_log);
    }
    LogItem *e = &g_log[g_nlog++];
    e->kind = kind; e->at = now; e->text = _wcsdup(text);
    g_log_version++;
    if (kind != K_HINT) log_file(kind, text);
}

static int has_any(const wchar_t *text, const wchar_t *const *words, int n)
{
    for (int i = 0; i < n; i++)
        if (wcsstr(text, words[i])) return 1;
    return 0;
}

static int kind_of(const wchar_t *text, DWORD now)
{
    static const wchar_t *gain[] = { L"經驗", L"生命值", L"升級", L"提升", L"學會", L"獲得", L"找到" };
    static const wchar_t *fight[] = { L"命中", L"打中", L"傷害", L"死了", L"穿透", L"攻擊", L"突刺", L"施放", L"彈奏",
                                      L"射擊", L"抓來", L"咬來", L"擲出", L"猛砸", L"踢擊", L"敵人", L"擊敗", L"對戰" };
    if (has_any(text, gain, sizeof gain / sizeof *gain)) return K_EVENT;
    if (has_any(text, fight, sizeof fight / sizeof *fight)) return K_FIGHT;
    /* the name of the target and the like follow closely on a line of the fight */
    if (g_nlog && g_log[g_nlog - 1].kind == K_FIGHT && now - g_log[g_nlog - 1].at < 3000) return K_FIGHT;
    return K_EVENT;
}

/* the yellow face of a button or window behind this place? */
static int on_yellow(int x, int y)
{
    uint32_t c = F[y][x < 0 ? 0 : x];
    return (c >> 16 & 0xFF) > 150 && (c >> 8 & 0xFF) > 110 && (c & 0xFF) < 70;
}

/* is the party on screen, with the corners left to us? */
static int party_view(void)
{
    for (int i = 0; i < g_nmatch; i++) {
        const Match *m = &g_match[i];
        if ((m->x == 9 || m->x == 261) && (m->y == 56 || m->y == 101 || m->y == 146)) return 1;
    }
    return 0;
}

/* a window reaching into a corner (casting a spell) shows as one colour running down the corner's inner edge */
static int edge_covered(void)
{
    static const int col[6] = { PANEL_W - 3, PANEL_W - 2, PANEL_W - 1, GW - PANEL_W, GW - PANEL_W + 1, GW - PANEL_W + 2 };
    for (int k = 0; k < 6; k++)
        for (int y = PANEL_TOP; y < PANEL_TOP + (GH - PANEL_TOP) / 2; y++) {
            uint32_t c = F[y][col[k]] & 0xFFFFFF;
            int n = 0;
            if (!c) continue;
            for (int v = PANEL_TOP; v < GH; v++) n += (F[v][col[k]] & 0xFFFFFF) == c;
            if (n >= 28) return 1;
        }
    return 0;
}

/* the movement pad is on screen: two bright rails along the bottom with a dark strip between them */
static int pad_shown(void)
{
    int a = 0, b = 0, c = 0;
    for (int x = 56; x < 264; x++) { a += on_yellow(x, 196); b += on_yellow(x, 197); c += on_yellow(x, 198); }
    return a > 190 && b < 100 && c > 190;
}

/* the menus of a fight come and go between one character and the next: the panels must not pop up in between */
static void fight_watch(void)
{
    static const char *const sign[] = { "-VS-", "AN ENCOUNTER!", "FINAL ORDERS", "START FIGHTING" };
    for (int i = 0; i < g_nmatch; i++)
        for (int k = 0; k < (int)(sizeof sign / sizeof *sign); k++)
            if (!strcmp(g_ent[g_match[i].ent].en, sign[k])) { g_fight = 1; return; }
    if (g_fight && pad_shown()) g_fight = 0;
}

static int corners_free(void)
{
    if (edge_covered()) return 0;
    for (int i = 0; i < g_nmatch; i++) {
        const Match *m = &g_match[i];
        if (m->y + ent_height(&g_ent[m->ent]) > PANEL_TOP && (m->x < PANEL_W || m->x + g_ent[m->ent].w > GW - PANEL_W))
            return 0;
    }
    for (int y = PANEL_TOP; y <= GH - CELL; y++) {          /* buttons we have no words for */
        int pairs = 0;
        for (int i = 0; i + 1 < g_nhit[y]; i++) {
            const Hit *a = &g_hit[y][i], *b = &g_hit[y][i + 1];
            if ((a->x < PANEL_W - CELL || a->x >= GW - PANEL_W) && b->x == a->x + CELL && b->col == a->col &&
                a->ch >= 'A' && a->ch <= 'Z' && b->ch >= 'A' && b->ch <= 'Z') pairs++;
        }
        if (pairs >= 2) return 0;
    }
    for (int i = 0; i < s_nblock; i++)
        if (s_block[i].y1 > PANEL_TOP && (s_block[i].x0 < PANEL_W || s_block[i].x1 > GW - PANEL_W)) return 0;
    return 1;
}

typedef struct { int y; wchar_t text[MAXOUT]; } Shown;

/* take what is new on this frame into the log */
static void log_collect(DWORD now)
{
    static Shown before[16], here[16];
    static int nbefore, hinted;
    int n = 0, menu = 0;

    if (!hinted) {
        hinted = 1;
        log_add(K_HINT, L"按 F7 或 ` 鍵（1 的左邊）顯示或收起這兩個視窗。滾輪翻看紀錄，地圖可以拖動。", now);
    }

    static wchar_t was[3][600];              /* the paragraphs that were on screen the last time */
    static int nwas;
    for (int i = 0; i < s_nblock; i++) {
        static wchar_t one[600];
        const wchar_t *zh = s_block[i].zh;
        if (s_block[i].sign) {                   /* the lines of a sign as one */
            wcscpy(one, zh);
            for (wchar_t *z = one; *z; z++) if (*z == L'\n') *z = L' ';
            zh = one;
        }
        int old = 0;                             /* still there, or gone and back in a moment */
        for (int k = 0; k < nwas; k++) old |= !wcscmp(was[k], zh);
        for (int k = g_nlog - 1; !old && k >= 0 && k >= g_nlog - 4; k--)
            old = now - g_log[k].at < 5000 && !wcscmp(g_log[k].text, zh);
        if (old) continue;
        int last = -1;
        for (int k = g_nlog - 1; k >= 0 && last < 0; k--)
            if (g_log[k].kind == K_STORY || g_log[k].kind == K_TALK) last = k;
        int kind = s_block[i].sign ? K_EVENT : wcschr(L"「『“\"", zh[0]) && zh[0] ? K_TALK : K_STORY;
        if (last >= 0 && !wcscmp(g_log[last].text, zh) && (last == g_nlog - 1 || now - g_log[last].at < 5000)) continue;
        if (last >= 0 && last == g_nlog - 1 && now - g_log[last].at < 5000 && wcslen(g_log[last].text) >= 4 &&
            !wcsncmp(zh, g_log[last].text, wcslen(g_log[last].text))) {        /* more of it has appeared */
            free(g_log[last].text);
            g_log[last].text = _wcsdup(zh);
            g_log_version++;
            continue;
        }
        log_add(kind, zh, now);
    }
    nwas = s_nblock < 3 ? s_nblock : 3;
    for (int i = 0; i < nwas; i++) {
        wcsncpy(was[i], s_block[i].zh, 599); was[i][599] = 0;
        for (wchar_t *z = was[i]; s_block[i].sign && *z; z++) if (*z == L'\n') *z = L' ';
    }

    if (!party_view() || !corners_free()) { nbefore = 0; return; }
    for (int i = 0; i < g_nmatch; i++) {
        const Match *m = &g_match[i];
        if (m->y >= MSGTOP && m->x >= 40 && m->x < GW - 40 && on_yellow(m->x - 2, m->y + 2)) menu = 1;
    }
    for (int i = 0; !menu && i < g_nsent && n < 16; i++) {
        here[n].y = g_sent[i].at.y;
        wcsncpy(here[n].text, g_sent[i].zh, MAXOUT - 1);
        here[n++].text[MAXOUT - 1] = 0;
    }
    for (int i = 0; !menu && i < g_nmatch && n < 16; i++) {       /* single words: "命中！", the target's name */
        const Match *m = &g_match[i];
        const Entry *e = &g_ent[m->ent];
        if (m->y < MSGTOP || e->n2 || m->x < 40 || m->x + e->w > GW - 40 || abs(2 * m->x + e->w - GW) > 12 ||
            in_sentence(m) || !strcmp(e->en, "-VS-")) continue;
        here[n].y = m->y;
        wcsncpy(here[n].text, e->zh, MAXOUT - 1);
        here[n++].text[MAXOUT - 1] = 0;
    }
    for (int a = 0; a < n; a++)                                   /* top to bottom */
        for (int b = a + 1; b < n; b++)
            if (here[b].y < here[a].y) { static Shown t; t = here[a]; here[a] = here[b]; here[b] = t; }
    for (int i = 0; i < n; i++) {
        int old = 0;
        for (int k = 0; k < nbefore; k++) old |= before[k].y == here[i].y && !wcscmp(before[k].text, here[i].text);
        for (int k = g_nlog - 1; !old && k >= 0 && k >= g_nlog - 4; k--)    /* gone and back in a blink */
            old = now - g_log[k].at < 300 && !wcscmp(g_log[k].text, here[i].text);
        if (!old) log_add(kind_of(here[i].text, now), here[i].text, now);
    }
    memcpy(before, here, n * sizeof *here);
    nbefore = n;
}

static void log_render(Canvas *c, int px)
{
    static struct { int item, from, len; } row[LOG_ROWS];
    static int nrow, built, built_px, built_w;
    int head = px + 3, lineh = px + 3, visible = (c->h - head - 5) / lineh, maxw = c->w - 17;
    HFONT font = panel_font(px, FW_NORMAL), small = panel_font(px * 7 / 8, FW_BOLD);
    HGDIOBJ old = SelectObject(c->dc, font);
    if (built != g_log_version || built_px != px || built_w != c->w) {
        int was = nrow;
        nrow = 0;
        for (int i = 0; i < g_nlog; i++) {
            const wchar_t *t = g_log[i].text;
            int len = (int)wcslen(t);
            for (int from = 0; from < len && nrow < LOG_ROWS;) {
                int fit = 0;
                SIZE sz;
                GetTextExtentExPointW(c->dc, t + from, len - from, maxw, &fit, NULL, &sz);
                if (fit < 1) fit = 1;
                if (from + fit < len && no_line_start(t[from + fit]) && fit > 1) fit--;
                row[nrow].item = i; row[nrow].from = from; row[nrow++].len = fit;
                from += fit;
            }
        }
        if (g_scroll && nrow > was) g_scroll += nrow - was;       /* reading back: the page stays put */
        built = g_log_version; built_px = px; built_w = c->w;
    }
    if (g_scroll > nrow - visible) g_scroll = nrow - visible;
    if (g_scroll < 0) g_scroll = 0;

    frame_canvas(c);
    SelectObject(c->dc, small);
    write_at(c, 7, 3, g_scroll ? L"紀錄 ▲" : L"紀錄", -1, COL_GOLD);
    int x = c->w - 6;
    for (int k = 3; k >= 0; k--) {
        SIZE sz;
        GetTextExtentPoint32W(c->dc, g_kind_name[k], 2, &sz);
        x -= sz.cx;
        write_at(c, x, 3, g_kind_name[k], 2, g_kind_col[k]);
        x -= 5;
    }
    box(c, 4, head + 2, c->w - 4, head + 3, COL_GOLD);
    SelectObject(c->dc, font);
    int first = nrow - visible - g_scroll;
    if (first < 0) first = 0;
    for (int i = 0; i < visible && first + i < nrow; i++) {
        const LogItem *e = &g_log[row[first + i].item];
        int y = head + 4 + i * lineh;
        if (!row[first + i].from) box(c, 3, y + 4, 5, y + lineh - 3, g_kind_col[e->kind]);    /* a new entry */
        write_at(c, 8, y, e->text + row[first + i].from, row[first + i].len, g_kind_col[e->kind]);
    }
    if (nrow > visible) {                       /* a scroll bar: there is more than fits */
        int top = head + 5, tall = c->h - 4 - top, thumb = tall * visible / nrow;
        if (thumb < 10) thumb = 10;
        int at = top + (tall - thumb) * first / (nrow - visible);
        box(c, c->w - 7, top, c->w - 4, c->h - 4, RGB(45, 40, 30));
        box(c, c->w - 7, at, c->w - 4, at + thumb, COL_GOLD);
    }
    SelectObject(c->dc, old);
    DeleteObject(font); DeleteObject(small);
}

/* ------------------------------------------------------------------ the game's own data, read only */
static const uint8_t *g_ds_test;            /* the test harness gives a saved copy of the data segment */

static int is_data_segment(const uint8_t *ds)
{
    return !memcmp(ds + 0xB74, "INSERT SAVEGAME", 15) && !memcmp(ds + 0xC18, "VMAZE", 5);
}

/* DS.EXE's data segment inside the memory DOSBox set aside for the DOS machine */
static const uint8_t *guest_data(void)
{
    static const uint8_t *ds;
    static DWORD tried;
    static uint8_t buf[0x100000];
    if (g_ds_test) return g_ds_test;
    if (ds && is_data_segment(ds)) return ds;
    ds = NULL;
    DWORD now = GetTickCount();
    if (tried && now - tried < 5000) return NULL;
    tried = now;
    MEMORY_BASIC_INFORMATION m;
    for (uint8_t *a = NULL; !ds && VirtualQuery(a, &m, sizeof m) == sizeof m;) {
        uint8_t *base = m.BaseAddress, *next = base + m.RegionSize;
        if (m.State == MEM_COMMIT && m.Type == MEM_PRIVATE && m.RegionSize >= 0x100000 &&
            (m.Protect == PAGE_READWRITE || m.Protect == PAGE_EXECUTE_READWRITE)) {
            for (size_t at = 0; !ds && at < m.RegionSize; at += sizeof buf - 0x200) {
                size_t want = m.RegionSize - at < sizeof buf ? m.RegionSize - at : sizeof buf;
                SIZE_T got = 0;
                if (base + at == buf || !ReadProcessMemory(GetCurrentProcess(), base + at, buf, want, &got)) break;
                for (size_t i = 0; i + 0x100 < got; i++) {
                    if (buf[i] != 'I' || memcmp(buf + i, "INSERT SAVEGAME", 15) || memcmp(buf + i + 0xA4, "VMAZE", 5)) continue;
                    if (at + i < 0xB74 || at + i - 0xB74 + 0x10000 > m.RegionSize) continue;
                    ds = base + at + i - 0xB74;
                    logf_("game data found at %p", ds);
                    break;
                }
                if (want < sizeof buf) break;
            }
        }
        if (next <= a) break;
        a = next;
    }
    return ds;
}

typedef struct {
    int ok, kit, level, quadrant, x, y, dir;
    uint8_t qsx[16], qsy[16], walked[128], top[512], right[512], feature[768], facing[256], dark[128];
} MapState;
static MapState g_map;

static void map_read(MapState *s)
{
    memset(s, 0, sizeof *s);
    const uint8_t *ds = guest_data();
    if (!ds) return;
#define WORD_AT(o) (ds[o] | ds[(o) + 1] << 8)
    int md = WORD_AT(0xE14);
    s->level = WORD_AT(0x830C);
    s->quadrant = WORD_AT(0x8F3E);
    s->x = WORD_AT(0x8F42);
    s->y = WORD_AT(0x8F40);
    s->dir = WORD_AT(0x82EE) & 3;
    if (md < 0x1000 || md + 0xA30 > 0x10000 || s->level >= 32 || s->quadrant >= 16 || s->x >= 8 || s->y >= 8) return;
    memcpy(s->top, ds + md + 0x90, sizeof s->top);
    memcpy(s->right, ds + md + 0x290, sizeof s->right);
    memcpy(s->qsx, ds + md + 0x490, 16);
    memcpy(s->qsy, ds + md + 0x4A0, 16);
    memcpy(s->feature, ds + md + 0x4B0, sizeof s->feature);
    memcpy(s->facing, ds + md + 0x7B0, sizeof s->facing);
    memcpy(s->dark, ds + md + 0x8B0, sizeof s->dark);
    memcpy(s->walked, ds + 0x8AFE, sizeof s->walked);
    int people = WORD_AT(0x69C8);                  /* anyone carrying the Journey Map Kit (item 411)? */
    for (int c = 0; c < people && c < 8; c++)
        for (int k = 0; k < 20; k++) s->kit |= WORD_AT(0x5BF4 + c * 0x248 + 0x40 + k * 12) == 411;
#undef WORD_AT
    s->ok = 1;
}

static int packed(const uint8_t *a, int i, int bits)
{
    int at = i * bits, v = a[at / 8];
    if (at % 8 + bits > 8) v |= a[at / 8 + 1] << 8;
    return v >> (at % 8) & ((1 << bits) - 1);
}

/* the square at world position (x,y): index into the map arrays, -1 outside */
static int square_at(const MapState *s, int x, int y)
{
    for (int q = 0; q < 16; q++) {
        int col = x - s->qsx[q], row = y - s->qsy[q];
        if (col >= 0 && col < 8 && row >= 0 && row < 8) return q * 64 + row * 8 + col;
    }
    return -1;
}

/* one side of a square: along x if flat, from (x,y) for n pixels */
static void side(Canvas *c, int type, int x, int y, int n, int flat)
{
    if (type == 0 || type == 1 || type == 5) return;                 /* open */
    int t = 2;
    COLORREF col = type == 6 ? RGB(200, 130, 255) : RGB(232, 226, 210);
    box(c, x, y, x + (flat ? n + t : t), y + (flat ? t : n + t), col);
    if (type == 3)                                                  /* a door */
        box(c, x + (flat ? n / 4 : -1), y + (flat ? -1 : n / 4), x + (flat ? n - n / 4 : t + 1), y + (flat ? t + 1 : n - n / 4),
            RGB(255, 160, 50));
}

static void triangle(Canvas *c, int cx, int cy, int r, int dir, COLORREF col)
{
    static const int p[4][6] = { { 0, -1, -1, 1, 1, 1 }, { 1, 0, -1, -1, -1, 1 }, { 0, 1, -1, -1, 1, -1 }, { -1, 0, 1, -1, 1, 1 } };
    POINT pt[3];
    for (int i = 0; i < 3; i++) { pt[i].x = cx + p[dir][2 * i] * r; pt[i].y = cy + p[dir][2 * i + 1] * r; }
    HBRUSH b = CreateSolidBrush(col);
    HGDIOBJ ob = SelectObject(c->dc, b), op = SelectObject(c->dc, GetStockObject(NULL_PEN));
    Polygon(c->dc, pt, 3);
    SelectObject(c->dc, ob); SelectObject(c->dc, op);
    DeleteObject(b);
}

static int g_pan_x, g_pan_y;                 /* how far the map has been dragged, window pixels */

static int square_size(void)
{
    int size = 12 * g_H / 960;
    return size < 6 ? 6 : size;
}

static void map_render(Canvas *c, const MapState *s, int px)
{
    /* levels with magic darkness: the squares marked in "dark" are left off the map there */
    static const char tileset[32] = { 2,2,2,2,2,2,2,4,6,6,6,6,6,2,3,1,3,1,3,3,3,3,5,1,1,5,1,4,5,1,1,3 };
    int head = px + 3, size = square_size();
    HFONT small = panel_font(px * 7 / 8, FW_BOLD);
    HGDIOBJ old = SelectObject(c->dc, small);
    frame_canvas(c);
    if (!s->ok || !s->kit) {
        const wchar_t *why = !s->ok ? L"讀不到地圖資料" : L"沒有地圖旅行組";
        SIZE sz;
        GetTextExtentPoint32W(c->dc, why, (int)wcslen(why), &sz);
        write_at(c, (c->w - sz.cx) / 2, (c->h - sz.cy) / 2, why, -1, COL_GOLD);
    } else {
        int wx = s->qsx[s->quadrant] + s->x, wy = s->qsy[s->quadrant] + s->y;
        int cx = c->w / 2 - size / 2 + g_pan_x, cy = (c->h + head) / 2 - size / 2 + g_pan_y;   /* the party's square */
        int dx0 = -cx / size - 2, dx1 = (c->w - cx) / size + 2;           /* the squares that can be seen */
        int dy0 = (cy - c->h) / size - 2, dy1 = cy / size + 2;
        int dim = tileset[s->level] == 1 || tileset[s->level] == 4;
        IntersectClipRect(c->dc, 2, head + 3, c->w - 2, c->h - 2);
        for (int pass = 0; pass < 3; pass++)                        /* floors, then walls, then the marks */
            for (int dy = dy0; dy <= dy1; dy++)
                for (int dx = dx0; dx <= dx1; dx++) {
                    int i = square_at(s, wx + dx, wy + dy);
                    if (i < 0 || !packed(s->walked, i, 1) || (dim && packed(s->dark, i, 1))) continue;
                    int x = cx + dx * size, y = cy - dy * size;
                    if (pass == 0) box(c, x, y, x + size, y + size, RGB(78, 68, 52));
                    else if (pass == 1) {
                        int l = square_at(s, wx + dx - 1, wy + dy), b = square_at(s, wx + dx, wy + dy - 1);
                        side(c, packed(s->top, i, 4), x - 1, y - 1, size, 1);
                        side(c, packed(s->right, i, 4), x + size - 1, y - 1, size, 0);
                        side(c, l < 0 ? 2 : packed(s->right, l, 4), x - 1, y - 1, size, 0);
                        side(c, b < 0 ? 2 : packed(s->top, b, 4), x - 1, y + size - 1, size, 1);
                    } else {
                        int f = packed(s->feature, i, 6), d = packed(s->facing, i, 2), r = size / 3;
                        int mx = x + size / 2, my = y + size / 2;
                        if (f == 1 || f == 2) {                      /* stairs, drawn toward where they lead */
                            mx += d == 1 ? size : d == 3 ? -size : 0;
                            my += d == 0 ? -size : d == 2 ? size : 0;
                            triangle(c, mx, my, r + 1, f == 1 ? 0 : 2, f == 1 ? RGB(110, 230, 110) : RGB(255, 190, 60));
                        } else if (f == 4) box(c, mx - r + 1, my - r + 1, mx + r, my + r, RGB(70, 160, 255));   /* fountain */
                        else if (f == 8 || f == 14) triangle(c, mx, my, r, 2, RGB(255, 190, 60));             /* way down */
                        else if (f == 9 || f == 15) triangle(c, mx, my, r, 0, RGB(110, 230, 110));            /* way up */
                        else if (f == 17) box(c, mx - r + 1, my - r + 1, mx + r, my + r, RGB(0, 0, 0));
                    }
                }
        triangle(c, cx + size / 2, cy + size / 2, size / 2, s->dir, RGB(255, 70, 60));
        SelectClipRgn(c->dc, NULL);
    }
    write_at(c, 7, 3, L"地圖", -1, COL_GOLD);
    const wchar_t *note = g_pan_x || g_pan_y ? L"右鍵回到隊伍" : L"上為北";
    SIZE sz;
    GetTextExtentPoint32W(c->dc, note, (int)wcslen(note), &sz);
    write_at(c, c->w - 6 - sz.cx, 3, note, -1, COL_GOLD);
    box(c, 4, head + 2, c->w - 4, head + 3, COL_GOLD);
    SelectObject(c->dc, old);
    DeleteObject(small);
}

/* ------------------------------------------------------------------ putting them on screen */
static int g_panels_up, g_panels_on = -1;   /* -1: not asked yet, as config.ini says */

/* F7 or `: put away what is on the screen, otherwise ask for them: never turn off something that cannot be seen */
static int panels_toggle(void)
{
    if (g_fight) return 0;
    g_panels_on = !g_panels_up;
    return 1;
}

/* ------------------------------------------------------------------ dragging the map */
static int g_dragging, g_taken, g_pan_dirty;   /* g_taken: the buttons whose press we kept from the game */

/* The next three run on DOSBox's thread (the event loop), so they see only what mail.h publishes. */

/* is the pointer on the map? what the player sees is the game's own pointer, so that is asked first */
static int on_map(int x, int y)
{
    LONG at = g_pointer_at;
    if (at >= 0) { x = (at >> 16) * g_W / GW; y = (at & 0xFFFF) * g_H / GH; }
    return g_map_live && x >= g_W - PANEL_W * g_W / GW && y >= PANEL_TOP * g_H / GH;
}

/* a mouse button went down or up; 1 = it was for the map and the game is not to have it */
static int map_button(int down, int button, int x, int y)
{
    if (button != 1 && button != 3) return 0;
    if (!down) {
        if (!(g_taken & 1 << button)) return 0;
        g_taken &= ~(1 << button);
        if (button == 1) g_dragging = 0;
        return 1;
    }
    if (!on_map(x, y)) return 0;
    g_taken |= 1 << button;
    if (button == 1) g_dragging = 1;
    else { mail_open()->recentre = 1; mail_close(); }
    return 1;
}

/* the mouse moved by (dx,dy) window pixels; held = the left button is still down */
static void map_drag(int dx, int dy, int held)
{
    if (!g_dragging) return;
    if (!held || !g_map_live) { g_dragging = 0; g_taken &= ~(1 << 1); return; }
    Mail *m = mail_open();
    m->dx += dx;
    m->dy += dy;
    mail_close();
}

/* the overlay thread: move the map by what the mouse did */
static void map_pan(int dx, int dy)
{
    /* no further than the bounds of what has been walked, put in the middle of the panel */
    const MapState *s = &g_map;
    int wx = s->qsx[s->quadrant] + s->x, wy = s->qsy[s->quadrant] + s->y, size = square_size();
    int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (int i = 0; i < 1024; i++) {
        if (!packed(s->walked, i, 1)) continue;
        int x = s->qsx[i / 64] + i % 8 - wx, y = s->qsy[i / 64] + i / 8 % 8 - wy;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    int px = g_pan_x + dx, py = g_pan_y + dy;
    px = px < -x1 * size ? -x1 * size : px > -x0 * size ? -x0 * size : px;
    py = py < y0 * size ? y0 * size : py > y1 * size ? y1 * size : py;
    if (px != g_pan_x || py != g_pan_y) { g_pan_x = px; g_pan_y = py; g_pan_dirty = 1; }
}

static void panels_draw(uint8_t *dst, int pitch)
{
    static Canvas left, right;
    static int log_drawn, log_scroll = -1;
    static MapState drawn;
    static int map_drawn, drawn_x, drawn_y;
    g_panels_up = 0;
    fight_watch();
    log_collect(GetTickCount());
    if (!(g_panels_on < 0 ? g_panels : g_panels_on) || g_fight || !party_view() || !corners_free()) {
        g_map_live = 0;
        return;
    }
    int w = PANEL_W * g_W / GW, y0 = PANEL_TOP * g_H / GH, h = g_H - y0, px = g_logsize * g_H / 960;
    if (px < 10) px = 10;
    if (left.w != w || left.h != h) log_drawn = map_drawn = 0;
    canvas_size(&left, w, h);
    canvas_size(&right, w, h);
    if (log_drawn != g_log_version || log_scroll != g_scroll) {
        log_render(&left, px);
        log_drawn = g_log_version; log_scroll = g_scroll;
    }
    map_read(&g_map);
    if (map_drawn && (drawn.level != g_map.level || drawn.quadrant != g_map.quadrant || drawn.x != g_map.x ||
                      drawn.y != g_map.y)) g_pan_x = g_pan_y = 0;             /* the party moved: back to it */
    if (!map_drawn || drawn_x != g_pan_x || drawn_y != g_pan_y || memcmp(&drawn, &g_map, sizeof g_map)) {
        map_render(&right, &g_map, px);
        drawn = g_map; drawn_x = g_pan_x; drawn_y = g_pan_y; map_drawn = 1;
    }
    canvas_blit(&left, dst, pitch, 0, y0);
    canvas_blit(&right, dst, pitch, g_W - w, y0);
    g_panels_up = 1;
    g_map_live = g_map.ok && g_map.kit;
}

/* the party can move or turn without the picture changing at once */
static int panels_stale(void)
{
    static DWORD looked;
    static MapState now_state;
    DWORD now = GetTickCount();
    if (g_panels_up && g_pan_dirty && now - looked >= 15) { g_pan_dirty = 0; looked = now; return 1; }
    if (!g_panels_up || now - looked < 250) return 0;
    looked = now;
    map_read(&now_state);
    return memcmp(&now_state, &g_map, sizeof g_map) != 0;
}
