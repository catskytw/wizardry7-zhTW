/*
 * The game's own text, read from the player's copy: MSG.HDR (index), MSG.DBS (Huffman coded) and MISC.HDR (the
 * tree). zhtw\story.idx names every English piece by position in here, so that the translation tables do not have
 * to carry the game's script. Only letters and digits are kept: that is all the recogniser compares.
 * Included by story.h.
 */
#define MSG_IDS 65536
static char *s_msg[MSG_IDS];
static char *s_raw[MSG_IDS];                    /* as written, of the messages a sign is made of */

static void msg_free(void)
{
    for (int i = 0; i < MSG_IDS; i++) { free(s_msg[i]); s_msg[i] = NULL; free(s_raw[i]); s_raw[i] = NULL; }
}

static int msg_load(void)
{
    long nh = 0, nd = 0, nt = 0;
    uint8_t *hdr = read_file(g_gamedir, L"MSG.HDR", &nh), *dbs = read_file(g_gamedir, L"MSG.DBS", &nd);
    uint8_t *huf = read_file(g_gamedir, L"MISC.HDR", &nt);
    int count = hdr && dbs && huf && nh >= 2 ? hdr[0] | hdr[1] << 8 : 0, got = 0;
    const int16_t *tree = (const int16_t *)huf;
    for (int i = 0; i < count && 2 + (i + 1) * 6 <= nh; i++) {
        const uint8_t *e = hdr + 2 + i * 6;
        int id = e[0] | e[1] << 8, more = e[4];
        long p = (long)e[5] * 1024 + (e[2] | e[3] << 8);
        for (int k = 0; k <= more && id + k < MSG_IDS && p + 2 <= nd; k++) {
            int total = dbs[p], len = dbs[p + 1];
            if (p + 1 + total > nd) break;
            char text[256], raw[256];
            int n = 0, out = 0, node = 0;
            for (long b = p + 2; b < p + 1 + total && out < len; b++)
                for (int bit = 7; bit >= 0 && out < len; bit--) {
                    long at = node * 2 + (dbs[b] >> bit & 1);
                    if (at < 0 || at >= nt / 2) { out = len; break; }
                    int c = tree[at];
                    if (c < 0) { node = -c; continue; }
                    c &= 0xFF;
                    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) text[n++] = (char)c;
                    raw[out++] = (char)c;
                    node = 0;
                }
            text[n] = 0;
            raw[out < 255 ? out : 255] = 0;
            if (!s_msg[id + k]) { s_msg[id + k] = _strdup(text); got++; }
            if (!s_raw[id + k] && (raw[0] == '!' || raw[0] == '#' || raw[0] == '@')) s_raw[id + k] = _strdup(raw);
            p += 1 + total;
        }
    }
    free(hdr); free(dbs); free(huf);
    return got;
}

/* "message:first:count+..." to the letters it stands for; 0 when this game does not have them */
static int msg_piece(const char *ref, char *out, int max)
{
    int n = 0;
    while (*ref) {
        char *end;
        long id = strtol(ref, &end, 10);
        if (*end != ':') return 0;
        long first = strtol(end + 1, &end, 10);
        if (*end != ':') return 0;
        long count = strtol(end + 1, &end, 10);
        if (id < 0 || id >= MSG_IDS || !s_msg[id] || first < 0 || count < 1) return 0;
        if (first + count > (long)strlen(s_msg[id]) || n + count >= max) return 0;
        memcpy(out + n, s_msg[id] + first, count);
        n += (int)count;
        ref = *end == '+' ? end + 1 : end;
        if (*end && *end != '+') return 0;
    }
    out[n] = 0;
    return n;
}
