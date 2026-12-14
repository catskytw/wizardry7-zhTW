/* Run the recogniser and compositor on saved 320x200 frames, without DOSBox.
 * usage: offline <zhtw folder> <game folder> <frame.bmp> [out.bmp]    (also lists the 6x6 text it can read) */
#define OFFLINE
#include <ctype.h>
#include "sdl_proxy.c"

static void list_runs(void)
{
    for (int y = 0; y <= GH - CELL; y++)
        for (int i = 0; i < g_nhit[y];) {
            char s[80];
            int n = 0, x = g_hit[y][i].x, x0 = x, strong = 0;
            uint32_t col = g_hit[y][i].col;
            s[n++] = g_hit[y][i].ch;
            for (int k = i + 1; k < g_nhit[y] && n < 76; k++) {
                int dx = g_hit[y][k].x - x;
                if (g_hit[y][k].col != col || dx < CELL) continue;
                if (dx != CELL && dx != 2 * CELL && dx != 3 * CELL) break;
                for (int sp = CELL; sp < dx; sp += CELL) s[n++] = ' ';
                s[n++] = g_hit[y][k].ch;
                x = g_hit[y][k].x;
            }
            s[n] = 0;
            for (int k = 0; k < n; k++) strong += isalpha((unsigned char)s[k]) != 0;
            if (strong >= 2) printf("RUN %d,%d %06x %s\n", x0, y, col, s);
            while (i < g_nhit[y] && g_hit[y][i].x <= x) i++;
        }
}

static int load_frame(const wchar_t *path, uint32_t fr[GH][GW])
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;
    fseek(f, 54, SEEK_SET);
    int ok = fread(fr, 4, GW * GH, f) == GW * GH;
    fclose(f);
    return ok;
}

/* the game's clean picture recorded beside a frame: the same name ending in .idx */
static void load_clean(const wchar_t *frame)
{
    wchar_t path[MAX_PATH];
    wcsncpy(path, frame, MAX_PATH - 1);
    path[MAX_PATH - 1] = 0;
    wchar_t *dot = wcsrchr(path, L'.');
    g_has_clean = 0;
    if (!dot || dot - path > MAX_PATH - 5) return;
    wcscpy(dot, L".idx");
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    g_has_clean = fread(g_clean, 1, CLEAN_SIZE, f) == CLEAN_SIZE;
    fclose(f);
}

/* Move the mouse pointer over a still picture, pixel by pixel, and report every position where the words below
 * pixel row 150 differ from those read without it. The pointer is cut out of the second picture. */
static int sweep(const wchar_t *base_path, const wchar_t *ptr_path)
{
    static uint32_t base[GH][GW], fr[GH][GW];
    if (!load_frame(base_path, base) || !load_frame(ptr_path, fr)) return 3;
    read_frame((const uint8_t *)fr, GW * 4);
    int px0 = GW, py0 = GH, px1 = -1, py1 = -1;
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++)
            if (C[y][x]) { if (x < px0) px0 = x; if (x > px1) px1 = x; if (y < py0) py0 = y; if (y > py1) py1 = y; }
    if (px1 < 0) { printf("no pointer in the second picture\n"); return 4; }
    static uint32_t spr[32][32];
    static uint8_t mask[32][32];
    int w = px1 - px0 + 1, h = py1 - py0 + 1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) { mask[y][x] = C[py0 + y][px0 + x]; spr[y][x] = fr[py0 + y][px0 + x]; }
    read_frame((const uint8_t *)base, GW * 4);
    static Match ref[MAXMATCH];
    int nref = g_nmatch, positions = 0, bad = 0;
    memcpy(ref, g_match, sizeof ref);
    for (int oy = 152; oy < GH - 3; oy++)
        for (int ox = 0; ox < GW - 3; ox++) {
            memcpy(fr, base, sizeof fr);
            for (int y = 0; y < h && oy + y < GH; y++)
                for (int x = 0; x < w && ox + x < GW; x++)
                    if (mask[y][x]) fr[oy + y][ox + x] = spr[y][x];
            if (_wgetenv(L"HALF")) {                  /* a whole pointer, then the next move caught half drawn */
                static uint32_t part[GH][GW];
                memcpy(part, fr, sizeof part);
                for (int y = h / 2; y < h && oy + y < GH; y++)
                    for (int x = 0; x < w && ox + x < GW; x++)
                        if (mask[y][x]) part[oy + y][ox + x] = base[oy + y][ox + x];
                static uint32_t before[GH][GW];
                memcpy(before, base, sizeof before);
                for (int y = 0; y < h && oy + y < GH; y++)
                    for (int x = 0; x < w && ox + x + 3 < GW; x++)
                        if (mask[y][x]) before[oy + y][ox + x + 3] = spr[y][x];
                read_frame((const uint8_t *)before, GW * 4);
                read_frame((const uint8_t *)part, GW * 4);
            } else {
                static uint32_t black[GH][GW];        /* FRESH=1: the menu appears with the pointer resting on it */
                if (_wgetenv(L"FRESH")) read_frame((const uint8_t *)black, GW * 4);
                read_frame((const uint8_t *)fr, GW * 4);
            }
            positions++;
            int wrong = 0;
            char what[400];
            int n = 0;
            what[0] = 0;
            for (int i = 0; i < nref; i++) {
                int found = 0;
                for (int k = 0; k < g_nmatch; k++)
                    found |= g_match[k].ent == ref[i].ent && g_match[k].x == ref[i].x && g_match[k].y == ref[i].y;
                if (!found && ref[i].y > 150) { wrong = 1; if (n < 300) n += snprintf(what + n, sizeof what - n, " -%s", g_ent[ref[i].ent].en); }
            }
            for (int k = 0; k < g_nmatch; k++) {
                int found = 0;
                for (int i = 0; i < nref; i++)
                    found |= g_match[k].ent == ref[i].ent && g_match[k].x == ref[i].x && g_match[k].y == ref[i].y;
                if (!found && g_match[k].y > 150) { wrong = 1; if (n < 300) n += snprintf(what + n, sizeof what - n, " +%s", g_ent[g_match[k].ent].en); }
            }
            if (wrong) { bad++; printf("AT %d,%d%s\n", ox, oy, what); }
        }
    printf("SWEEP %d positions, %d wrong\n", positions, bad);
    return 0;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 4) return 2;
    GetFullPathNameW(argv[1], MAX_PATH, g_dir, NULL);
    GetFullPathNameW(argv[2], MAX_PATH, g_gamedir, NULL);
    g_override = 1;
    load_data();
    story_load();
    g_W = 1280; g_H = 960;
    if (_wgetenv(L"WIZ7_DS")) {                  /* a saved copy of the game's data segment, for the map */
        static uint8_t ds[0x10000];
        FILE *f = _wfopen(_wgetenv(L"WIZ7_DS"), L"rb");
        if (f) { if (fread(ds, 1, sizeof ds, f) == sizeof ds) g_ds_test = ds; fclose(f); }
    }
    memset(Fprev, 0xFF, sizeof Fprev);
    memset(Fraw, 0xFF, sizeof Fraw);
    if (!wcscmp(argv[3], L"--scan") && argc > 4) {   /* hide a saved segment in a big block and look for it as in DOSBox */
        size_t size = 17 * 1024 * 1024, at = wcstoul(argv[4], NULL, 0);
        uint8_t *mem = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!mem || !g_ds_test || at + 0x10000 > size) return 3;
        memcpy(mem + at, g_ds_test, 0x10000);
        g_ds_test = NULL;
        LARGE_INTEGER q, t0, t1;
        QueryPerformanceFrequency(&q);
        QueryPerformanceCounter(&t0);
        const uint8_t *found = guest_data();
        QueryPerformanceCounter(&t1);
        MapState s;
        map_read(&s);
        printf("%s at %#zx: %.1f ms, ok %d kit %d level %d quadrant %d x %d y %d dir %d\n",
               found == mem + at ? "found" : "NOT FOUND", at, (t1.QuadPart - t0.QuadPart) * 1000.0 / q.QuadPart,
               s.ok, s.kit, s.level, s.quadrant, s.x, s.y, s.dir);
        return found != mem + at;
    }
    if (!wcscmp(argv[3], L"--locate") && argc > 5) {  /* a saved piece of guest memory, the offset of DS in it, a frame */
        static uint32_t fr[GH][GW];
        size_t size = 0x110000, ds = wcstoul(argv[5], NULL, 0);
        uint8_t *mem = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        FILE *f = _wfopen(argv[4], L"rb");
        if (!mem || !f || !fread(mem, 1, size, f) || argc < 7 || !load_frame(argv[6], fr)) return 3;
        fclose(f);
        g_ds_test = mem + ds;
        for (int y = 0; y < GH; y++) memcpy(Fraw[y], fr[y], GW * 4);
        for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) Fraw[y][x] &= 0xFFFFFF;
        LARGE_INTEGER q, t0, t1;
        QueryPerformanceFrequency(&q);
        QueryPerformanceCounter(&t0);
        clean_locate();
        QueryPerformanceCounter(&t1);
        if (g_clean_at) printf("LOCATE %#zx misses %d in %.1f ms\n", (size_t)(g_clean_at - mem), clean_misses(g_clean_at),
                               (t1.QuadPart - t0.QuadPart) * 1000.0 / q.QuadPart);
        else printf("LOCATE none in %.1f ms\n", (t1.QuadPart - t0.QuadPart) * 1000.0 / q.QuadPart);
        return 0;
    }
    if (!wcscmp(argv[3], L"--paras")) {          /* the story table as loaded, to compare builds */
        for (int i = 0; i < s_npara; i++) {
            char u[2000];
            WideCharToMultiByte(CP_UTF8, 0, s_para[i].zh, -1, u, sizeof u, NULL, NULL);
            printf("%s\t%s\n", s_para[i].key, u);
        }
        return 0;
    }
    if (!wcscmp(argv[3], L"--sweep") && argc > 5) return sweep(argv[4], argv[5]);
    if (!wcscmp(argv[3], L"--bench") && argc > 5) {   /* alternate two frames, time each stage */
        static uint32_t a[GH][GW], b[GH][GW], out[960][1280];
        if (!load_frame(argv[4], a) || !load_frame(argv[5], b)) return 3;
        LARGE_INTEGER q, t0, t1, t2, t3;
        QueryPerformanceFrequency(&q);
        double rd = 0, cp = 0;
        for (int i = 0; i < 202; i++) {
            const uint32_t *fr = i & 1 ? &b[0][0] : &a[0][0];
            QueryPerformanceCounter(&t0);
            read_frame((const uint8_t *)fr, GW * 4);
            QueryPerformanceCounter(&t1);
            t2 = t1;
            compose((uint8_t *)out, 1280 * 4, (const uint8_t *)fr, GW * 4, GW, GH, 1);
            QueryPerformanceCounter(&t3);
            if (i < 2) continue;
            rd += t1.QuadPart - t0.QuadPart; cp += t3.QuadPart - t2.QuadPart;
        }
        QueryPerformanceCounter(&t0);
        for (int i = 0; i < 100; i++) find_pointer();
        QueryPerformanceCounter(&t1);
        for (int i = 0; i < 100; i++) under_pointer();
        QueryPerformanceCounter(&t2);
        printf("PARTS find_pointer %.2f under_pointer %.2f ms pointer=%d\n", (t1.QuadPart - t0.QuadPart) * 10.0 / q.QuadPart,
               (t2.QuadPart - t1.QuadPart) * 10.0 / q.QuadPart, g_pseen);
        printf("BENCH read %.2f compose %.2f ms\n", rd * 5 / q.QuadPart, cp * 5 / q.QuadPart);
        return 0;
    }
    if (!wcscmp(argv[3], L"--seq")) {          /* an animation: report the English still visible on each frame */
        static uint32_t fr[GH][GW], out[960][1280];
        for (int k = 4; k < argc; k++) {
            FILE *f = _wfopen(argv[k], L"rb");
            if (!f) return 3;
            fseek(f, 54, SEEK_SET);
            if (fread(fr, 4, GW * GH, f) != GW * GH) return 4;
            fclose(f);
            load_clean(argv[k]);
            read_frame((const uint8_t *)fr, GW * 4);
            if (k == argc - 1 && _wgetenv(L"SCROLL")) g_scroll = _wtoi(_wgetenv(L"SCROLL"));   /* wheel turned back */
            compose((uint8_t *)out, 1280 * 4, (const uint8_t *)fr, GW * 4, GW, GH, 1);
            int src = 0, left = 0;
            for (int y = ANIM_TOP; y < GH; y++)
                for (int x = 34; x < 286; x++) { src += anim_shade(F[y][x]); left += anim_shade(g_E[y][x]); }   /* not the health bars */
            printf("SEQ %d yellow %d visible %d blocks %d\n", k - 4, src, left, s_nblock);
            if (_wgetenv(L"SEQOUT")) {                 /* keep what the player would have seen */
                wchar_t path[MAX_PATH];
                _snwprintf(path, MAX_PATH, L"%ls/%03d.bmp", _wgetenv(L"SEQOUT"), k - 4);
                FILE *o = _wfopen(path, L"wb");
                BITMAPFILEHEADER fh = { 0x4D42, 54 + sizeof out, 0, 0, 54 };
                BITMAPINFOHEADER ih = { sizeof ih, 1280, -960, 1, 32, BI_RGB };
                if (o) { fwrite(&fh, sizeof fh, 1, o); fwrite(&ih, sizeof ih, 1, o); fwrite(out, sizeof out, 1, o); fclose(o); }
            }
        }
        if (_wgetenv(L"BOXDUMP")) printf("BOX %d\n", box_dump());     /* what F8 would write (record=1) */
        if (_wgetenv(L"DRAG")) {                   /* press at x,y, move by dx,dy, let go; "r" = then right click */
            int x, y, dx, dy, right = 0;
            swscanf(_wgetenv(L"DRAG"), L"%d,%d,%d,%d,%d", &x, &y, &dx, &dy, &right);
            g_pointer_at = -1;
            int took = map_button(1, 1, x, y);
            for (int i = 0; i < 10; i++) map_drag(dx / 10, dy / 10, 1);
            Mail m = g_mail;                       /* what the overlay thread would take from the mailbox */
            memset(&g_mail, 0, sizeof g_mail);
            mail_apply(&m);
            took += map_button(0, 1, x, y);
            if (right) {
                took += map_button(1, 3, x, y) + map_button(0, 3, x, y);
                m = g_mail;
                memset(&g_mail, 0, sizeof g_mail);
                mail_apply(&m);
            }
            compose((uint8_t *)out, 1280 * 4, (const uint8_t *)fr, GW * 4, GW, GH, 1);
            printf("DRAG took %d pan %d,%d\n", took, g_pan_x, g_pan_y);
            wchar_t path[MAX_PATH];
            _snwprintf(path, MAX_PATH, L"%ls/drag.bmp", _wgetenv(L"SEQOUT"));
            FILE *o = _wfopen(path, L"wb");
            BITMAPFILEHEADER fh = { 0x4D42, 54 + sizeof out, 0, 0, 54 };
            BITMAPINFOHEADER ih = { sizeof ih, 1280, -960, 1, 32, BI_RGB };
            if (o) { fwrite(&fh, sizeof fh, 1, o); fwrite(&ih, sizeof ih, 1, o); fwrite(out, sizeof out, 1, o); fclose(o); }
        }
        Sleep(ANIM_HOLD + 50);
        int again = story_reveal();
        compose((uint8_t *)out, 1280 * 4, (const uint8_t *)fr, GW * 4, GW, GH, 1);
        int rest = 0;
        for (int y = ANIM_TOP; y < GH; y++)
            for (int x = 0; x < GW; x++) rest += anim_shade(g_E[y][x]);
        printf("AFTER reveal %d visible %d\n", again, rest);
        return 0;
    }
    FILE *f = _wfopen(argv[3], L"rb");
    if (!f) return 3;
    static uint32_t frame[GH][GW];
    fseek(f, 54, SEEK_SET);
    if (fread(frame, 4, GW * GH, f) != GW * GH) return 4;
    fclose(f);
    LARGE_INTEGER a, b, q;
    load_clean(argv[3]);
    QueryPerformanceCounter(&a);
    read_frame((const uint8_t *)frame, GW * 4);
    QueryPerformanceCounter(&b); QueryPerformanceFrequency(&q);
    printf("TIME %.1f\n", (b.QuadPart - a.QuadPart) * 1000.0 / q.QuadPart);
    for (int i = 0; i < s_nblock; i++) {
        char u[2000];
        WideCharToMultiByte(CP_UTF8, 0, s_block[i].zh, -1, u, sizeof u, NULL, NULL);
        printf("ZH %s\n", u);
    }
    list_runs();
    for (int i = 0; i < g_nmatch; i++) printf("WORD %d,%d %s\n", g_match[i].x, g_match[i].y, g_ent[g_match[i].ent].en);
    if (argc > 4) {
        static uint32_t out[960][1280];
        compose((uint8_t *)out, 1280 * 4, (const uint8_t *)frame, GW * 4, GW, GH, 1);
        f = _wfopen(argv[4], L"wb");
        BITMAPFILEHEADER fh = { 0x4D42, 54 + sizeof out, 0, 0, 54 };
        BITMAPINFOHEADER ih = { sizeof ih, 1280, -960, 1, 32, BI_RGB };
        fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f); fwrite(out, sizeof out, 1, f);
        fclose(f);
    }
    return 0;
}
