/*
 * ApolloRadio - small helpers shared by all modules.
 */
#include <proto/exec.h>
#include <exec/memory.h>
#include <string.h>
#include <stdio.h>
#include "util.h"

/* ------------------------------------------------------------------ */
/* Arena                                                              */
/* ------------------------------------------------------------------ */

void arena_init(Arena *a, ULONG chunkSize)
{
    a->head = NULL;
    a->chunkSize = chunkSize;
}

void *arena_alloc(Arena *a, ULONG size)
{
    ArenaChunk *c = a->head;
    UBYTE *p;

    size = (size + 3) & ~3UL;
    if (!c || c->used + size > c->size) {
        ULONG csize = a->chunkSize;
        if (size > csize)
            csize = size;
        c = AllocVec(sizeof(ArenaChunk) + csize, MEMF_ANY);
        if (!c)
            return NULL;
        c->next = a->head;
        c->used = 0;
        c->size = csize;
        a->head = c;
    }
    p = (UBYTE *)(c + 1) + c->used;
    c->used += size;
    return p;
}

char *arena_strndup(Arena *a, const char *s, LONG len)
{
    char *d = arena_alloc(a, len + 1);
    if (d) {
        CopyMem((APTR)s, d, len);
        d[len] = 0;
    }
    return d;
}

void arena_free(Arena *a)
{
    ArenaChunk *c = a->head;
    while (c) {
        ArenaChunk *n = c->next;
        FreeVec(c);
        c = n;
    }
    a->head = NULL;
}

/* ------------------------------------------------------------------ */
/* Strings                                                            */
/* ------------------------------------------------------------------ */

void str_copy(char *dst, const char *src, LONG dstSize)
{
    LONG i = 0;
    if (dstSize <= 0)
        return;
    if (src)
        while (src[i] && i < dstSize - 1) {
            dst[i] = src[i];
            i++;
        }
    dst[i] = 0;
}

void str_append(char *dst, const char *src, LONG dstSize)
{
    LONG l = str_len(dst);
    if (l < dstSize)
        str_copy(dst + l, src, dstSize - l);
}

LONG str_len(const char *s)
{
    const char *p = s;
    if (!s)
        return 0;
    while (*p)
        p++;
    return p - s;
}

const unsigned char lc_tab[256] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
    0x40, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F,
    0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F,
    0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F,
    0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D, 0x7E, 0x7F,
    0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
    0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F,
    0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
    0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF,
    0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF,
    0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xD7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xDF,
    0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF,
    0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF
};

unsigned char lc_latin1(unsigned char c)
{
    return lc_tab[c];
}

int str_icmp(const char *a, const char *b)
{
    const unsigned char *pa = (const unsigned char *)a, *pb = (const unsigned char *)b;
    for (;;) {
        unsigned char ca = lc_tab[*pa++], cb = lc_tab[*pb++];
        if (ca != cb)
            return (int)ca - (int)cb;
        if (!ca)
            return 0;
    }
}

int str_nicmp(const char *a, const char *b, LONG n)
{
    while (n-- > 0) {
        unsigned char ca = lc_tab[*(const unsigned char *)a++], cb = lc_tab[*(const unsigned char *)b++];
        if (ca != cb)
            return (int)ca - (int)cb;
        if (!ca)
            return 0;
    }
    return 0;
}

/* Case-insensitive substring search. */
const char *str_istr(const char *hay, const char *needle)
{
    unsigned char first = lc_latin1(*needle);
    LONG nlen = str_len(needle);
    if (!first)
        return hay;
    for (; *hay; hay++)
        if (lc_latin1(*hay) == first && str_nicmp(hay, needle, nlen) == 0)
            return hay;
    return NULL;
}

void str_lower(char *s)
{
    for (; *s; s++)
        *s = lc_tab[*(unsigned char *)s];
}

/* Plain (already lower-cased) substring test, tuned for the search loop. */
BOOL str_contains(const char *hay, const char *word, LONG wlen)
{
    const unsigned char *h = (const unsigned char *)hay;
    unsigned char c0 = (unsigned char)word[0], c;
    if (wlen == 1) {
        while ((c = *h++))
            if (c == c0)
                return TRUE;
        return FALSE;
    }
    while ((c = *h++)) {
        if (c == c0) {
            const unsigned char *a = h, *b = (const unsigned char *)word + 1;
            while (*b && *a == *b) {
                a++;
                b++;
            }
            if (!*b)
                return TRUE;
            if (!*a)
                return FALSE;
        }
    }
    return FALSE;
}

void str_trim(char *s)
{
    char *p = s, *e;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (p != s)
        memmove(s, p, str_len(p) + 1);
    e = s + str_len(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = 0;
}

/* ------------------------------------------------------------------ */
/* UTF-8 -> Latin-1                                                   */
/* ------------------------------------------------------------------ */

/* Cyrillic U+0410..U+044F (upper then lower case), Russian alphabet. */
static const char *const cyrillic[32] = {
    "A", "B", "V", "G", "D", "E", "Zh", "Z", "I", "J", "K", "L", "M", "N", "O", "P",
    "R", "S", "T", "U", "F", "Kh", "Ts", "Ch", "Sh", "Shch", "", "Y", "", "E", "Yu", "Ya"
};

/* Greek U+0391..U+03A9 */
static const char *const greek[25] = {
    "A", "V", "G", "D", "E", "Z", "I", "Th", "I", "K", "L", "M", "N", "X", "O", "P",
    "R", "", "S", "T", "Y", "F", "Ch", "Ps", "O"
};

static LONG put_str(char *out, LONG room, const char *s, BOOL lower)
{
    LONG n = 0;
    while (s[n] && n < room) {
        out[n] = lower ? lc_latin1(s[n]) : s[n];
        n++;
    }
    return n;
}

LONG latin1_from_codepoint(ULONG cp, char *out, LONG room)
{
    if (room <= 0)
        return 0;
    if (cp < 0x100) {
        if (cp < 0x20 && cp != '\t')
            cp = ' ';
        if (cp >= 0x80 && cp < 0xA0)
            cp = ' ';
        out[0] = (char)cp;
        return 1;
    }
    switch (cp) {
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: out[0] = '\''; return 1;
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: out[0] = '"'; return 1;
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015:
    case 0x2212: out[0] = '-'; return 1;
    case 0x2022: case 0x2027: case 0x30FB: out[0] = (char)0xB7; return 1;
    case 0x2026: return put_str(out, room, "...", FALSE);
    case 0x20AC: return put_str(out, room, "EUR", FALSE);
    case 0x2122: return put_str(out, room, "(TM)", FALSE);
    case 0x00A0: case 0x2002: case 0x2003: case 0x2009: case 0x200A: case 0x3000:
        out[0] = ' '; return 1;
    case 0x200B: case 0x200C: case 0x200D: case 0xFEFF: case 0xFE0F: return 0;
    case 0x0152: return put_str(out, room, "OE", FALSE);
    case 0x0153: return put_str(out, room, "oe", FALSE);
    case 0x0160: out[0] = 'S'; return 1;
    case 0x0161: out[0] = 's'; return 1;
    case 0x017D: out[0] = 'Z'; return 1;
    case 0x017E: out[0] = 'z'; return 1;
    case 0x0178: out[0] = 'Y'; return 1;
    case 0x0401: out[0] = (char)0xCB; return 1; /* Yo -> E diaeresis */
    case 0x0451: out[0] = (char)0xEB; return 1;
    case 0x0404: return put_str(out, room, "Ye", FALSE);
    case 0x0454: return put_str(out, room, "ye", FALSE);
    case 0x0406: out[0] = 'I'; return 1;
    case 0x0456: out[0] = 'i'; return 1;
    case 0x0407: return put_str(out, room, "Yi", FALSE);
    case 0x0457: return put_str(out, room, "yi", FALSE);
    case 0x0490: out[0] = 'G'; return 1;
    case 0x0491: out[0] = 'g'; return 1;
    }
    if (cp >= 0x0410 && cp <= 0x042F)
        return put_str(out, room, cyrillic[cp - 0x0410], FALSE);
    if (cp >= 0x0430 && cp <= 0x044F)
        return put_str(out, room, cyrillic[cp - 0x0430], TRUE);
    if (cp >= 0x0391 && cp <= 0x03A9)
        return put_str(out, room, greek[cp - 0x0391], FALSE);
    if (cp >= 0x03B1 && cp <= 0x03C9)
        return put_str(out, room, cp == 0x03C2 ? "s" : greek[cp - 0x03B1], TRUE);
    /* Latin Extended-A: strip the accent for the common letters. */
    if (cp >= 0x0100 && cp <= 0x017F) {
        static const char ext[] =
            "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
        out[0] = ext[cp - 0x0100];
        return 1;
    }
    if (cp >= 0x1F300 && cp <= 0x1FAFF)
        return 0; /* emoji: drop silently */
    out[0] = '?';
    return 1;
}

BOOL utf8_is_valid(const char *s, LONG len)
{
    const unsigned char *p = (const unsigned char *)s, *e = p + len;
    BOOL anyMulti = FALSE;
    while (p < e) {
        unsigned char c = *p;
        LONG n;
        if (c < 0x80) { p++; continue; }
        else if ((c & 0xE0) == 0xC0) n = 1;
        else if ((c & 0xF0) == 0xE0) n = 2;
        else if ((c & 0xF8) == 0xF0) n = 3;
        else return FALSE;
        p++;
        while (n--) {
            if (p >= e || (*p & 0xC0) != 0x80)
                return FALSE;
            p++;
        }
        anyMulti = TRUE;
    }
    return anyMulti;
}

LONG utf8_to_latin1(char *dst, LONG dstSize, const char *src, LONG srcLen)
{
    const unsigned char *p = (const unsigned char *)src, *e = p + srcLen;
    LONG o = 0;
    BOOL lastUnknown = FALSE;

    while (p < e && o < dstSize - 1) {
        ULONG cp;
        unsigned char c = *p++;
        if (c < 0x80)
            cp = c;
        else if ((c & 0xE0) == 0xC0 && p < e) {
            cp = ((c & 0x1F) << 6) | (*p++ & 0x3F);
        } else if ((c & 0xF0) == 0xE0 && p + 1 < e) {
            cp = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else if ((c & 0xF8) == 0xF0 && p + 2 < e) {
            cp = ((c & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        } else
            cp = c; /* not UTF-8 after all: keep the byte as Latin-1 */
        {
            char tmp[8];
            LONG n = latin1_from_codepoint(cp, tmp, sizeof(tmp)), i;
            /* collapse runs of unmappable characters into one '?' */
            if (n == 1 && tmp[0] == '?' && cp != '?') {
                if (lastUnknown)
                    continue;
                lastUnknown = TRUE;
            } else if (n > 0)
                lastUnknown = FALSE;
            for (i = 0; i < n && o < dstSize - 1; i++)
                dst[o++] = tmp[i];
        }
    }
    dst[o] = 0;
    return o;
}

void fmt_thousands(char *buf, LONG v)
{
    char tmp[16];
    LONG len, i, o = 0, lead;
    BOOL neg = v < 0;
    sprintf(tmp, "%ld", (long)(neg ? -v : v));
    len = str_len(tmp);
    if (neg)
        buf[o++] = '-';
    lead = len % 3;
    if (lead == 0)
        lead = 3;
    for (i = 0; i < len; i++) {
        if (i > 0 && (i - lead) % 3 == 0)
            buf[o++] = ',';
        buf[o++] = tmp[i];
    }
    buf[o] = 0;
}
