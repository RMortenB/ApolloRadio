/*
 * ApolloRadio - streaming player process.
 *
 *   socket --> ICY demux --> ring buffer --> MPEGDEC or FAAD2 (built in) --> Arne / Paula
 *
 * Everything runs in one process driven by WaitSelect(): the socket and
 * the command port are waited on together with a short timeout that keeps
 * the Arne ring topped up, so the player never blocks on the network while
 * audio is queued, and a new command interrupts whatever it is doing.
 */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <exec/memory.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include "mpegdec/defs.h"
#include "mpegdec/mpegdec.h"
#include <string.h>
#include <stdio.h>

#include "player.h"
#include "net.h"
#include "util.h"
#include "arne.h"
#include "aacdec.h"

struct Device  *TimerBase = NULL;

/* ------------------------------------------------------------------ */
/* Tunables                                                           */
/* ------------------------------------------------------------------ */

#define RING_SIZE       (1024 * 1024)
#define PREBUF_SEC      10                    /* network lead built before playing */
#define REBUF_SEC       3                     /* lead rebuilt after an underrun */
#define DEC_BUFSIZE     8192
#define DECODE_THRESH   (DEC_BUFSIZE * 2)
#define NET_CHUNK       16384
/* Decoded audio kept queued. A file operation can keep the player from running for a good
 * part of a second (disk driver and filesystem run above it), and what isn't queued then is
 * a dropout. The rings hold 1.4 s (Arne, 48 kHz) and 1.1 s (Paula). */
#define LEAD_MS         (arne_is_paula() ? 700 : 1000)
#define POLL_MS         40
#define CONNECT_TIMEOUT 15000
#define STALL_TIMEOUT   15000
#define MAX_RETRIES     4
#define AAC_BUFSIZE     (4 * AAC_MAX_FRAME)   /* linear input buffer for FAAD2 */
#define AAC_SYNC_LIMIT  65536                 /* bytes searched for the first ADTS header */

enum { PCMD_PLAY = 1, PCMD_STOP, PCMD_QUIT };

typedef struct PlayerMsg {
    struct Message msg;
    LONG  cmd;
    ULONG serial;
    char  url[1024];
} PlayerMsg;

/* ------------------------------------------------------------------ */
/* State shared with the GUI                                          */
/* ------------------------------------------------------------------ */

static struct {
    struct SignalSemaphore sem;
    PlayerInfo info;
    ULONG changes;
} S;

static struct Task    *mainTask;
static struct MsgPort *cmdPort;
static BYTE  syncSig = -1;
static struct timerequest *timerReq;
static char  initError[160];

/* Test switch (freeze bisect): APOLLORADIO_FILE=<path> plays that MP3 (or .aac: AAC ADTS) in an
 * endless loop for every PLAY, with no networking at all: the player never
 * opens bsdsocket.library and waits on timer.device instead of WaitSelect();
 * the GUI then makes no click reports or directory downloads either. */
static BOOL  fileMode;
static char  filePath[256];
/* Test switch: APOLLORADIO_DUMP=<path> writes the stream bytes the decoder reads
 * (MP3) or the ADTS frames given to FAAD2 (AAC) to <path>.in and the decoded PCM
 * to <path>.pcm (16-bit big-endian stereo), for the first stream played. */
static char  dumpPath[200];
static BPTR  dumpIn, dumpOut;

static BOOL dump_open(void)
{
    char nm[210];
    if (!dumpPath[0])
        return FALSE;
    if (!dumpIn) {
        sprintf(nm, "%s.in", dumpPath);
        dumpIn = Open((STRPTR)nm, MODE_NEWFILE);
        sprintf(nm, "%s.pcm", dumpPath);
        dumpOut = Open((STRPTR)nm, MODE_NEWFILE);
        if (!dumpIn || !dumpOut) {
            dumpPath[0] = 0;
            return FALSE;
        }
    }
    return TRUE;
}
static struct MsgPort *waitPort;      /* player process: timer.device waits in file mode */
static struct timerequest *waitReq;

/* ------------------------------------------------------------------ */
/* Player-process private state                                       */
/* ------------------------------------------------------------------ */

static struct {
    NetCtx  net;
    /* commands */
    BOOL    quit, abort, pending;
    ULONG   pendingSerial, serial;
    char    pendingUrl[1024];
    char    url[1024];
    /* network */
    NetConn *conn;
    BOOL    eof;
    ULONG   lastData;
    BPTR    file;                 /* file mode: the MP3 being played */
    /* ring */
    UBYTE  *ring;
    LONG    rHead, rTail, rAvail;
    /* ICY */
    LONG    metaInt, audioLeft, metaLeft, metaLen;
    char    meta[16 * 255 + 1];
    /* decoder */
    MPEGDEC_STREAM *mps;
    BOOL    aac;                  /* this stream is AAC (ADTS): FAAD2 instead of MPEGDEC */
    AacDec *aacd;
    UBYTE  *abuf;                 /* AAC_BUFSIZE: FAAD2 reads whole frames from here */
    LONG    aPos, aLen;
    ULONG   aBytes, aFrames;      /* for the bitrate shown */
    BOOL    decEOF;
    INT16   pcmL[MPEGDEC_PCM_SIZE], pcmR[MPEGDEC_PCM_SIZE];
    WORD    pcmOut[MPEGDEC_PCM_SIZE * 2 * 2];
    LONG   freq;
    ULONG  playedFrames;
} P;

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */


static ULONG now_ms(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return ((ULONG)ds.ds_Days * 86400UL + (ULONG)ds.ds_Minute * 60UL) * 1000UL +
           (ULONG)ds.ds_Tick * (1000UL / TICKS_PER_SECOND);
}

/* File mode: wait for any of *sigs or timeoutMs, like net_wait_sigs() but
 * on timer.device, so nothing touches the network stack. */
static void file_wait(ULONG *sigs, LONG timeoutMs)
{
    ULONG tmask = 1UL << waitPort->mp_SigBit, got;
    waitReq->tr_node.io_Command = TR_ADDREQUEST;
    waitReq->tr_time.tv_secs = timeoutMs / 1000;
    waitReq->tr_time.tv_micro = (timeoutMs % 1000) * 1000;
    SetSignal(0, tmask);
    SendIO((struct IORequest *)waitReq);
    got = Wait(*sigs | tmask);
    if (!CheckIO((struct IORequest *)waitReq))
        AbortIO((struct IORequest *)waitReq);
    WaitIO((struct IORequest *)waitReq);
    *sigs &= got;
}

static void set_state(LONG st, const char *msg)
{
    ObtainSemaphore(&S.sem);
    S.info.state = st;
    S.info.serial = P.serial;
    if (msg)
        str_copy(S.info.message, msg, sizeof(S.info.message));
    S.changes++;
    ReleaseSemaphore(&S.sem);
}

static void set_buffer_pct(LONG pct)
{
    if (pct > 100)
        pct = 100;
    if (pct == S.info.bufferPct)
        return;
    ObtainSemaphore(&S.sem);
    S.info.bufferPct = pct;
    S.changes++;
    ReleaseSemaphore(&S.sem);
}

static void clear_stream_info(void)
{
    ObtainSemaphore(&S.sem);
    S.info.title[0] = 0;
    S.info.icyName[0] = 0;
    S.info.bitrate = S.info.frequency = S.info.channels = S.info.layer = 0;
    S.info.format[0] = 0;
    S.info.bufferPct = 0;
    S.changes++;
    ReleaseSemaphore(&S.sem);
}

/* Drains the command port. Returns TRUE if the current operation must stop. */
static BOOL poll_cmds(void *unused)
{
    PlayerMsg *m;
    (void)unused;
    while ((m = (PlayerMsg *)GetMsg(cmdPort))) {
        switch (m->cmd) {
        case PCMD_PLAY:
            str_copy(P.pendingUrl, m->url, sizeof(P.pendingUrl));
            P.pendingSerial = m->serial;
            P.pending = TRUE;
            P.abort = TRUE;
            break;
        case PCMD_STOP:
            P.pending = FALSE;
            P.abort = TRUE;
            break;
        case PCMD_QUIT:
            P.pending = FALSE;
            P.abort = TRUE;
            P.quit = TRUE;
            break;
        }
        FreeVec(m);
    }
    return P.abort;
}

/* ------------------------------------------------------------------ */
/* Ring buffer                                                        */
/* ------------------------------------------------------------------ */

static void ring_reset(void)
{
    P.rHead = P.rTail = P.rAvail = 0;
}

static void ring_write(const UBYTE *src, LONG n)
{
    LONG room = RING_SIZE - P.rAvail, first;
    if (n > room)
        n = room;
    first = RING_SIZE - P.rHead;
    if (first > n)
        first = n;
    CopyMem((APTR)src, P.ring + P.rHead, first);
    if (n > first)
        CopyMem((APTR)(src + first), P.ring, n - first);
    P.rHead = (P.rHead + n) % RING_SIZE;
    P.rAvail += n;
}

static LONG ring_read(UBYTE *dst, LONG n)
{
    LONG first;
    if (n > P.rAvail)
        n = P.rAvail;
    first = RING_SIZE - P.rTail;
    if (first > n)
        first = n;
    CopyMem(P.ring + P.rTail, dst, first);
    if (n > first)
        CopyMem(P.ring, dst + first, n - first);
    P.rTail = (P.rTail + n) % RING_SIZE;
    P.rAvail -= n;
    return n;
}

/* ------------------------------------------------------------------ */
/* ICY metadata                                                       */
/* ------------------------------------------------------------------ */

static void parse_meta(void)
{
    char *t, *e, title[256];
    P.meta[P.metaLen] = 0;
    t = strstr(P.meta, "StreamTitle='");
    if (!t)
        return;
    t += 13;
    e = strstr(t, "';");
    if (!e)
        e = t + str_len(t);
    if (e - t > 0 && utf8_is_valid(t, e - t))
        utf8_to_latin1(title, sizeof(title), t, e - t);
    else {
        LONG l = e - t;
        if (l >= (LONG)sizeof(title))
            l = sizeof(title) - 1;
        CopyMem(t, title, l);
        title[l] = 0;
    }
    str_trim(title);
    ObtainSemaphore(&S.sem);
    if (strcmp(S.info.title, title) != 0) {
        str_copy(S.info.title, title, sizeof(S.info.title));
        S.changes++;
    }
    ReleaseSemaphore(&S.sem);
}

static void feed(const UBYTE *d, LONG n)
{
    while (n > 0) {
        LONG take;
        if (P.metaInt <= 0) {
            ring_write(d, n);
            return;
        }
        if (P.metaLeft > 0) {
            take = n < P.metaLeft ? n : P.metaLeft;
            if (P.metaLen + take < (LONG)sizeof(P.meta)) {
                CopyMem((APTR)d, P.meta + P.metaLen, take);
                P.metaLen += take;
            }
            P.metaLeft -= take;
            d += take;
            n -= take;
            if (P.metaLeft == 0) {
                parse_meta();
                P.audioLeft = P.metaInt;
            }
        } else if (P.audioLeft == 0) {
            P.metaLeft = d[0] * 16;
            P.metaLen = 0;
            d++;
            n--;
            if (P.metaLeft == 0)
                P.audioLeft = P.metaInt;
        } else {
            take = n < P.audioLeft ? n : P.audioLeft;
            ring_write(d, take);
            P.audioLeft -= take;
            d += take;
            n -= take;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Decoder bitstream access: reads from the ring                      */
/* ------------------------------------------------------------------ */

static INT32 bs_open(char *name, INT32 bufSize, INT32 *streamSize)
{
    (void)name;
    (void)bufSize;
    *streamSize = 0;
    return 1;
}
static void bs_close(INT32 handle) { (void)handle; }
static INT32 bs_read(INT32 handle, void *buf, INT32 n)
{
    (void)handle;
    n = ring_read(buf, n);
    if (n > 0 && dump_open())
        Write(dumpIn, buf, n);
    return n;
}
static int bs_seek(INT32 handle, INT32 pos)
{
    (void)handle;
    (void)pos;
    return 1; /* live streams cannot seek */
}
static MPEGDEC_ACCESS bsAccess = { bs_open, bs_close, bs_read, bs_seek };

/* AAC: tops up the linear input buffer from the ring. */
static void aac_fill(void)
{
    if (P.aPos > 0) {
        if (P.aLen > P.aPos)
            memmove(P.abuf, P.abuf + P.aPos, P.aLen - P.aPos);
        P.aLen -= P.aPos;
        P.aPos = 0;
    }
    if (P.aLen < AAC_BUFSIZE && P.rAvail > 0)
        P.aLen += ring_read(P.abuf + P.aLen, AAC_BUFSIZE - P.aLen);
}

static BOOL aac_decoder_open(void)
{
    LONG searched = 0, off;
    if (!P.abuf && !(P.abuf = AllocVec(AAC_BUFSIZE, MEMF_ANY)))
        return FALSE;
    P.aPos = P.aLen = 0;
    P.aBytes = P.aFrames = 0;
    P.decEOF = FALSE;
    for (;;) {   /* find the first ADTS header (the stream starts anywhere) */
        aac_fill();
        if (P.aLen < 7)
            return FALSE;
        off = aac_find_sync(P.abuf, P.aLen);
        if (off >= 0) {
            P.aPos = off;
            aac_fill();
            break;
        }
        searched += P.aLen - 6;
        if (searched > AAC_SYNC_LIMIT || (P.rAvail == 0 && P.eof))
            return FALSE;
        P.aPos = P.aLen - 6;
    }
    /* Paula plays at most ~28 kHz: HE-AAC is then decoded at the core rate
     * (downsampled SBR), which also halves the QMF synthesis. */
    P.aacd = aac_open(P.abuf, P.aLen, arne_is_paula());
    if (!P.aacd)
        return FALSE;
    P.freq = aac_rate(P.aacd);
    ObtainSemaphore(&S.sem);
    S.info.frequency = P.freq;
    S.info.channels = aac_channels(P.aacd);
    S.info.layer = 0;
    str_copy(S.info.format, "AAC", sizeof(S.info.format));
    S.changes++;
    ReleaseSemaphore(&S.sem);
    return TRUE;
}

static LONG dec_avail(void);

static LONG aac_decode_into(WORD *out, LONG maxFrames)
{
    LONG frames = 0, bad = 0;
    while (frames + AAC_PCM_FRAMES <= maxFrames) {
        LONG n, used, flen;
        if (!P.eof && dec_avail() < DECODE_THRESH)
            break;
        if (P.aLen - P.aPos < AAC_MAX_FRAME)
            aac_fill();
        if (P.aLen - P.aPos < 7) {
            P.decEOF = TRUE;
            break;
        }
        /* not at a header (bad data): skip to the next one */
        if (P.abuf[P.aPos] != 0xff || (P.abuf[P.aPos + 1] & 0xf6) != 0xf0) {
            LONG off = aac_find_sync(P.abuf + P.aPos, P.aLen - P.aPos);
            if (off < 0) {
                P.aPos = P.aLen - 6;
                if (++bad > 64) { P.decEOF = TRUE; break; }
                continue;
            }
            P.aPos += off;
            continue;
        }
        flen = ((LONG)(P.abuf[P.aPos + 3] & 3) << 11) | ((LONG)P.abuf[P.aPos + 4] << 3) | (P.abuf[P.aPos + 5] >> 5);
        if (flen > P.aLen - P.aPos) {      /* frame not complete yet */
            if (P.eof && P.rAvail == 0) { P.decEOF = TRUE; break; }
            break;
        }
        n = aac_decode(P.aacd, P.abuf + P.aPos, P.aLen - P.aPos, &used, out + frames * 2);
        if (dump_open())
            Write(dumpIn, P.abuf + P.aPos, used);
        P.aPos += used;
        if (n < 0) {
            if (++bad > 64) {
                P.decEOF = TRUE;
                break;
            }
            continue;
        }
        bad = 0;
        if (n == 0)
            continue;
        frames += n;
        P.aBytes += used;
        P.aFrames += n;
        if (P.aFrames == (ULONG)n || (P.aFrames & 0x7fff) < (ULONG)n) {   /* first frame, then every ~32k */
            LONG rate = aac_rate(P.aacd);
            ObtainSemaphore(&S.sem);
            str_copy(S.info.format, aac_format(P.aacd), sizeof(S.info.format));
            S.info.frequency = rate;
            S.info.channels = aac_channels(P.aacd);
            if (rate > 0 && P.aFrames > 0)
                S.info.bitrate = (LONG)(((unsigned long long)P.aBytes * 8 * rate / P.aFrames + 500) / 1000);
            S.changes++;
            ReleaseSemaphore(&S.sem);
        }
    }
    return frames;
}

/* Stream bytes not yet decoded: the ring plus, for AAC, the input buffer. */
static LONG dec_avail(void)
{
    return P.rAvail + (P.aac && P.abuf ? P.aLen - P.aPos : 0);
}

static LONG dec_frequency(void)
{
    return P.aac ? (P.aacd ? aac_rate(P.aacd) : 0) : (P.mps ? P.mps->dec_frequency : 0);
}

static LONG dec_bitrate(void)
{
    LONG br;
    if (P.aac) {
        ObtainSemaphore(&S.sem);
        br = S.info.bitrate;
        ReleaseSemaphore(&S.sem);
        return br;
    }
    return P.mps ? P.mps->bitrate : 0;
}

static BOOL decoder_open(void)
{
    static MPEGDEC_CTRL ctrl;
    MPEGDEC_OUTPUT out = { 1, MPEGDEC_QUALITY_HIGH, 48000 };

    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.bs_access = &bsAccess;
    ctrl.layer_1_2.force_mono = 0;
    ctrl.layer_1_2.mono = out;
    ctrl.layer_1_2.stereo = out;
    ctrl.layer_3.force_mono = 0;
    ctrl.layer_3.mono = out;
    ctrl.layer_3.stereo = out;
    ctrl.check_mpeg = 1;
    ctrl.stream_buffer_size = DEC_BUFSIZE;
    P.decEOF = FALSE;
    P.mps = MPEGDEC_open((char *)"stream", &ctrl);
    if (!P.mps)
        return FALSE;
    ObtainSemaphore(&S.sem);
    S.info.bitrate = P.mps->bitrate;
    S.info.frequency = P.mps->dec_frequency;
    S.info.channels = P.mps->dec_channels;
    S.info.layer = P.mps->layer;
    sprintf(S.info.format, "MP3 L%ld", (long)P.mps->layer);
    S.changes++;
    ReleaseSemaphore(&S.sem);
    P.freq = P.mps->dec_frequency;
    return TRUE;
}

static void decoder_close(void)
{
    if (P.mps) {
        MPEGDEC_close(P.mps);
        P.mps = NULL;
    }
    if (P.aacd) {
        aac_close(P.aacd);
        P.aacd = NULL;
    }
    if (dumpIn) {
        Close(dumpIn);
        Close(dumpOut);
        dumpIn = dumpOut = 0;
        dumpPath[0] = 0;             /* one dump per run */
    }
}

/* Decodes whole frames into an interleaved stereo buffer. */
static LONG decode_into(WORD *out, LONG maxFrames)
{
    INT16 *pcm[2];
    LONG frames = 0, bad = 0;
    if (P.aac)
        return aac_decode_into(out, maxFrames);
    pcm[0] = P.pcmL;
    pcm[1] = P.pcmR;

    while (frames + MPEGDEC_PCM_SIZE <= maxFrames) {
        LONG n, i;
        WORD *o;
        if (!P.eof && P.rAvail < DECODE_THRESH)
            break;
        n = MPEGDEC_decode_frame(P.mps, pcm);
        if (n <= 0) {
            if (n == MPEGDEC_ERR_EOF || ++bad > 64) {
                P.decEOF = TRUE;
                break;
            }
            continue;
        }
        o = out + frames * 2;
        if (P.mps->dec_channels >= 2)
            for (i = 0; i < n; i++) {
                *o++ = P.pcmL[i];
                *o++ = P.pcmR[i];
            }
        else
            for (i = 0; i < n; i++) {
                *o++ = P.pcmL[i];
                *o++ = P.pcmL[i];
            }
        frames += n;
    }
    return frames;
}

/* ------------------------------------------------------------------ */
/* Stream opening                                                     */
/* ------------------------------------------------------------------ */

static BOOL ends_with(const char *s, const char *suffix)
{
    LONG ls = str_len(s), lx = str_len(suffix);
    const char *q = strchr(s, '?');
    if (q)
        ls = q - s;
    return ls >= lx && str_nicmp(s + ls - lx, suffix, lx) == 0;
}

/* Reads a playlist body and returns the first stream URL in it. */
static BOOL playlist_first_url(NetConn *c, char *out, LONG outSize)
{
    char *buf = AllocVec(16385, MEMF_ANY), *line;
    LONG len = 0;
    BOOL found = FALSE;
    if (!buf)
        return FALSE;
    while (len < 16384) {
        LONG n = net_read(c, buf + len, 16384 - len, 10000);
        if (n <= 0)
            break;
        len += n;
    }
    buf[len] = 0;
    if (strstr(buf, "#EXT-X-")) {
        str_copy(P.net.error, "HLS streams are not supported", sizeof(P.net.error));
        FreeVec(buf);
        return FALSE;
    }
    for (line = buf; line && *line && !found;) {
        char *nl = strpbrk(line, "\r\n"), *u;
        if (nl)
            *nl = 0;
        u = strstr(line, "http://");
        if (!u)
            u = strstr(line, "https://");
        if (u) {
            str_copy(out, u, outSize);
            str_trim(out);
            found = TRUE;
        }
        line = nl ? nl + 1 : NULL;
    }
    if (!found)
        str_copy(P.net.error, "Empty playlist", sizeof(P.net.error));
    FreeVec(buf);
    return found;
}

/* Connects and validates the stream type. Follows playlists. */
static NetConn *open_stream(const char *startUrl, HttpResp *resp)
{
    char url[1024];
    LONG depth;
    str_copy(url, startUrl, sizeof(url));
    P.aac = FALSE;

    for (depth = 0; depth < 4; depth++) {
        NetConn *c = http_get(url, "Icy-MetaData: 1\r\n", resp, CONNECT_TIMEOUT);
        const char *ct;
        if (!c)
            return NULL;
        ct = resp->contentType;
        if (strstr(ct, "mpegurl") || strstr(ct, "scpls") ||
            ((ends_with(resp->finalUrl, ".m3u") || ends_with(resp->finalUrl, ".pls") ||
              ends_with(resp->finalUrl, ".m3u8")) && !strstr(ct, "audio/mpeg"))) {
            BOOL ok = playlist_first_url(c, url, sizeof(url));
            net_close(c);
            if (!ok)
                return NULL;
            continue;
        }
        if (strstr(ct, "aac")) {
            P.aac = TRUE;              /* audio/aac, audio/aacp, audio/x-aac: ADTS */
            return c;
        }
        if (strstr(ct, "mp4") || strstr(ct, "m4a")) {
            str_copy(P.net.error, "This station streams MP4 - only MP3 and AAC (ADTS) are supported", sizeof(P.net.error));
            net_close(c);
            return NULL;
        }
        if (strstr(ct, "ogg") || strstr(ct, "opus") || strstr(ct, "vorbis") || strstr(ct, "flac")) {
            str_copy(P.net.error, "This station streams Ogg/FLAC - only MP3 and AAC are supported", sizeof(P.net.error));
            net_close(c);
            return NULL;
        }
        if (strstr(ct, "text/html")) {
            str_copy(P.net.error, "The station sent a web page instead of audio", sizeof(P.net.error));
            net_close(c);
            return NULL;
        }
        return c;
    }
    str_copy(P.net.error, "Playlist nesting too deep", sizeof(P.net.error));
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Playback                                                           */
/* ------------------------------------------------------------------ */

enum { END_ABORT, END_EOF, END_ERROR };

/* Pumps one connection until it ends. Returns END_*. Playback starts
   once prebuf bytes are buffered; after an underrun, once rebuf are. */
static LONG pump(LONG prebuf, LONG rebuf)
{
    UBYTE *tmp = AllocVec(NET_CHUNK, MEMF_ANY);
    BOOL playing = FALSE;
    ULONG lastPctUpdate = 0;
    LONG result = END_ERROR;
    LONG need = prebuf;
    BOOL fileData = FALSE;   /* file mode: bytes read since the last rewind */
    ULONG portMask = 1UL << cmdPort->mp_SigBit;

    if (!tmp)
        return END_ERROR;
    set_state(PS_BUFFERING, "Buffering...");
    P.lastData = now_ms();

    for (;;) {
        ULONG sigs, now;
        BOOL wantRead;

        if (P.abort) {
            result = END_ABORT;
            break;
        }
        arne_poll();

        if (!playing) {
            if (P.rAvail >= need || (P.eof && P.rAvail > 0)) {
                if (!P.mps && !P.aacd && !(P.aac ? aac_decoder_open() : decoder_open())) {
                    str_copy(P.net.error, P.aac ? "Not an AAC (ADTS) stream (decoder could not sync)"
                                                : "Not an MP3 stream (decoder could not sync)", sizeof(P.net.error));
                    result = END_ERROR;
                    break;
                }
                playing = TRUE;
                set_state(PS_PLAYING, "");
            } else if (P.eof) {
                result = END_EOF;
                break;
            }
        }

        if (playing) {
            LONG queued;
            if (!arne_running())
                arne_start(P.freq);
            while (!P.decEOF && arne_queued_ms() < LEAD_MS && (P.eof || dec_avail() >= DECODE_THRESH)) {
                LONG frames = decode_into(P.pcmOut, MPEGDEC_PCM_SIZE * 2);
                if (frames <= 0)
                    break;
                if (dec_frequency() != P.freq && dec_frequency() > 0) {
                    P.freq = dec_frequency();
                    arne_start(P.freq);
                }
                if (dumpOut)
                    Write(dumpOut, P.pcmOut, frames * 4);
                arne_write(P.pcmOut, frames);
                P.playedFrames += frames;
            }
            queued = arne_queued_ms();
            if (queued == 0) {
                if (P.decEOF || (P.eof && dec_avail() == 0)) {
                    result = END_EOF;
                    break;
                }
                if (!P.eof && dec_avail() < DECODE_THRESH) {
                    playing = FALSE; /* underrun: rebuffer */
                    need = rebuf;
                    set_state(PS_BUFFERING, "Buffering...");
                }
            }
        }

        now = now_ms();
        if (now - lastPctUpdate > 250) {
            lastPctUpdate = now;
            /* playing: seconds of audio in hand, PREBUF_SEC = full meter */
            if (playing) {
                LONG br = dec_bitrate() > 0 ? dec_bitrate() : 128;
                set_buffer_pct((P.rAvail * 100) / (br * 125 * PREBUF_SEC));
            } else
                set_buffer_pct((P.rAvail * 100) / need);
        }

        wantRead = !P.eof && (RING_SIZE - P.rAvail) >= NET_CHUNK;
        sigs = portMask;
        if (fileMode) {
            file_wait(&sigs, POLL_MS);
        } else if (wantRead) {
            LONG w;
            w = net_wait(P.conn, &sigs, POLL_MS);
            if (w < 0) {
                str_copy(P.net.error, "Network error", sizeof(P.net.error));
                result = END_ERROR;
                break;
            }
        } else {
            net_wait_sigs(&sigs, POLL_MS);
        }

        if (sigs & portMask)
            poll_cmds(NULL);
        if (P.abort)
            continue;

        if (wantRead && fileMode) {
            LONG rounds;
            BOOL failed = FALSE;
            for (rounds = 0; rounds < 4 && (RING_SIZE - P.rAvail) >= NET_CHUNK; rounds++) {
                LONG n = Read(P.file, tmp, NET_CHUNK);
                if (n > 0) {
                    feed(tmp, n);
                    fileData = TRUE;
                    P.lastData = now_ms();
                } else if (n == 0 && fileData) {
                    Seek(P.file, 0, OFFSET_BEGINNING);   /* loop the file */
                    fileData = FALSE;
                } else {
                    str_copy(P.net.error, n == 0 ? "The file is empty" : "File read error",
                             sizeof(P.net.error));
                    failed = TRUE;
                    break;
                }
            }
            if (failed) {
                result = END_ERROR;
                break;
            }
        } else if (wantRead) {
            LONG rounds;
            for (rounds = 0; rounds < 4 && (RING_SIZE - P.rAvail) >= NET_CHUNK; rounds++) {
                LONG n;
                n = net_read_nowait(P.conn, tmp, NET_CHUNK);
                if (n > 0) {
                    feed(tmp, n);
                    P.lastData = now_ms();
                } else if (n == 0) {
                    P.eof = TRUE;
                    break;
                } else if (n == NET_WOULDBLOCK)
                    break;
                else {
                    P.eof = TRUE; /* play out what we have, then reconnect */
                    break;
                }
            }
            if (!P.eof && now_ms() - P.lastData > STALL_TIMEOUT) {
                str_copy(P.net.error, "Stream stalled", sizeof(P.net.error));
                P.eof = TRUE;
            }
        }
    }
    FreeVec(tmp);
    return result;
}

/* File mode: play filePath in a loop until stopped. */
static void play_file(void)
{
    LONG end;

    clear_stream_info();
    P.file = Open((STRPTR)filePath, MODE_OLDFILE);
    if (!P.file) {
        set_state(PS_ERROR, "APOLLORADIO_FILE: can't open the file");
        return;
    }
    ObtainSemaphore(&S.sem);
    str_copy(S.info.icyName, "local file (no network)", sizeof(S.info.icyName));
    S.changes++;
    ReleaseSemaphore(&S.sem);
    ring_reset();
    P.eof = FALSE;
    P.metaInt = 0;
    P.playedFrames = 0;
    P.net.error[0] = 0;
    P.aac = ends_with(filePath, ".aac");
    end = pump(32768, 32768);
    if (end == END_ERROR)
        set_state(PS_ERROR, P.net.error[0] ? P.net.error : "Could not play the file");
    else if (end == END_EOF && !P.abort)
        set_state(PS_IDLE, "File ended");
    decoder_close();
    Close(P.file);
    P.file = 0;
    arne_stop();
    if (P.abort && !P.pending && !P.quit)
        set_state(PS_IDLE, "Stopped");
}

static void play_url(void)
{
    LONG retries = 0;
    char url[1024];

    if (fileMode) {
        play_file();
        return;
    }

    str_copy(url, P.url, sizeof(url));
    clear_stream_info();
    set_state(PS_CONNECTING, "Connecting...");


    while (!P.abort) {
        HttpResp resp;
        LONG prebuf, rebuf, br, end;

        P.net.error[0] = 0;
        P.conn = open_stream(url, &resp);
        if (!P.conn) {
            if (P.abort)
                break;
            if (retries > 0 && retries < MAX_RETRIES) {
                retries++;
                set_state(PS_RECONNECTING, P.net.error);
                Delay(TICKS_PER_SECOND * 2);
                poll_cmds(NULL);
                continue;
            }
            set_state(PS_ERROR, P.net.error[0] ? P.net.error : "Could not connect");
            break;
        }

        ObtainSemaphore(&S.sem);
        str_copy(S.info.icyName, resp.icyName, sizeof(S.info.icyName));
        if (resp.icyBitrate)
            S.info.bitrate = resp.icyBitrate;
        S.changes++;
        ReleaseSemaphore(&S.sem);

        ring_reset();
        P.eof = FALSE;
        P.metaInt = resp.icyMetaInt;
        P.audioLeft = P.metaInt;
        P.metaLeft = 0;
        P.metaLen = 0;
        P.playedFrames = 0;

        br = resp.icyBitrate > 0 && resp.icyBitrate <= 512 ? resp.icyBitrate : 128;
        prebuf = br * 125 * PREBUF_SEC;
        if (prebuf < 32768)
            prebuf = 32768;
        if (prebuf > RING_SIZE / 2)
            prebuf = RING_SIZE / 2;
        rebuf = br * 125 * REBUF_SEC;
        if (rebuf < 32768)
            rebuf = 32768;
        if (rebuf > prebuf)
            rebuf = prebuf;

        end = pump(prebuf, rebuf);

        decoder_close();
        net_close(P.conn);
        P.conn = NULL;

        if (end == END_ABORT || P.abort)
            break;
        /* Unexpected end: reconnect unless it keeps failing right away. */
        if (P.freq > 0 && P.playedFrames > (ULONG)P.freq * 10)
            retries = 0;
        if (++retries >= MAX_RETRIES) {
            set_state(PS_ERROR, P.net.error[0] ? P.net.error : "Stream ended");
            break;
        }
        if (end == END_ERROR && P.playedFrames == 0 && retries == 1) {
            /* failed before producing any sound: likely unsupported */
            set_state(PS_ERROR, P.net.error[0] ? P.net.error : "Could not play stream");
            break;
        }
        set_state(PS_RECONNECTING, "Reconnecting...");
        Delay(TICKS_PER_SECOND);
        poll_cmds(NULL);
    }

    arne_stop();
    if (P.abort && !P.pending && !P.quit)
        set_state(PS_IDLE, "Stopped");
}

static void player_entry(void)
{
    struct Task *me = FindTask(NULL);
    BOOL ok = FALSE;

    /* The decoder's 080 routines use AMMX and E0-E23. SR bit 11 makes the
     * OS save that 64-bit state for this task on every task switch;
     * Coffin (and AmigaOS 3.2 on the V2) only do so when it is set. */
    __asm__ volatile ("ori.w #0x800,%%sr" ::: "cc");

    memset(&P, 0, sizeof(P));
    cmdPort = CreateMsgPort();
    P.ring = AllocVec(RING_SIZE, MEMF_ANY);
    if (cmdPort && P.ring && fileMode) {
        /* no network at all: timer.device for the pump's waits */
        if ((waitPort = CreateMsgPort()) &&
            (waitReq = (struct timerequest *)CreateIORequest(waitPort, sizeof(struct timerequest))) &&
            !OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)waitReq, 0))
            ok = TRUE;
        else
            str_copy(initError, "Could not open timer.device", sizeof(initError));
    } else if (cmdPort && P.ring) {
        if (!net_task_init(&P.net))
            str_copy(initError, P.net.error, sizeof(initError));
        else
            ok = TRUE;
    } else
        str_copy(initError, "Out of memory", sizeof(initError));
    P.net.abortMask = cmdPort ? 1UL << cmdPort->mp_SigBit : 0;
    P.net.abortFn = poll_cmds;
    me->tc_UserData = &P.net;

    if (!ok) {
        /* Keep the port alive so commands do not crash; just report. */
        set_state(PS_ERROR, initError);
    }
    Signal(mainTask, 1UL << syncSig);

    while (!P.quit && cmdPort) {
        if (!P.pending) {
            WaitPort(cmdPort);
            poll_cmds(NULL);
            continue;
        }
        P.pending = FALSE;
        P.abort = FALSE;
        P.serial = P.pendingSerial;
        str_copy(P.url, P.pendingUrl, sizeof(P.url));
        if (ok)
            play_url();
        else
            set_state(PS_ERROR, initError);
    }

    arne_stop();
    decoder_close();
    if (P.net.socketBase || P.net.amisslBase)
        net_task_cleanup(&P.net);
    if (waitReq) {
        if (waitReq->tr_node.io_Device)
            CloseDevice((struct IORequest *)waitReq);
        DeleteIORequest((struct IORequest *)waitReq);
        waitReq = NULL;
    }
    if (waitPort) {
        DeleteMsgPort(waitPort);
        waitPort = NULL;
    }
    if (cmdPort) {
        struct Message *m;
        while ((m = GetMsg(cmdPort)))
            FreeVec(m);
        DeleteMsgPort(cmdPort);
        cmdPort = NULL;
    }
    if (P.ring)
        FreeVec(P.ring);
    if (P.abuf)
        FreeVec(P.abuf);
    Forbid();
    Signal(mainTask, 1UL << syncSig);
}

/* ------------------------------------------------------------------ */
/* GUI-side API                                                       */
/* ------------------------------------------------------------------ */

BOOL player_start(void)
{
    struct Process *proc;
    struct MsgPort *tport;

    memset(&S, 0, sizeof(S));
    InitSemaphore(&S.sem);
    mainTask = FindTask(NULL);
    fileMode = GetVar((STRPTR)"APOLLORADIO_FILE", (STRPTR)filePath, sizeof(filePath), 0) > 0;
    if (GetVar((STRPTR)"APOLLORADIO_DUMP", (STRPTR)dumpPath, sizeof(dumpPath), 0) <= 0)
        dumpPath[0] = 0;

    if (!arne_present()) {
        str_copy(initError, "ApolloRadio needs an Apollo 68080", sizeof(initError));
        return FALSE;
    }
    if (!arne_init()) {
        str_copy(initError, "Could not set up audio output (out of memory, or Paula channels 0/1 in use)", sizeof(initError));
        return FALSE;
    }
    arne_set_volume(80);

    /* timer.device gives us the E-clock for the visualiser timing */
    tport = CreateMsgPort();
    if (tport) {
        timerReq = (struct timerequest *)CreateIORequest(tport, sizeof(struct timerequest));
        if (timerReq && OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)timerReq, 0) == 0)
            TimerBase = timerReq->tr_node.io_Device;
    }
    if (!TimerBase) {
        str_copy(initError, "Could not open timer.device", sizeof(initError));
        return FALSE;
    }

    syncSig = AllocSignal(-1);
    if (syncSig < 0)
        return FALSE;
    SetSignal(0, 1UL << syncSig);
    proc = CreateNewProcTags(NP_Entry, (ULONG)player_entry,
                             NP_Name, (ULONG)"ApolloRadio Player",
                             NP_Priority, 2,
                             NP_StackSize, 98304,   /* FAAD2's PS decoder keeps ~39 KB on the stack */
                             TAG_DONE);
    if (!proc) {
        str_copy(initError, "Could not start player process", sizeof(initError));
        return FALSE;
    }
    Wait(1UL << syncSig);
    return cmdPort != NULL;
}

static void send_cmd(LONG cmd, const char *url, ULONG serial)
{
    PlayerMsg *m;
    if (!cmdPort)
        return;
    m = AllocVec(sizeof(PlayerMsg), MEMF_PUBLIC | MEMF_CLEAR);
    if (!m)
        return;
    m->msg.mn_Length = sizeof(PlayerMsg);
    m->cmd = cmd;
    m->serial = serial;
    if (url)
        str_copy(m->url, url, sizeof(m->url));
    PutMsg(cmdPort, &m->msg);
}

void player_shutdown(void)
{
    if (cmdPort) {
        send_cmd(PCMD_QUIT, NULL, 0);
        Wait(1UL << syncSig);
    }
    arne_cleanup();
    if (syncSig >= 0) {
        FreeSignal(syncSig);
        syncSig = -1;
    }
    if (TimerBase) {
        CloseDevice((struct IORequest *)timerReq);
        TimerBase = NULL;
    }
    if (timerReq) {
        struct MsgPort *p = timerReq->tr_node.io_Message.mn_ReplyPort;
        DeleteIORequest((struct IORequest *)timerReq);
        DeleteMsgPort(p);
        timerReq = NULL;
    }
}

void player_play(const char *url, ULONG serial)
{
    send_cmd(PCMD_PLAY, url, serial);
}

void player_stop(void)
{
    send_cmd(PCMD_STOP, NULL, 0);
}

void player_set_volume(LONG percent)
{
    arne_set_volume(percent);
}

ULONG player_get_info(PlayerInfo *out)
{
    ULONG c;
    ObtainSemaphore(&S.sem);
    *out = S.info;
    c = S.changes;
    ReleaseSemaphore(&S.sem);
    return c;
}

LONG player_get_vis(WORD *out, LONG count)
{
    return arne_get_vis(out, count);
}

BOOL player_file_mode(void)
{
    return fileMode;
}

const char *player_last_init_error(void)
{
    return initError;
}
