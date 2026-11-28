/*
 * ApolloRadio - station records, cache files, search and sorting.
 */
#include <proto/exec.h>
#include <proto/dos.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "stationdb.h"

#define CACHE_MAGIC   0x41505243UL /* 'APRC' */
#define CACHE_VERSION 1

static const char empty[] = "";

StationDB *db_new(void)
{
    StationDB *db = AllocVec(sizeof(StationDB), MEMF_ANY | MEMF_CLEAR);
    if (db)
        arena_init(&db->arena, 256 * 1024);
    return db;
}

void db_free(StationDB *db)
{
    if (!db)
        return;
    arena_free(&db->arena);
    if (db->items)
        FreeVec(db->items);
    if (db->fileBuf)
        FreeVec(db->fileBuf);
    FreeVec(db);
}

static BOOL db_grow(StationDB *db)
{
    LONG ncap;
    Station **n;
    if (db->count < db->cap)
        return TRUE;
    ncap = db->cap ? db->cap * 2 : 256;
    n = AllocVec(ncap * sizeof(Station *), MEMF_ANY);
    if (!n)
        return FALSE;
    if (db->items) {
        CopyMem(db->items, n, db->count * sizeof(Station *));
        FreeVec(db->items);
    }
    db->items = n;
    db->cap = ncap;
    return TRUE;
}

static void append_lower(char **pp, const char *s)
{
    char *p = *pp;
    if (!s || !*s)
        return;
    while (*s)
        *p++ = lc_latin1(*s++);
    *p++ = ' ';
    *pp = p;
}

static void build_haystack(StationDB *db, Station *st)
{
    LONG len = str_len(ST_NAME(st)) + str_len(ST_COUNTRY(st)) + str_len(ST_CC(st)) +
               str_len(ST_TAGS(st)) + str_len(ST_LANG(st)) + 8;
    char *h = arena_alloc(&db->arena, len), *p = h;
    if (!h) {
        st->haystack = empty;
        return;
    }
    append_lower(&p, ST_NAME(st));
    append_lower(&p, ST_COUNTRY(st));
    append_lower(&p, ST_CC(st));
    append_lower(&p, ST_TAGS(st));
    append_lower(&p, ST_LANG(st));
    *p = 0;
    st->haystack = h;
}

static Station *db_push(StationDB *db)
{
    Station *st;
    if (!db_grow(db))
        return NULL;
    st = arena_alloc(&db->arena, sizeof(Station));
    if (st)
        db->items[db->count++] = st;
    return st;
}

Station *db_add(StationDB *db, const char *const fields[SF_COUNT], LONG bitrate, LONG votes)
{
    Station *st = db_push(db);
    LONG i;
    if (!st)
        return NULL;
    for (i = 0; i < SF_COUNT; i++) {
        const char *s = fields[i];
        LONG l = str_len(s);
        st->f[i] = l ? arena_strndup(&db->arena, s, l) : empty;
        if (!st->f[i])
            st->f[i] = empty;
    }
    st->bitrate = bitrate;
    st->votes = votes;
    build_haystack(db, st);
    return st;
}

Station *db_add_copy(StationDB *db, const Station *s)
{
    return db_add(db, s->f, s->bitrate, s->votes);
}

void db_remove_at(StationDB *db, LONG index)
{
    if (index < 0 || index >= db->count)
        return;
    memmove(&db->items[index], &db->items[index + 1], (db->count - index - 1) * sizeof(Station *));
    db->count--;
}

void db_move_to_front(StationDB *db, LONG index)
{
    Station *s;
    if (index <= 0 || index >= db->count)
        return;
    s = db->items[index];
    memmove(&db->items[1], &db->items[0], index * sizeof(Station *));
    db->items[0] = s;
}

LONG db_find_uuid(const StationDB *db, const char *uuid)
{
    LONG i;
    if (!db || !uuid || !*uuid)
        return -1;
    for (i = 0; i < db->count; i++)
        if (strcmp(db->items[i]->f[SF_UUID], uuid) == 0)
            return i;
    return -1;
}

/* ------------------------------------------------------------------ */
/* Buffered writer                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    BPTR fh;
    UBYTE buf[16384];
    LONG pos;
    BOOL err;
} Writer;

static void w_flush(Writer *w)
{
    if (w->pos && !w->err)
        if (Write(w->fh, w->buf, w->pos) != w->pos)
            w->err = TRUE;
    w->pos = 0;
}

static void w_bytes(Writer *w, const void *p, LONG n)
{
    const UBYTE *s = p;
    while (n > 0) {
        LONG chunk = sizeof(w->buf) - w->pos;
        if (chunk > n)
            chunk = n;
        CopyMem((APTR)s, w->buf + w->pos, chunk);
        w->pos += chunk;
        s += chunk;
        n -= chunk;
        if (w->pos == sizeof(w->buf))
            w_flush(w);
    }
}

static void w_long(Writer *w, ULONG v)
{
    UBYTE b[4];
    b[0] = v >> 24; b[1] = v >> 16; b[2] = v >> 8; b[3] = v;
    w_bytes(w, b, 4);
}

static BOOL write_file_atomic(const char *path, BPTR *fhOut, char *tmpPath, LONG tmpSize)
{
    str_copy(tmpPath, path, tmpSize);
    str_append(tmpPath, ".tmp", tmpSize);
    *fhOut = Open((STRPTR)tmpPath, MODE_NEWFILE);
    return *fhOut != 0;
}

static BOOL finish_file_atomic(const char *path, BPTR fh, const char *tmpPath, BOOL ok)
{
    Close(fh);
    if (!ok) {
        DeleteFile((STRPTR)tmpPath);
        return FALSE;
    }
    DeleteFile((STRPTR)path);
    return Rename((STRPTR)tmpPath, (STRPTR)path) != 0;
}

/* ------------------------------------------------------------------ */
/* Binary cache                                                       */
/* ------------------------------------------------------------------ */

BOOL db_save_cache(const StationDB *db, const char *path)
{
    Writer *w = AllocVec(sizeof(Writer), MEMF_ANY | MEMF_CLEAR);
    char tmp[256];
    LONG i, k;
    BOOL ok;

    if (!w)
        return FALSE;
    if (!write_file_atomic(path, &w->fh, tmp, sizeof(tmp))) {
        FreeVec(w);
        return FALSE;
    }
    w_long(w, CACHE_MAGIC);
    w_long(w, CACHE_VERSION);
    w_long(w, db->count);
    for (i = 0; i < db->count; i++) {
        const Station *s = db->items[i];
        for (k = 0; k < SF_COUNT; k++) {
            LONG l = str_len(s->f[k]);
            UBYTE lb[2];
            if (l > 65000)
                l = 65000;
            lb[0] = l >> 8;
            lb[1] = l;
            w_bytes(w, lb, 2);
            w_bytes(w, s->f[k], l);
            w_bytes(w, "", 1);
        }
        w_long(w, s->bitrate);
        w_long(w, s->votes);
    }
    w_flush(w);
    ok = finish_file_atomic(path, w->fh, tmp, !w->err);
    FreeVec(w);
    return ok;
}

static ULONG rd_long(const UBYTE *p)
{
    return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3];
}

static APTR read_whole_file(const char *path, LONG *sizeOut)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG size;
    APTR buf = NULL;
    if (!fh)
        return NULL;
    Seek(fh, 0, OFFSET_END);
    size = Seek(fh, 0, OFFSET_BEGINNING);
    if (size > 0) {
        buf = AllocVec(size + 1, MEMF_ANY);
        if (buf) {
            if (Read(fh, buf, size) != size) {
                FreeVec(buf);
                buf = NULL;
            } else
                ((char *)buf)[size] = 0;
        }
    }
    Close(fh);
    *sizeOut = size;
    return buf;
}

StationDB *db_load_cache(const char *path)
{
    LONG size, count, i, k;
    UBYTE *buf, *p, *end;
    StationDB *db;

    buf = read_whole_file(path, &size);
    if (!buf)
        return NULL;
    if (size < 12 || rd_long(buf) != CACHE_MAGIC || rd_long(buf + 4) != CACHE_VERSION) {
        FreeVec(buf);
        return NULL;
    }
    count = rd_long(buf + 8);
    db = db_new();
    if (!db) {
        FreeVec(buf);
        return NULL;
    }
    db->fileBuf = buf;
    p = buf + 12;
    end = buf + size;
    for (i = 0; i < count; i++) {
        Station *st = db_push(db);
        if (!st)
            goto fail;
        for (k = 0; k < SF_COUNT; k++) {
            LONG l;
            if (p + 2 > end)
                goto fail;
            l = (p[0] << 8) | p[1];
            p += 2;
            if (p + l + 1 > end)
                goto fail;
            st->f[k] = (const char *)p;
            p += l + 1;
        }
        if (p + 8 > end)
            goto fail;
        st->bitrate = rd_long(p);
        st->votes = rd_long(p + 4);
        p += 8;
        build_haystack(db, st);
    }
    return db;
fail:
    db_free(db);
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Text library files                                                 */
/* ------------------------------------------------------------------ */

static void w_clean(Writer *w, const char *s)
{
    for (; *s; s++) {
        char c = *s;
        if (c == '\t' || c == '\n' || c == '\r')
            c = ' ';
        w_bytes(w, &c, 1);
    }
}

BOOL db_save_text(const StationDB *db, const char *path)
{
    Writer *w = AllocVec(sizeof(Writer), MEMF_ANY | MEMF_CLEAR);
    char tmp[256], num[32];
    LONG i, k;
    BOOL ok;

    if (!w)
        return FALSE;
    if (!write_file_atomic(path, &w->fh, tmp, sizeof(tmp))) {
        FreeVec(w);
        return FALSE;
    }
#define TEXT_HEADER "# ApolloRadio station list v1"
    w_bytes(w, TEXT_HEADER "\n", sizeof(TEXT_HEADER));
    for (i = 0; i < db->count; i++) {
        const Station *s = db->items[i];
        for (k = 0; k < SF_COUNT; k++) {
            w_clean(w, s->f[k]);
            w_bytes(w, "\t", 1);
        }
        sprintf(num, "%ld\t%ld\n", (long)s->bitrate, (long)s->votes);
        w_bytes(w, num, str_len(num));
    }
    w_flush(w);
    ok = finish_file_atomic(path, w->fh, tmp, !w->err);
    FreeVec(w);
    return ok;
}

StationDB *db_load_text(const char *path)
{
    LONG size;
    char *buf = read_whole_file(path, &size), *line;
    StationDB *db = db_new();

    if (!db) {
        if (buf)
            FreeVec(buf);
        return NULL;
    }
    if (!buf)
        return db; /* no file yet: empty list */

    line = buf;
    while (*line) {
        char *nl = strchr(line, '\n'), *p = line;
        const char *fields[SF_COUNT + 2];
        LONG n = 0;
        if (nl)
            *nl = 0;
        /* files from 1.0 lost the header's newline: the first station
         * follows the header on the same line */
        if (strncmp(line, "# ApolloRadio station list v1 ", 30) == 0)
            p = line = line + 30;
        if (*line && *line != '#') {
            fields[n++] = p;
            while (*p && n < SF_COUNT + 2) {
                if (*p == '\t') {
                    *p = 0;
                    fields[n++] = p + 1;
                }
                p++;
            }
            if (n == SF_COUNT + 2 && *fields[SF_UUID] && *fields[SF_URL])
                db_add(db, fields, atol(fields[SF_COUNT]), atol(fields[SF_COUNT + 1]));
        }
        if (!nl)
            break;
        line = nl + 1;
    }
    FreeVec(buf);
    return db;
}

/* ------------------------------------------------------------------ */
/* Search & sort                                                      */
/* ------------------------------------------------------------------ */

#define MAX_WORDS 8

LONG db_filter(Station *const *src, LONG n, const char *query, Station **out)
{
    char q[128], *words[MAX_WORDS], *p;
    LONG nw = 0, i, k, found = 0, wl[MAX_WORDS];

    str_copy(q, query ? query : "", sizeof(q));
    str_lower(q);
    p = q;
    while (*p && nw < MAX_WORDS) {
        while (*p == ' ')
            *p++ = 0;
        if (!*p)
            break;
        words[nw] = p;
        while (*p && *p != ' ')
            p++;
        wl[nw] = p - words[nw];
        nw++;
    }
    if (nw == 0) {
        CopyMem((APTR)src, out, n * sizeof(Station *));
        return n;
    }
    for (i = 0; i < n; i++) {
        const char *h = src[i]->haystack;
        for (k = 0; k < nw; k++)
            if (!str_contains(h, words[k], wl[k]))
                break;
        if (k == nw)
            out[found++] = src[i];
    }
    return found;
}

static int cmp_votes(const void *a, const void *b)
{
    LONG va = (*(Station **)a)->votes, vb = (*(Station **)b)->votes;
    return va < vb ? 1 : va > vb ? -1 : 0;
}

/* The haystack starts with the lower-cased name: compare that directly. */
static int cmp_name(const void *a, const void *b)
{
    const unsigned char *pa = (const unsigned char *)(*(Station **)a)->haystack;
    const unsigned char *pb = (const unsigned char *)(*(Station **)b)->haystack;
    /* ignore leading symbols such as "!", "#" or quotes */
    while (*pa && !((*pa >= 'a' && *pa <= 'z') || (*pa >= '0' && *pa <= '9') || *pa >= 0xC0))
        pa++;
    while (*pb && !((*pb >= 'a' && *pb <= 'z') || (*pb >= '0' && *pb <= '9') || *pb >= 0xC0))
        pb++;
    while (*pa && *pa == *pb) {
        pa++;
        pb++;
    }
    return (int)*pa - (int)*pb;
}

static int cmp_country(const void *a, const void *b)
{
    int r = str_icmp(ST_COUNTRY(*(Station **)a), ST_COUNTRY(*(Station **)b));
    return r ? r : cmp_votes(a, b);
}

static int cmp_bitrate(const void *a, const void *b)
{
    LONG va = (*(Station **)a)->bitrate, vb = (*(Station **)b)->bitrate;
    return va < vb ? 1 : va > vb ? -1 : cmp_votes(a, b);
}

/* Bottom-up merge sort: stable and much faster than libnix qsort here. */
static void merge_sort(Station **items, LONG n, int (*cmp)(const void *, const void *))
{
    Station **tmp = AllocVec(n * sizeof(Station *), MEMF_ANY), **src = items, **dst;
    LONG width;
    if (!tmp) {
        qsort(items, n, sizeof(Station *), cmp);
        return;
    }
    dst = tmp;
    for (width = 1; width < n; width *= 2) {
        LONG lo;
        for (lo = 0; lo < n; lo += 2 * width) {
            LONG mid = lo + width < n ? lo + width : n;
            LONG hi = lo + 2 * width < n ? lo + 2 * width : n;
            LONG i = lo, j = mid, k = lo;
            while (i < mid && j < hi)
                dst[k++] = cmp(&src[j], &src[i]) < 0 ? src[j++] : src[i++];
            while (i < mid)
                dst[k++] = src[i++];
            while (j < hi)
                dst[k++] = src[j++];
        }
        { Station **t = src; src = dst; dst = t; }
    }
    if (src != items)
        CopyMem(src, items, n * sizeof(Station *));
    FreeVec(tmp);
}

void db_sort(Station **items, LONG n, LONG mode)
{
    int (*cmp)(const void *, const void *) = cmp_votes;
    switch (mode) {
    case SORT_NAME: cmp = cmp_name; break;
    case SORT_COUNTRY: cmp = cmp_country; break;
    case SORT_BITRATE: cmp = cmp_bitrate; break;
    }
    if (n > 1)
        merge_sort(items, n, cmp);
}

/* ------------------------------------------------------------------ */
/* Display helpers                                                    */
/* ------------------------------------------------------------------ */

/* The directory uses ISO long names; keep the column readable. */
const char *db_country_short(const char *c)
{
    static const char *const map[][2] = {
        { "The United States Of America", "USA" },
        { "The United Kingdom Of Great Britain And Northern Ireland", "United Kingdom" },
        { "The Russian Federation", "Russia" },
        { "The United Arab Emirates", "UAE" },
        { "Taiwan, Republic Of China", "Taiwan" },
        { "Bolivarian Republic Of Venezuela", "Venezuela" },
        { "Republic Of North Macedonia", "North Macedonia" },
        { "The Republic Of Moldova", "Moldova" },
        { "Islamic Republic Of Iran", "Iran" },
        { "Syrian Arab Republic", "Syria" },
        { "The Republic Of Korea", "South Korea" },
        { "The Democratic Peoples Republic Of Korea", "North Korea" },
        { "United Republic Of Tanzania", "Tanzania" },
        { "The Democratic Republic Of The Congo", "DR Congo" },
        { "The United States Minor Outlying Islands", "US Minor Islands" },
        { "The Lao Peoples Democratic Republic", "Laos" },
        { NULL, NULL }
    };
    LONG i;
    for (i = 0; map[i][0]; i++)
        if (c[0] == map[i][0][0] && strcmp(c, map[i][0]) == 0)
            return map[i][1];
    if (c[0] == 'T' && c[1] == 'h' && c[2] == 'e' && c[3] == ' ')
        return c + 4;
    return c;
}

void db_format_tags(char *out, LONG size, const char *tags)
{
    LONG o = 0;
    while (*tags && o < size - 3) {
        if (*tags == ',') {
            out[o++] = ',';
            out[o++] = ' ';
            tags++;
            while (*tags == ' ')
                tags++;
            continue;
        }
        out[o++] = *tags++;
    }
    out[o] = 0;
}

