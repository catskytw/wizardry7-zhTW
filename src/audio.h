/*
 * Listening in on the sound DOSBox hands to the sound card, to find out why it breaks up. Nothing is changed; the
 * log gets a line every few seconds saying how often the sound had holes.
 *
 * For tests: WIZ7_AUDIOREC=file keeps the stream (raw samples), WIZ7_MUTE=1 silences what is played.
 */
typedef void (*AudioFn)(void *, uint8_t *, int);
typedef struct {
    int freq;
    uint16_t format;
    uint8_t channels, silence;
    uint16_t samples, padding;
    uint32_t size;
    AudioFn callback;
    void *userdata;
} AudioSpec;

static int (*r_OpenAudio)(AudioSpec *, AudioSpec *);
static char *(*r_AudioDriverName)(char *, int);
static AudioFn g_audio_fn;
static void *g_audio_user;
static double g_audio_ms;                    /* how long one buffer plays */
static FILE *g_audio_rec;
static int g_audio_mute;

static void listen(void *user, uint8_t *stream, int len)
{
    static LARGE_INTEGER q, last, began;
    static int calls, late, holes, empty, sounding;
    static double worst;
    LARGE_INTEGER now;
    (void)user;
    QueryPerformanceCounter(&now);
    g_audio_fn(g_audio_user, stream, len);
    if (!q.QuadPart) { QueryPerformanceFrequency(&q); began = now; }
    else {
        double gap = (now.QuadPart - last.QuadPart) * 1000.0 / q.QuadPart;
        if (gap > worst) worst = gap;
        if (gap > g_audio_ms * 1.5) late++;
    }
    last = now;
    int quiet = 1;
    for (int i = 0; i < len && quiet; i++) quiet = !stream[i];
    /* a hole: whole buffers of nothing with sound just before and just after */
    if (quiet) { if (sounding) empty++; }
    else {
        if (empty && empty <= 4) holes += empty;
        empty = 0;
        sounding = 1;
    }
    if (empty > 4) { empty = 0; sounding = 0; }      /* the game simply stopped playing */
    if (g_audio_rec) fwrite(stream, 1, (size_t)len, g_audio_rec);
    if (g_audio_mute) memset(stream, 0, (size_t)len);
    calls++;
    if ((now.QuadPart - began.QuadPart) >= 10 * q.QuadPart) {
        logf_("sound: %d buffers of %.1f ms, %d holes, %d asked for late (longest wait %.1f ms)",
              calls, g_audio_ms, holes, late, worst);
        if (g_audio_rec) fflush(g_audio_rec);
        began = now;
        calls = late = holes = 0;
        worst = 0;
    }
}

static int open_audio(AudioSpec *want, AudioSpec *got)
{
    if (!want || !want->callback) return r_OpenAudio(want, got);
    AudioSpec mine = *want;
    g_audio_fn = want->callback;
    g_audio_user = want->userdata;
    mine.callback = listen;
    const char *rec = getenv("WIZ7_AUDIOREC");
    if (rec && !g_audio_rec) g_audio_rec = fopen(rec, "wb");
    g_audio_mute = getenv("WIZ7_MUTE") != NULL;
    g_audio_ms = mine.samples * 1000.0 / (mine.freq ? mine.freq : 44100);
    int r = r_OpenAudio(&mine, got);
    if (got) {
        g_audio_ms = got->samples * 1000.0 / (got->freq ? got->freq : 44100);
        got->callback = want->callback;
        got->userdata = want->userdata;
    } else want->size = mine.size, want->silence = mine.silence;
    char name[64] = "?";
    if (r_AudioDriverName) r_AudioDriverName(name, sizeof name);
    const AudioSpec *s = got ? got : &mine;
    logf_("sound output: %s, %d Hz, %d channels, buffer %d samples (%s)", name, s->freq, s->channels, s->samples,
          r ? "FAILED" : "opened");
    return r;
}
