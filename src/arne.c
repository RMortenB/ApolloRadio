/*
 * ApolloRadio - direct audio output: SAGA "Arne" 16-bit stereo on the V4,
 * Paula 8-bit stereo on the V2 (which has no Arne). No AHI.
 *
 * Both share one 16-bit stereo ring in fast RAM (resampler output, also
 * read by the visualiser) and the E-clock playhead. In Paula mode every
 * span written to that ring is also converted to two 8-bit chip RAM rings
 * of the same length, played by channels 0 (left) and 1 (right).
 *
 * Arne:
 * Register layout (see Dungeon/docs/saga_audio.md, measured on a V4):
 *   channel n at $DFF400 + n*$10: PTR(32) LEN(32, pairs of frames)
 *   VOL(16, left<<8|right) CTRL(16: 0=16bit 1=oneshot 2=stereo) PER(16)
 *   channels 4-15: DMACON2 $DFF296 (read $DFF202), INTREQ2 $DFF29C
 *   (read $DFF21E), bit (n-4). The request bit is set at the start of
 *   every loop of the sample.
 */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <devices/audio.h>
#include <graphics/gfxbase.h>
#include <string.h>

#include "arne.h"

extern struct Device *TimerBase;

typedef struct {
    APTR  ptr;
    ULONG len;
    UWORD vol;
    UWORD ctrl;
    UWORD per;
    UWORD pad;
} SagaChannel;

#define SAGA_CHANNELS ((volatile SagaChannel *)0xdff400)
#define DMACON2   (*(volatile UWORD *)0xdff296)
#define INTREQ2   (*(volatile UWORD *)0xdff29c)
#define INTREQ2R  (*(volatile UWORD *)0xdff21e)

#define CTRL_16BIT  1
#define CTRL_STEREO 4

#define CHANNEL     15                 /* last channel: the OS leaves it alone */
#define CHBIT       (1 << (CHANNEL - 4))
#define PAL_CLOCK   3546895ULL
#define NTSC_CLOCK  3579545ULL
#define MIN_PERIOD  65

/* Paula: AUDx at $DFF0A0 + x*$10 */
typedef struct {
    APTR  ptr;
    UWORD len;                         /* words */
    UWORD per;
    UWORD vol;                         /* 0..64 */
    UWORD dat;
    UWORD pad[2];
} PaulaChannel;
typedef char paula_channel_is_16_bytes[sizeof(PaulaChannel) == 16 ? 1 : -1];
typedef char saga_channel_is_16_bytes[sizeof(SagaChannel) == 16 ? 1 : -1];

#define PAULA     ((volatile PaulaChannel *)0xdff0a0)
#define DMACON    (*(volatile UWORD *)0xdff096)
#define INTENA    (*(volatile UWORD *)0xdff09a)
#define INTREQ    (*(volatile UWORD *)0xdff09c)
#define INTREQR   (*(volatile UWORD *)0xdff01e)
#define PAULA_DMA 0x0003               /* channels 0 + 1 */
#define PAULA_INT 0x0180               /* AUD0 + AUD1 request bits */
#define PAULA_MIN_PERIOD 124           /* standard DMA limit: 28.6 kHz PAL */

/* CIA-A port A bit 1: the Amiga audio filter (and power LED). 1 = off. */
#define CIAA_PRA  (*(volatile UBYTE *)0xbfe001)
#define CIAF_FILTER 0x02

/* Apollo board ID: upper byte of $DFF3FC */
#define VREG_BOARD (*(volatile UWORD *)0xdff3fc)
#define BOARD_V600  1
#define BOARD_V500  2
#define BOARD_V1200 6

#define RING_MAX    65536              /* Arne: ~1.4 s at 48 kHz */
#define RING_PAULA  32768              /* Paula: ~1.1 s at 28.6 kHz, 2 x 32 KB chip */
#define RING_FRAMES A.frames           /* power of two */
#define RING_MASK   (A.frames - 1)
#define ZERO_AHEAD  8192               /* silence kept ready past the write point */
#define LP_TAPS     19                 /* Paula anti-alias FIR length (odd) */
#define MAX_WRITE   4608               /* frames per arne_write call (Paula prefilter) */
#define VOL_STEP    16                 /* per poll: 0 -> 255 in ~16 polls */

#define AFF_68080_BIT (1 << 10)

static struct {
    struct SignalSemaphore sem;
    BOOL   paula;                /* V2: Paula 8-bit instead of Arne */
    BOOL   nullOut;              /* test: no audio hardware, E-clock playhead only */
    ULONG  frames;               /* ring length in frames */
    unsigned long long clock;    /* audio DMA clock (PAL or NTSC on Paula) */
    BYTE  *chipL, *chipR;        /* Paula rings, chip RAM */
    struct MsgPort *audPort;
    struct IOAudio *audReq;      /* holds the Paula channel allocation */
    BOOL   audOpen;
    BOOL   filterSaved;          /* filter state to restore at exit */
    UBYTE  filterBit;
    /* Paula anti-alias low-pass (see design_lowpass) */
    BOOL   lpOn;                 /* needed: Paula and stream rate above it */
    BOOL   lpWanted;             /* user setting */
    LONG   lpTap[LP_TAPS];         /* Q15, symmetric, sum 32768 */
    UBYTE *mem;
    WORD  *ring;                 /* stereo interleaved, 8-byte aligned */
    BOOL   running;
    BOOL   starved;
    UWORD  period;
    ULONG  hwRate;
    ULONG  efreq;
    unsigned long long t0;       /* E-clock at ring start */
    long long adjust;            /* drift correction, in frames */
    unsigned long long written;  /* absolute frames written */
    unsigned long long zeroedTo; /* ring is silent up to here */
    unsigned long long lastPollPos;
    /* resampler (16.16 fixed point, src frames per hw frame) */
    ULONG step, pos;
    WORD  prevL, prevR;
    /* volume */
    LONG  targetVol, curVol;
} A;

static unsigned long long eclock_now(void)
{
    struct EClockVal ev;
    A.efreq = ReadEClock(&ev);
    return ((unsigned long long)ev.ev_hi << 32) | ev.ev_lo;
}

/* Absolute frame number the DMA is playing right now. */
static unsigned long long play_pos(void)
{
    unsigned long long now = eclock_now(), ticks;
    long long p;
    if (!A.running || !A.efreq)
        return 0;
    ticks = now - A.t0;
    p = (long long)((ticks * A.clock) / ((unsigned long long)A.period * A.efreq)) + A.adjust;
    return p < 0 ? 0 : (unsigned long long)p;
}

BOOL arne_present(void)
{
    return (SysBase->AttnFlags & AFF_68080_BIT) != 0;
}

void arne_cleanup(void);

/* The V2 boards (V500, V600, V1200) have Paula but no Arne. */
static BOOL board_is_v2(void)
{
    UWORD id = (UWORD)(VREG_BOARD >> 8);
    return id == BOARD_V600 || id == BOARD_V500 || id == BOARD_V1200;
}

BOOL arne_is_paula(void)
{
    return A.paula;
}

BOOL arne_is_null(void)
{
    return A.nullOut;
}

/* Locks Paula channels 0 and 1 through audio.device so nothing else plays
 * on them; the hardware is then driven directly. */
static BOOL paula_alloc(void)
{
    static UBYTE map[] = { 3 };        /* channels 0 + 1 */
    A.audPort = CreateMsgPort();
    if (!A.audPort)
        return FALSE;
    A.audReq = (struct IOAudio *)CreateIORequest(A.audPort, sizeof(struct IOAudio));
    if (!A.audReq)
        return FALSE;
    A.audReq->ioa_Request.io_Message.mn_Node.ln_Pri = 127;
    A.audReq->ioa_Data = map;
    A.audReq->ioa_Length = sizeof(map);
    A.audReq->ioa_AllocKey = 0;
    if (OpenDevice((STRPTR)AUDIONAME, 0, (struct IORequest *)A.audReq, 0))
        return FALSE;
    A.audOpen = TRUE;
    return A.audReq->ioa_Request.io_Device != NULL;
}

BOOL arne_init(void)
{
    struct GfxBase *gfx;
    memset(&A, 0, sizeof(A));
    InitSemaphore(&A.sem);
    A.targetVol = 200;
    A.lpWanted = FALSE;            /* off by default: Paula sounds better without it */
    A.paula = board_is_v2();
    {   /* override for testing: SetEnv APOLLORADIO_AUDIO PAULA, ARNE or NULL
         * (NULL: decode and resample as usual but touch no audio hardware;
         * the playhead runs on the E-clock exactly as with Arne) */
        char v[16];
        if (GetVar((STRPTR)"APOLLORADIO_AUDIO", (STRPTR)v, sizeof(v), 0) > 0) {
            if ((v[0] | 0x20) == 'p')
                A.paula = TRUE;
            else if ((v[0] | 0x20) == 'a')
                A.paula = FALSE;
            else if ((v[0] | 0x20) == 'n') {
                A.paula = FALSE;
                A.nullOut = TRUE;
            }
        }
    }
    A.frames = A.paula ? RING_PAULA : RING_MAX;
    A.clock = PAL_CLOCK;
    if (A.paula && (gfx = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 36))) {
        if (!(gfx->DisplayFlags & PAL))
            A.clock = NTSC_CLOCK;
        CloseLibrary((struct Library *)gfx);
    }
    A.mem = AllocMem(RING_MAX * 4 + 8, MEMF_ANY | MEMF_CLEAR);
    if (!A.mem)
        return FALSE;
    A.ring = (WORD *)(((ULONG)A.mem + 7) & ~7UL);
    if (A.paula) {
        A.chipL = AllocMem(RING_PAULA * 2, MEMF_CHIP | MEMF_CLEAR);
        if (!A.chipL) {
            arne_cleanup();
            return FALSE;
        }
        A.chipR = A.chipL + RING_PAULA;
        if (!paula_alloc()) {
            arne_cleanup();
            return FALSE;
        }
        /* The ~3.3 kHz "LED" audio filter would undo the low-pass work:
         * switch it off, restore whatever it was at exit. */
        Disable();
        A.filterBit = CIAA_PRA & CIAF_FILTER;
        CIAA_PRA |= CIAF_FILTER;
        Enable();
        A.filterSaved = TRUE;
    }
    return TRUE;
}

void arne_cleanup(void)
{
    if (A.running)
        arne_stop();
    if (A.filterSaved) {
        Disable();
        CIAA_PRA = (CIAA_PRA & ~CIAF_FILTER) | A.filterBit;
        Enable();
        A.filterSaved = FALSE;
    }
    if (A.audOpen)
        CloseDevice((struct IORequest *)A.audReq);   /* frees the channels */
    A.audOpen = FALSE;
    if (A.audReq)
        DeleteIORequest((struct IORequest *)A.audReq);
    A.audReq = NULL;
    if (A.audPort)
        DeleteMsgPort(A.audPort);
    A.audPort = NULL;
    if (A.chipL)
        FreeMem(A.chipL, RING_PAULA * 2);
    A.chipL = A.chipR = NULL;
    if (A.mem)
        FreeMem(A.mem, RING_MAX * 4 + 8);
    A.mem = NULL;
    A.ring = NULL;
}

static void set_hw_volume(LONG v)
{
    if (A.nullOut)
        return;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    if (A.paula) {
        UWORD pv = (UWORD)((v * 64 + 127) / 255);
        PAULA[0].vol = pv;
        PAULA[1].vol = pv;
    } else
        SAGA_CHANNELS[CHANNEL].vol = (UWORD)((v << 8) | v);
}

static void flush_range(unsigned long long from, unsigned long long to)
{
    /* writes may wrap: flush the one or two touched spans */
    ULONG a = (ULONG)(from & RING_MASK), n = (ULONG)(to - from);
    if (n == 0)
        return;
    if (n >= RING_FRAMES) {
        CacheClearE(A.ring, RING_FRAMES * 4, CACRF_ClearD);
        return;
    }
    if (a + n <= RING_FRAMES)
        CacheClearE(A.ring + a * 2, n * 4, CACRF_ClearD);
    else {
        CacheClearE(A.ring + a * 2, (RING_FRAMES - a) * 4, CACRF_ClearD);
        CacheClearE(A.ring, (a + n - RING_FRAMES) * 4, CACRF_ClearD);
    }
}

/* Paula: convert ring frames [from, to) to the two 8-bit chip rings.
 * Chip RAM is slow, so each span is built in fast RAM and copied in bulk. */
static void paula_commit(unsigned long long from, unsigned long long to)
{
    static BYTE bl[1024], br[1024];
    if (to - from > RING_FRAMES)
        from = to - RING_FRAMES;
    while (from < to) {
        ULONG a = (ULONG)(from & RING_MASK), n = (ULONG)(to - from), i;
        const WORD *src = A.ring + a * 2;
        if (n > RING_FRAMES - a)
            n = RING_FRAMES - a;
        if (n > sizeof(bl))
            n = sizeof(bl);
        for (i = 0; i < n; i++) {
            LONG l = src[i * 2] + 128, r = src[i * 2 + 1] + 128;
            bl[i] = (BYTE)((l > 32767 ? 32767 : l) >> 8);
            br[i] = (BYTE)((r > 32767 ? 32767 : r) >> 8);
        }
        CopyMem(bl, A.chipL + a, n);
        CopyMem(br, A.chipR + a, n);
        CacheClearE(A.chipL + a, n, CACRF_ClearD);
        CacheClearE(A.chipR + a, n, CACRF_ClearD);
        from += n;
    }
}

static void paula_silence(void)
{
    memset(A.chipL, 0, RING_PAULA * 2);
    CacheClearE(A.chipL, RING_PAULA * 2, CACRF_ClearD);
}

static void zero_span(unsigned long long from, unsigned long long to)
{
    while (from < to) {
        ULONG a = (ULONG)(from & RING_MASK);
        ULONG n = (ULONG)(to - from);
        if (n > RING_FRAMES - a)
            n = RING_FRAMES - a;
        memset(A.ring + a * 2, 0, n * 4);
        from += n;
    }
}

/* Paula: windowed-sinc low-pass, used when the stream rate is above the
 * Paula rate. 19 taps, Kaiser beta 5, cutoff 0.44 x the output rate
 * (12.6 kHz at 28.6 kHz): flat to 8 kHz, -0.6 dB at 10 kHz, and the band
 * that would fold back (above 14.3 kHz) is -16 dB at 14.3, -38 dB at 16 kHz. */
static WORD lpHist[(MAX_WRITE + LP_TAPS) * 2];  /* last LP_TAPS-1 frames + input */

double sin(double);
static double sqrt_approx(double x)
{
    double r = x > 1 ? x : 1;
    int i;
    if (x <= 0)
        return 0;
    for (i = 0; i < 30; i++)
        r = 0.5 * (r + x / r);
    return r;
}
static double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0;
    int k;
    for (k = 1; k < 25; k++) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
    }
    return sum;
}

static void design_lowpass(double fc)    /* fc in cycles per input sample */
{
    const double PI = 3.14159265358979323846, beta = 5.0;
    double h[LP_TAPS], sum = 0, i0b = bessel_i0(beta);
    LONG isum = 0;
    int k, mid = LP_TAPS / 2;
    for (k = 0; k < LP_TAPS; k++) {
        double n = k - mid, r = n / mid, w;
        double sinc = n == 0 ? 2 * fc : sin(2 * PI * fc * n) / (PI * n);
        w = bessel_i0(beta * sqrt_approx(1.0 - r * r)) / i0b;
        h[k] = sinc * w;
        sum += h[k];
    }
    for (k = 0; k < LP_TAPS; k++) {
        A.lpTap[k] = (LONG)(h[k] / sum * 32768.0 + (h[k] >= 0 ? 0.5 : -0.5));
        isum += A.lpTap[k];
    }
    A.lpTap[mid] += 32768 - isum;        /* exact unity gain */
}

void arne_start(LONG srcRate)
{
    ULONG period, minPeriod = A.paula ? PAULA_MIN_PERIOD : MIN_PERIOD, i;
    volatile SagaChannel *ch = &SAGA_CHANNELS[CHANNEL];

    if (!A.ring)
        return;
    if (A.running)
        arne_stop();
    if (srcRate <= 0)
        srcRate = 44100;
    period = (ULONG)((A.clock + srcRate / 2) / srcRate);
    if (period < minPeriod)
        period = minPeriod;

    ObtainSemaphore(&A.sem);
    A.period = period;
    A.hwRate = (ULONG)(A.clock / period);
    A.step = (ULONG)((((unsigned long long)srcRate << 16) * period) / A.clock);
    A.pos = 0;
    A.prevL = A.prevR = 0;
    A.lpOn = A.paula && A.step > 0x10000;
    if (A.lpOn) {
        design_lowpass(0.44 * A.hwRate / srcRate);
        memset(lpHist, 0, sizeof(lpHist));
    }
    A.adjust = 0;
    A.curVol = 0;
    A.starved = FALSE;

    memset(A.ring, 0, RING_FRAMES * 4);
    CacheClearE(A.ring, RING_FRAMES * 4, CACRF_ClearD);

    if (A.nullOut) {
        A.running = TRUE;                 /* no hardware: the E-clock alone is the playhead */
        A.t0 = eclock_now();
    } else if (A.paula) {
        paula_silence();
        DMACON = PAULA_DMA;               /* off */
        INTENA = PAULA_INT;               /* we poll the request bits */
        for (i = 0; i < 2; i++) {
            PAULA[i].vol = 0;
            PAULA[i].ptr = i ? A.chipR : A.chipL;
            PAULA[i].len = (UWORD)(RING_FRAMES / 2);
            PAULA[i].per = (UWORD)period;
        }
        INTREQ = PAULA_INT;
        DMACON = 0x8000 | 0x0200 | PAULA_DMA;   /* both on together, looping */
        A.running = TRUE;
        A.t0 = eclock_now();
        for (i = 0; i < 100000 && !(INTREQR & 0x0080); i++)
            ;
        A.t0 = eclock_now();
        INTREQ = PAULA_INT;
    } else {
        DMACON2 = CHBIT;                  /* off */
        ch->vol = 0;
        ch->ptr = A.ring;
        ch->len = RING_FRAMES / 2;        /* pairs of stereo frames */
        ch->per = (UWORD)period;
        ch->ctrl = CTRL_16BIT | CTRL_STEREO;
        INTREQ2 = CHBIT;
        DMACON2 = 0x8000 | CHBIT;         /* on, looping */

        /* the request bit marks the start of the block: use it as time zero */
        A.running = TRUE;
        A.t0 = eclock_now();
        for (i = 0; i < 100000 && !(INTREQ2R & CHBIT); i++)
            ;
        A.t0 = eclock_now();
        INTREQ2 = CHBIT;
    }

    A.written = A.hwRate / 20;        /* start 50 ms ahead of the playhead */
    A.zeroedTo = RING_FRAMES;
    A.lastPollPos = 0;
    ReleaseSemaphore(&A.sem);
}

void arne_stop(void)
{
    if (!A.running)
        return;
    while (A.curVol > 0) {            /* ramp down: volume jumps click */
        A.curVol -= 24;
        set_hw_volume(A.curVol);
        Delay(1);
    }
    set_hw_volume(0);
    if (A.nullOut)
        ;
    else if (A.paula) {
        DMACON = PAULA_DMA;
        INTREQ = PAULA_INT;
    } else {
        DMACON2 = CHBIT;
        INTREQ2 = CHBIT;
    }
    ObtainSemaphore(&A.sem);
    A.running = FALSE;
    ReleaseSemaphore(&A.sem);
}

BOOL arne_running(void)
{
    return A.running;
}

void arne_set_volume(LONG percent)
{
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    A.targetVol = (percent * percent * 255) / 10000;   /* perceptual curve */
}

void arne_set_lowpass(BOOL on)
{
    if (on && !A.lpWanted)
        memset(lpHist, 0, sizeof(lpHist));   /* no stale history when it comes back */
    A.lpWanted = on;
}

void arne_poll(void)
{
    unsigned long long pos;
    if (!A.running)
        return;

    pos = play_pos();

    /* Ring wrapped since the last poll: pull our clock towards it. */
    if (!A.nullOut && (A.paula ? (INTREQR & 0x0080) != 0 : (INTREQ2R & CHBIT) != 0)) {
        unsigned long long k = (pos + RING_FRAMES / 2) / RING_FRAMES;
        long long expected = (long long)(k * RING_FRAMES) + (long long)(pos - A.lastPollPos) / 2;
        long long err = expected - (long long)pos;
        if (A.paula)
            INTREQ = PAULA_INT;
        else
            INTREQ2 = CHBIT;
        if (k > 0 && err > -(RING_FRAMES / 8) && err < RING_FRAMES / 8) {
            ObtainSemaphore(&A.sem);
            A.adjust += err / 4;
            ReleaseSemaphore(&A.sem);
        }
    }
    A.lastPollPos = pos;

    /* Starved: silence the whole ring so the loop does not replay old audio. */
    if (!A.starved && A.written < pos + 256) {
        memset(A.ring, 0, RING_FRAMES * 4);
        CacheClearE(A.ring, RING_FRAMES * 4, CACRF_ClearD);
        if (A.paula)
            paula_silence();
        A.starved = TRUE;
    }

    if (A.curVol != A.targetVol) {
        if (A.curVol < A.targetVol)
            A.curVol = A.curVol + VOL_STEP > A.targetVol ? A.targetVol : A.curVol + VOL_STEP;
        else
            A.curVol = A.curVol - VOL_STEP < A.targetVol ? A.targetVol : A.curVol - VOL_STEP;
        set_hw_volume(A.curVol);
    }
}

LONG arne_queued_ms(void)
{
    unsigned long long pos;
    if (!A.running || A.starved)
        return 0;
    pos = play_pos();
    if (A.written <= pos)
        return 0;
    return (LONG)(((A.written - pos) * 1000) / A.hwRate);
}

void arne_write(const WORD *in, LONG n)
{
    WORD *ring = A.ring;
    unsigned long long start, w;
    ULONG pos = A.pos, step = A.step;
    WORD pl = A.prevL, pr = A.prevR;

    if (!A.running || n <= 0)
        return;

    /* Paula plays at most ~28.6 kHz: low-pass 44.1/48 kHz input first so
     * the top octave does not alias (delay LP_TAPS/2 frames). */
    if (A.lpOn && A.lpWanted) {
        static WORD f[MAX_WRITE * 2];
        const LONG *t = A.lpTap;
        LONG i, k, mid = LP_TAPS / 2;
        WORD *h = lpHist;
        if (n > MAX_WRITE)
            n = MAX_WRITE;
        memcpy(h + (LP_TAPS - 1) * 2, in, n * 4);
        for (i = 0; i < n; i++) {
            const WORD *x = h + i * 2;          /* x[0..LP_TAPS-1] frames */
            LONG l = t[mid] * x[mid * 2], r = t[mid] * x[mid * 2 + 1];
            for (k = 0; k < mid; k++) {
                const WORD *a = x + k * 2, *b = x + (LP_TAPS - 1 - k) * 2;
                l += t[k] * ((LONG)a[0] + b[0]);
                r += t[k] * ((LONG)a[1] + b[1]);
            }
            l >>= 15;
            r >>= 15;
            f[i * 2] = (WORD)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            f[i * 2 + 1] = (WORD)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        }
        memmove(h, h + n * 2, (LP_TAPS - 1) * 4);
        in = f;
    }

    if (A.starved) {
        /* resume a little ahead of the playhead */
        unsigned long long p = play_pos();
        A.written = p + A.hwRate / 10;
        A.zeroedTo = p + RING_FRAMES;
        A.starved = FALSE;
    }
    start = w = A.written;

    /* linear interpolation: s[-1] = previous frame, s[0..n-1] = input */
    while ((pos >> 16) < (ULONG)n) {
        ULONG i = pos >> 16;
        LONG frac = (LONG)(pos & 0xFFFF);
        LONG aL, aR, bL = in[i * 2], bR = in[i * 2 + 1];
        WORD *o = ring + ((ULONG)w & RING_MASK) * 2;
        if (i == 0) {
            aL = pl;
            aR = pr;
        } else {
            aL = in[i * 2 - 2];
            aR = in[i * 2 - 1];
        }
        o[0] = (WORD)(aL + (((bL - aL) * frac) >> 16));
        o[1] = (WORD)(aR + (((bR - aR) * frac) >> 16));
        w++;
        pos += step;
    }
    A.pos = pos - ((ULONG)n << 16);
    A.prevL = in[n * 2 - 2];
    A.prevR = in[n * 2 - 1];
    A.written = w;

    /* keep silence ready beyond the write point in case we starve */
    if (A.zeroedTo < w + ZERO_AHEAD) {
        unsigned long long zf = A.zeroedTo > w ? A.zeroedTo : w;
        zero_span(zf, w + ZERO_AHEAD);
        flush_range(start, w + ZERO_AHEAD);
        if (A.paula) {                /* only the new audio and the newly zeroed span */
            paula_commit(start, w);
            paula_commit(zf, w + ZERO_AHEAD);
        }
        A.zeroedTo = w + ZERO_AHEAD;
    } else {
        flush_range(start, w);
        if (A.paula)
            paula_commit(start, w);
    }
}

LONG arne_get_vis(WORD *out, LONG count)
{
    LONG i;
    ObtainSemaphore(&A.sem);
    if (!A.running || A.starved || !A.ring) {
        ReleaseSemaphore(&A.sem);
        return 0;
    }
    {
        unsigned long long p = play_pos();
        ULONG idx = (ULONG)(p - (p >= (unsigned long long)count ? count : p)) & RING_MASK;
        for (i = 0; i < count; i++) {
            const WORD *s = A.ring + ((idx + i) & RING_MASK) * 2;
            out[i] = (WORD)(((LONG)s[0] + (LONG)s[1]) >> 1);
        }
    }
    ReleaseSemaphore(&A.sem);
    return count;
}

LONG arne_vis_rate(void)
{
    return A.hwRate;
}
