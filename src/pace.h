/*
 * Does DOSBox keep up? It throws away emulated time (and with it sound) whenever more than 20 ms pass between two
 * turns of its main loop, and between turns it sleeps with SDL_Delay(1). The log gets a line every few seconds
 * saying how long those sleeps really took and how often the loop stood still too long.
 */
static void (*r_Delay)(uint32_t);
static DWORD g_main_thread;

static void pace_sleep(uint32_t ms)
{
    static LARGE_INTEGER q, last, began;
    static int sleeps, slow, stalls;
    static double asked, took, worst, worst_stall;
    LARGE_INTEGER a, b;
    if (GetCurrentThreadId() != g_main_thread) { r_Delay(ms); return; }
    QueryPerformanceCounter(&a);
    r_Delay(ms);
    QueryPerformanceCounter(&b);
    if (!q.QuadPart) { QueryPerformanceFrequency(&q); began = a; last = a; }
    double t = (b.QuadPart - a.QuadPart) * 1000.0 / q.QuadPart;
    double since = (b.QuadPart - last.QuadPart) * 1000.0 / q.QuadPart;      /* one whole turn: work and sleep */
    last = b;
    sleeps++;
    asked += ms;
    took += t;
    if (t > worst) worst = t;
    if (t > ms + 4) slow++;
    if (since > 20) { stalls++; if (since > worst_stall) worst_stall = since; }
    if (b.QuadPart - began.QuadPart >= 10 * q.QuadPart) {
        logf_("pace: %d sleeps, asked %.2f ms and got %.2f ms on average (longest %.1f), %d over by 4 ms; "
              "%d turns longer than 20 ms (longest %.1f)",
              sleeps, asked / sleeps, took / sleeps, worst, slow, stalls, worst_stall);
        began = b;
        sleeps = slow = stalls = 0;
        asked = took = worst = worst_stall = 0;
    }
}
