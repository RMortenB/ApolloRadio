/*
 * ApolloRadio - small helpers shared by all modules.
 */
#ifndef APOLLORADIO_UTIL_H
#define APOLLORADIO_UTIL_H

#include <exec/types.h>

/* ---- Arena allocator: many small strings, freed all at once ---- */
typedef struct ArenaChunk {
    struct ArenaChunk *next;
    ULONG used, size;
    /* data follows */
} ArenaChunk;

typedef struct Arena {
    ArenaChunk *head;
    ULONG chunkSize;
} Arena;

void  arena_init(Arena *a, ULONG chunkSize);
void *arena_alloc(Arena *a, ULONG size);
char *arena_strndup(Arena *a, const char *s, LONG len);
void  arena_free(Arena *a);

/* ---- Strings ---- */
void  str_copy(char *dst, const char *src, LONG dstSize);
void  str_append(char *dst, const char *src, LONG dstSize);
LONG  str_len(const char *s);
int   str_icmp(const char *a, const char *b);          /* Latin-1 case-insensitive */
int   str_nicmp(const char *a, const char *b, LONG n);
const char *str_istr(const char *hay, const char *needle);
extern const unsigned char lc_tab[256];
unsigned char lc_latin1(unsigned char c);
BOOL  str_contains(const char *hay, const char *word, LONG wlen);
void  str_lower(char *s);
void  str_trim(char *s);

/* Converts UTF-8 to Latin-1 in place-safe manner (dst may equal src).
 * Characters outside Latin-1 are transliterated where cheap (quotes,
 * dashes, Cyrillic, Greek) or replaced by '?'. Returns resulting length. */
LONG  utf8_to_latin1(char *dst, LONG dstSize, const char *src, LONG srcLen);
BOOL  utf8_is_valid(const char *s, LONG len);
/* Appends the Latin-1 form of a single code point. Returns bytes written. */
LONG  latin1_from_codepoint(ULONG cp, char *out, LONG room);

/* Formats an integer with thousands separators ("42,148"). */
void  fmt_thousands(char *buf, LONG v);

#endif
