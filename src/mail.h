/*
 * What passes between DOSBox's thread and the overlay's own (worker.h).
 *
 * DOSBox's thread leaves the newest picture and what the mouse and keyboard did for the overlay in the mailbox and
 * goes on. The other way only two facts are published, which the event loop needs at once: whether the map is on
 * screen and where the game's pointer is.
 */
typedef struct { int frame, clean, f7, f8, wheel, recentre, dx, dy; } Mail;
static SRWLOCK g_mail_lock = SRWLOCK_INIT;
static Mail g_mail;
static uint32_t g_inbox[GH][GW];             /* the newest picture not taken yet, if g_mail.frame */
static uint8_t g_inclean[CLEAN_SIZE];        /* the game's clean picture of the same moment, if g_mail.clean */
static HANDLE g_bell;                        /* rung when there is something in the mailbox */
static volatile LONG g_map_live;             /* the map is on screen and can be dragged */
static volatile LONG g_pointer_at = -1;      /* the game's pointer, x << 16 | y; -1: none seen */

static Mail *mail_open(void) { AcquireSRWLockExclusive(&g_mail_lock); return &g_mail; }

static void mail_close(void)
{
    ReleaseSRWLockExclusive(&g_mail_lock);
    if (g_bell) SetEvent(g_bell);
}
