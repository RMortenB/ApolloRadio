/*
 * ApolloRadio - Radio Browser directory download (streaming JSON parse)
 * and click reporting, each in a short-lived process of its own.
 */
#include <proto/exec.h>
#include <proto/dos.h>
#include <exec/memory.h>
#include <dos/dostags.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "dl.h"
#include "net.h"
#include "util.h"

static const char *const servers[] = {
    "all.api.radio-browser.info",
    "de1.api.radio-browser.info",
    "fi1.api.radio-browser.info",
    "de2.api.radio-browser.info",
    NULL
};

/* The codecs the built-in decoders handle: MP3 (MPEGDEC), AAC and HE-AAC (FAAD2;
 * Radio Browser calls HE-AAC "AAC+"). One query each, into the same list. */
#define LIST_QUERY "/json/stations/search?codec=%s&hidebroken=true&order=votes&reverse=true&limit=100000"
static const char *const codecs[] = { "MP3", "AAC", "AAC%2B", NULL };

#define READ_CHUNK  65536
#define FIELD_MAX   1024

static struct SignalSemaphore sem;
static BOOL     semInit;
static DlStatus st;
static StationDB *result;
static char     cachePath[256];
static struct Process *volatile dlProc;
static volatile BOOL dlAbort;

static void init_sem(void)
{
    if (!semInit) {
        InitSemaphore(&sem);
        semInit = TRUE;
    }
}

/* ------------------------------------------------------------------ */
/* Streaming JSON reader                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    NetConn *c;
    UBYTE *buf;
    LONG pos, len;
    LONG total;
    BOOL eof;
} JR;

static BOOL jr_fill(JR *r)
{
    LONG n;
    if (r->eof)
        return FALSE;
    n = net_read(r->c, r->buf, READ_CHUNK, 30000);
    if (n <= 0) {
        r->eof = TRUE;
        return FALSE;
    }
    r->pos = 0;
    r->len = n;
    r->total += n;
    ObtainSemaphore(&sem);
    st.bytes = r->total;
    ReleaseSemaphore(&sem);
    return TRUE;
}

static int jr_get(JR *r)
{
    if (r->pos >= r->len && !jr_fill(r))
        return -1;
    return r->buf[r->pos++];
}

static int jr_peek(JR *r)
{
    if (r->pos >= r->len && !jr_fill(r))
        return -1;
    return r->buf[r->pos];
}

static int jr_skip_ws(JR *r)
{
    int c;
    while ((c = jr_peek(r)) == ' ' || c == '\n' || c == '\r' || c == '\t')
        r->pos++;
    return c;
}

static LONG put_utf8(char *out, LONG o, LONG max, ULONG cp)
{
    if (cp < 0x80) {
        if (o < max) out[o++] = (char)cp;
    } else if (cp < 0x800) {
        if (o + 1 < max) {
            out[o++] = (char)(0xC0 | (cp >> 6));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (cp < 0x10000) {
        if (o + 2 < max) {
            out[o++] = (char)(0xE0 | (cp >> 12));
            out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (o + 3 < max) {
        out[o++] = (char)(0xF0 | (cp >> 18));
        out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[o++] = (char)(0x80 | (cp & 0x3F));
    }
    return o;
}

static LONG hex4(JR *r)
{
    LONG v = 0, i;
    for (i = 0; i < 4; i++) {
        int c = jr_get(r);
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

/* Reads a JSON string (opening quote already consumed) as UTF-8 into out
 * (if out != NULL). Returns length, or -1 on error. */
static LONG jr_string(JR *r, char *out, LONG max)
{
    LONG o = 0;
    max--;
    for (;;) {
        int c = jr_get(r);
        if (c < 0)
            return -1;
        if (c == '"')
            break;
        if (c == '\\') {
            c = jr_get(r);
            switch (c) {
            case 'n': case 'r': case 't': case 'b': case 'f': c = ' '; break;
            case 'u': {
                LONG cp = hex4(r);
                if (cp < 0)
                    return -1;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    /* surrogate pair */
                    if (jr_get(r) == '\\' && jr_get(r) == 'u') {
                        LONG lo = hex4(r);
                        if (lo >= 0xDC00 && lo <= 0xDFFF)
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                }
                if (out)
                    o = put_utf8(out, o, max, (ULONG)cp);
                continue;
            }
            case -1: return -1;
            default: break; /* \" \\ \/ */
            }
        }
        if (out && o < max)
            out[o++] = (char)c;
    }
    if (out)
        out[o] = 0;
    return o;
}

/* Skips any JSON value. */
static BOOL jr_skip_value(JR *r)
{
    int c = jr_skip_ws(r);
    if (c == '"') {
        r->pos++;
        return jr_string(r, NULL, 0) >= 0;
    }
    if (c == '{' || c == '[') {
        LONG depth = 0;
        do {
            c = jr_get(r);
            if (c < 0)
                return FALSE;
            if (c == '"') {
                if (jr_string(r, NULL, 0) < 0)
                    return FALSE;
            } else if (c == '{' || c == '[')
                depth++;
            else if (c == '}' || c == ']')
                depth--;
        } while (depth > 0);
        return TRUE;
    }
    /* number / true / false / null */
    while ((c = jr_peek(r)) >= 0 && c != ',' && c != '}' && c != ']' &&
           c != ' ' && c != '\n' && c != '\r' && c != '\t')
        r->pos++;
    return c >= 0;
}

static LONG jr_int(JR *r)
{
    char num[24];
    LONG n = 0;
    int c = jr_skip_ws(r);
    if (c == '"') { /* tolerate numbers sent as strings */
        r->pos++;
        if (jr_string(r, num, sizeof(num)) < 0)
            return 0;
        return atol(num);
    }
    while ((c = jr_peek(r)) >= 0 && ((c >= '0' && c <= '9') || c == '-' || c == '.' ||
                                     c == 'e' || c == 'E' || c == '+' || (c >= 'a' && c <= 'z'))) {
        if (n < (LONG)sizeof(num) - 1)
            num[n++] = (char)c;
        r->pos++;
    }
    num[n] = 0;
    return atol(num);
}

/* ------------------------------------------------------------------ */
/* Station list parsing                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    char raw[SF_COUNT][FIELD_MAX];
    char url[FIELD_MAX];
    char conv[SF_COUNT][FIELD_MAX];
    char key[64];
} ParseBuf;

static LONG key_to_field(const char *k)
{
    switch (k[0]) {
    case 's': if (!strcmp(k, "stationuuid")) return SF_UUID; break;
    case 'n': if (!strcmp(k, "name")) return SF_NAME; break;
    case 'u': if (!strcmp(k, "url_resolved")) return SF_URL;
              if (!strcmp(k, "url")) return 100;
              break;
    case 'h': if (!strcmp(k, "homepage")) return SF_HOMEPAGE;
              if (!strcmp(k, "hls")) return 103;
              break;
    case 'c': if (!strcmp(k, "country")) return SF_COUNTRY;
              if (!strcmp(k, "countrycode")) return SF_CC;
              if (!strcmp(k, "codec")) return SF_CODEC;
              break;
    case 't': if (!strcmp(k, "tags")) return SF_TAGS; break;
    case 'l': if (!strcmp(k, "language")) return SF_LANG; break;
    case 'b': if (!strcmp(k, "bitrate")) return 101; break;
    case 'v': if (!strcmp(k, "votes")) return 102; break;
    }
    return -1;
}

static BOOL parse_station(JR *r, ParseBuf *pb, StationDB *db)
{
    LONG i, bitrate = 0, votes = 0, hls = 0;
    const char *fields[SF_COUNT];
    int c;

    for (i = 0; i < SF_COUNT; i++)
        pb->raw[i][0] = 0;
    pb->url[0] = 0;

    if (jr_skip_ws(r) != '{')
        return FALSE;
    r->pos++;
    for (;;) {
        LONG f;
        c = jr_skip_ws(r);
        if (c == '}') {
            r->pos++;
            break;
        }
        if (c == ',') {
            r->pos++;
            continue;
        }
        if (c != '"')
            return FALSE;
        r->pos++;
        if (jr_string(r, pb->key, sizeof(pb->key)) < 0)
            return FALSE;
        if (jr_skip_ws(r) != ':')
            return FALSE;
        r->pos++;
        f = key_to_field(pb->key);
        c = jr_skip_ws(r);
        if (f == 101)
            bitrate = jr_int(r);
        else if (f == 102)
            votes = jr_int(r);
        else if (f == 103)
            hls = jr_int(r);
        else if (f >= 0 && c == '"') {
            char *dst = f == 100 ? pb->url : pb->raw[f];
            r->pos++;
            if (jr_string(r, dst, FIELD_MAX) < 0)
                return FALSE;
        } else if (!jr_skip_value(r))
            return FALSE;
    }

    if (!pb->raw[SF_URL][0])
        str_copy(pb->raw[SF_URL], pb->url, FIELD_MAX);
    pb->raw[SF_FAVICON][0] = 0; /* not used on the Amiga: save memory */

    for (i = 0; i < SF_COUNT; i++) {
        if (i == SF_URL || i == SF_UUID || i == SF_HOMEPAGE)
            str_copy(pb->conv[i], pb->raw[i], FIELD_MAX); /* keep URLs byte-exact */
        else
            utf8_to_latin1(pb->conv[i], FIELD_MAX, pb->raw[i], str_len(pb->raw[i]));
        str_trim(pb->conv[i]);
        fields[i] = pb->conv[i];
    }
    if (!pb->conv[SF_UUID][0] || !pb->conv[SF_NAME][0] || !pb->conv[SF_URL][0])
        return TRUE; /* skip junk entry */
    if (hls || (str_len(pb->conv[SF_URL]) > 5 &&
        !str_nicmp(pb->conv[SF_URL] + str_len(pb->conv[SF_URL]) - 5, ".m3u8", 5)))
        return TRUE; /* HLS (mostly AAC broadcasters): the player can't play it */
    if (!db_add(db, fields, bitrate, votes))
        return FALSE;
    return TRUE;
}

/* Adds one codec's stations from server to db. */
static BOOL download_codec(const char *server, const char *codec, StationDB *db, LONG doneBytes)
{
    char url[256];
    HttpResp resp;
    JR r;
    ParseBuf *pb;
    BOOL ok = FALSE;

    memset(&r, 0, sizeof(r));
    r.total = doneBytes;
    sprintf(url, "http://%s" LIST_QUERY, server, codec);
    r.c = http_get(url, NULL, &resp, 20000);
    if (!r.c)
        return FALSE;

    ObtainSemaphore(&sem);
    st.totalBytes = resp.contentLength >= 0 ? doneBytes + resp.contentLength : -1;
    ReleaseSemaphore(&sem);

    r.buf = AllocVec(READ_CHUNK, MEMF_ANY);
    pb = AllocVec(sizeof(ParseBuf), MEMF_ANY);
    if (!r.buf || !pb)
        goto out;

    if (jr_skip_ws(&r) != '[') {
        str_copy(net_ctx()->error, "Unexpected reply from server", sizeof(net_ctx()->error));
        goto out;
    }
    r.pos++;
    for (;;) {
        int c = jr_skip_ws(&r);
        if (c == ']') {
            ok = TRUE;
            break;
        }
        if (c == ',') {
            r.pos++;
            continue;
        }
        if (c < 0 || dlAbort)
            break;
        if (!parse_station(&r, pb, db))
            break;
        if ((db->count & 255) == 0) {
            ObtainSemaphore(&sem);
            st.stations = db->count;
            ReleaseSemaphore(&sem);
        }
    }
    if (!ok && !net_ctx()->error[0])
        str_copy(net_ctx()->error, "Download interrupted", sizeof(net_ctx()->error));

out:
    if (r.buf)
        FreeVec(r.buf);
    if (pb)
        FreeVec(pb);
    net_close(r.c);
    return ok;
}

static StationDB *download_from(const char *server)
{
    StationDB *db = db_new();
    LONG i;
    if (!db)
        return NULL;
    for (i = 0; codecs[i]; i++) {
        LONG done;
        ObtainSemaphore(&sem);
        done = st.bytes;
        ReleaseSemaphore(&sem);
        if (!download_codec(server, codecs[i], db, done) || dlAbort) {
            db_free(db);
            return NULL;
        }
    }
    return db;
}

static BOOL dl_abort_fn(void *data)
{
    (void)data;
    return dlAbort;
}

static void dl_entry(void)
{
    NetCtx ctx;
    StationDB *db = NULL;
    LONG i;

    memset(&ctx, 0, sizeof(ctx));
    ctx.abortMask = SIGBREAKF_CTRL_C;
    ctx.abortFn = dl_abort_fn;

    if (net_task_init(&ctx)) {
        for (i = 0; servers[i] && !db && !dlAbort; i++) {
            ObtainSemaphore(&sem);
            str_copy(st.server, servers[i], sizeof(st.server));
            st.bytes = 0;
            st.stations = 0;
            ReleaseSemaphore(&sem);
            ctx.error[0] = 0;
            db = download_from(servers[i]);
        }
    }

    if (db && db->count > 0) {
        ObtainSemaphore(&sem);
        st.stations = db->count;
        ReleaseSemaphore(&sem);
        db_save_cache(db, cachePath);
    } else if (db) {
        db_free(db);
        db = NULL;
        str_copy(ctx.error, "The server returned no stations", sizeof(ctx.error));
    }

    ObtainSemaphore(&sem);
    result = db;
    st.state = db ? DL_DONE : DL_FAILED;
    if (!db)
        str_copy(st.error, dlAbort ? "Cancelled" : (ctx.error[0] ? ctx.error : "Download failed"),
                 sizeof(st.error));
    ReleaseSemaphore(&sem);

    net_task_cleanup(&ctx);
    Forbid();
    dlProc = NULL;
}

BOOL dl_start(const char *path)
{
    init_sem();
    if (dlProc)
        return FALSE;
    str_copy(cachePath, path, sizeof(cachePath));
    ObtainSemaphore(&sem);
    memset(&st, 0, sizeof(st));
    st.state = DL_RUNNING;
    st.totalBytes = -1;
    if (result) {
        db_free(result);
        result = NULL;
    }
    ReleaseSemaphore(&sem);
    dlAbort = FALSE;
    Forbid();
    dlProc = CreateNewProcTags(NP_Entry, (ULONG)dl_entry,
                               NP_Name, (ULONG)"ApolloRadio Downloader",
                               NP_Priority, -1,
                               NP_StackSize, 32768,
                               TAG_DONE);
    Permit();
    if (!dlProc) {
        st.state = DL_FAILED;
        str_copy(st.error, "Could not start download process", sizeof(st.error));
        return FALSE;
    }
    return TRUE;
}

void dl_get_status(DlStatus *out)
{
    init_sem();
    ObtainSemaphore(&sem);
    *out = st;
    ReleaseSemaphore(&sem);
}

StationDB *dl_take_result(void)
{
    StationDB *db;
    init_sem();
    ObtainSemaphore(&sem);
    db = result;
    result = NULL;
    if (st.state == DL_DONE || st.state == DL_FAILED)
        st.state = DL_IDLE;
    ReleaseSemaphore(&sem);
    return db;
}

void dl_abort_and_wait(void)
{
    dlAbort = TRUE;
    Forbid();
    if (dlProc)
        Signal(&((struct Process *)dlProc)->pr_Task, SIGBREAKF_CTRL_C);
    Permit();
    while (dlProc)
        Delay(2);
    if (result) {
        db_free(result);
        result = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Click reporting                                                    */
/* ------------------------------------------------------------------ */

static struct Process *volatile clickProc;
static char clickUuid[64];

static BOOL click_abort_fn(void *data)
{
    (void)data;
    return TRUE;
}

static void click_entry(void)
{
    NetCtx ctx;
    char url[160];
    memset(&ctx, 0, sizeof(ctx));
    ctx.abortMask = SIGBREAKF_CTRL_C;
    ctx.abortFn = click_abort_fn;
    if (net_task_init(&ctx)) {
        HttpResp resp;
        NetConn *c;
        sprintf(url, "http://%s/json/url/%s", servers[0], clickUuid);
        c = http_get(url, NULL, &resp, 10000);
        if (c) {
            char buf[512];
            while (net_read(c, buf, sizeof(buf), 5000) > 0)
                ;
            net_close(c);
        }
    }
    net_task_cleanup(&ctx);
    Forbid();
    clickProc = NULL;
}

void api_register_click(const char *uuid)
{
    if (clickProc || !uuid || !*uuid)
        return;
    str_copy(clickUuid, uuid, sizeof(clickUuid));
    Forbid();
    clickProc = CreateNewProcTags(NP_Entry, (ULONG)click_entry,
                                  NP_Name, (ULONG)"ApolloRadio Click",
                                  NP_Priority, -1,
                                  NP_StackSize, 16384,
                                  TAG_DONE);
    Permit();
}

void api_wait_idle(void)
{
    Forbid();
    if (clickProc)
        Signal(&((struct Process *)clickProc)->pr_Task, SIGBREAKF_CTRL_C);
    Permit();
    while (clickProc)
        Delay(2);
}
