/*
 * The overlay works on its own thread.
 *
 * DOSBox runs the game, mixes its sound and shows its picture on one thread, and a VGA picture comes every 14 ms.
 * Reading that picture and drawing the Chinese over it takes about as long, so done on DOSBox's thread it made the
 * emulator fall behind and the sound break up. That thread now only leaves a copy of the picture in the mailbox; a
 * picture not taken yet is replaced by the next one, so a slow moment costs a frame of the overlay, never sound.
 *
 * Everything the overlay knows, and the window's surface, belongs to whoever holds g_work_lock: the worker, except
 * where DOSBox's thread has to wait for it (a new video mode, a text screen, quitting). Nothing else in this program
 * may be called from DOSBox's thread without it.
 */
static SRWLOCK g_work_lock = SRWLOCK_INIT;
static volatile LONG g_wanted;               /* DOSBox's thread is waiting for the lock: let it have it */
static int g_have;                           /* the worker holds a game picture it may draw again */

static void work_hold(void)
{
    InterlockedIncrement(&g_wanted);
    AcquireSRWLockExclusive(&g_work_lock);
    InterlockedDecrement(&g_wanted);
}

static void work_release(void) { ReleaseSRWLockExclusive(&g_work_lock); }

/* The panel keys are asked of Windows too: an input method can keep a key from ever reaching SDL */
static int panel_key_pressed(void)
{
    static int held;
    int down = ((GetAsyncKeyState(VK_F7) | GetAsyncKeyState(VK_OEM_3)) & 0x8000) != 0;
    int fresh = down && !held;
    held = down;
    if (!fresh || ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000)) return 0;
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    return owner == GetCurrentProcessId();
}

/* what the player did to the overlay; 1 = it has to be drawn again at once */
static int mail_apply(const Mail *m)
{
    int redraw = 0;
    static DWORD toggled;
    if (m->f7 && GetTickCount() - toggled > 250) {    /* one press may come both ways */
        toggled = GetTickCount();
        redraw |= panels_toggle();
        logf_("panel key: panels %s%s", g_panels_on == 0 ? "off" : "on", g_fight ? " (in a fight: no change)" : "");
    }
    if (m->f8) {
        int no = box_dump();
        if (no >= 0) {
            wchar_t note[80];
            _snwprintf(note, 80, L"已存下最近的畫面（zhtw\\flash\\%d）", no);
            log_add(K_HINT, note, GetTickCount());
            redraw = 1;
        }
    }
    if (m->wheel && g_panels_up) { g_scroll += m->wheel; redraw = 1; }
    if (m->recentre) { g_pan_x = g_pan_y = 0; g_pan_dirty = 1; }
    if (m->dx || m->dy) map_pan(m->dx, m->dy);
    return redraw;                           /* the map's moves are paced by panels_stale() */
}

/* enlarge one picture into the window with the Chinese on it (g_work_lock held) */
static void show(const uint8_t *src, int spitch, int fw, int fh, int game)
{
    static double worst, sum;
    static int frames;
    if (game) {
        LARGE_INTEGER a, b, q;
        QueryPerformanceCounter(&a);
        read_frame(src, spitch);
        clean_locate();
        QueryPerformanceCounter(&b); QueryPerformanceFrequency(&q);
        double ms = (b.QuadPart - a.QuadPart) * 1000.0 / q.QuadPart;
        sum += ms;
        if (ms > worst) worst = ms;
        if (++frames % 500 == 0) logf_("text recognition: %d frames, average %.1f ms, worst %.1f ms", frames, sum / frames, worst);
        g_pointer_at = g_pseen ? (LONG)(g_px << 16 | g_py) : -1;
    }
    if (r_LockSurface(g_real)) return;
    compose((uint8_t *)g_real->pixels + (size_t)g_oy * g_real->pitch + (size_t)g_ox * 4, g_real->pitch, src, spitch, fw, fh, game);
    r_UnlockSurface(g_real);
    r_Flip(g_real);
}

static DWORD WINAPI worker(void *arg)
{
    static uint32_t frame[GH][GW];
    DWORD_PTR mine = 0, all = 0;
    (void)arg;
    GetProcessAffinityMask(GetCurrentProcess(), &mine, &all);
    logf_("overlay thread started; processors %lx of %lx", (unsigned long)mine, (unsigned long)all);
    for (;;) {
        WaitForSingleObject(g_bell, 10);     /* the timeout looks after what changes without a new picture */
        if (g_wanted) { Sleep(1); continue; }
        AcquireSRWLockExclusive(&g_work_lock);
        Mail m = *mail_open();
        memset(&g_mail, 0, sizeof g_mail);
        if (m.frame) {
            memcpy(frame, g_inbox, sizeof frame); g_have = 1;
            if ((g_has_clean = m.clean)) memcpy(g_clean, g_inclean, sizeof g_clean);
        }
        ReleaseSRWLockExclusive(&g_mail_lock);
        m.f7 += panel_key_pressed();
        if (g_real && g_have) {
            capture_tick();
            int redraw = mail_apply(&m) | m.frame;
            redraw |= story_reveal();
            redraw |= panels_stale();        /* the game does not redraw a still picture */
            if (redraw) show((const uint8_t *)frame, GW * 4, GW, GH, 1);
        }
        ReleaseSRWLockExclusive(&g_work_lock);
    }
}

static void worker_start(void)
{
    if (g_bell) return;
    g_bell = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (t) CloseHandle(t);
}

/* DOSBox's thread: the game has drawn */
static void present(void)
{
    static double sum, worst;
    static int posted;
    LARGE_INTEGER a, b, q;
    QueryPerformanceCounter(&a);
    r_UpperBlit(g_fake, NULL, g_stage, NULL);
    int fw = g_stage->w, fh = g_stage->h;
    if (fw != GW || fh != GH) {              /* a DOS text screen: nothing to read, drawn here and now */
        work_hold();
        g_have = 0; g_map_live = 0; g_pointer_at = -1;
        mail_open()->frame = 0;
        mail_close();
        if (g_real) show(g_stage->pixels, g_stage->pitch, fw, fh, 0);
        work_release();
        return;
    }
    Mail *box = mail_open();
    box->frame = 1;
    for (int y = 0; y < GH; y++) memcpy(g_inbox[y], (const uint8_t *)g_stage->pixels + y * g_stage->pitch, GW * 4);
    const uint8_t *clean = g_clean_at;       /* read here, while the game stands still */
    if ((box->clean = clean != NULL)) memcpy(g_inclean, clean, CLEAN_SIZE);
    mail_close();
    QueryPerformanceCounter(&b); QueryPerformanceFrequency(&q);
    double ms = (b.QuadPart - a.QuadPart) * 1000.0 / q.QuadPart;
    sum += ms;
    if (ms > worst) worst = ms;
    if (++posted % 500 == 0) logf_("handing over: %d pictures, average %.2f ms, worst %.1f ms", posted, sum / posted, worst);
}
