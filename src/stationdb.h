/*
 * ApolloRadio - station records, the downloaded directory, and the
 * user's favourites / recently played lists.
 */
#ifndef APOLLORADIO_STATIONDB_H
#define APOLLORADIO_STATIONDB_H

#include <exec/types.h>
#include "util.h"

enum {
    SF_UUID, SF_NAME, SF_URL, SF_HOMEPAGE, SF_FAVICON,
    SF_COUNTRY, SF_CC, SF_TAGS, SF_LANG, SF_CODEC,
    SF_COUNT
};

typedef struct Station {
    const char *f[SF_COUNT];
    const char *haystack;   /* lower-cased "name country cc tags language" */
    LONG bitrate;
    LONG votes;
} Station;

#define ST_NAME(s)    ((s)->f[SF_NAME])
#define ST_URL(s)     ((s)->f[SF_URL])
#define ST_UUID(s)    ((s)->f[SF_UUID])
#define ST_COUNTRY(s) ((s)->f[SF_COUNTRY])
#define ST_TAGS(s)    ((s)->f[SF_TAGS])
#define ST_LANG(s)    ((s)->f[SF_LANG])
#define ST_CODEC(s)   ((s)->f[SF_CODEC])
#define ST_HOME(s)    ((s)->f[SF_HOMEPAGE])
#define ST_CC(s)      ((s)->f[SF_CC])

/* A growable set of stations that owns its strings. */
typedef struct StationDB {
    Arena    arena;
    Station **items;       /* stable pointers, Station structs live in arena */
    LONG     count, cap;
    APTR     fileBuf;      /* cache file image the strings point into */
} StationDB;

StationDB *db_new(void);
void       db_free(StationDB *db);
/* Copies the field strings. fields[] may contain NULLs. */
Station   *db_add(StationDB *db, const char *const fields[SF_COUNT], LONG bitrate, LONG votes);
Station   *db_add_copy(StationDB *db, const Station *s);
void       db_remove_at(StationDB *db, LONG index);
void       db_move_to_front(StationDB *db, LONG index);
LONG       db_find_uuid(const StationDB *db, const char *uuid);

/* Binary station cache (fast to load). */
BOOL       db_save_cache(const StationDB *db, const char *path);
StationDB *db_load_cache(const char *path);

/* Plain-text library files (favourites, recents). */
BOOL       db_save_text(const StationDB *db, const char *path);
StationDB *db_load_text(const char *path);

/* Search: every word of 'query' must occur in the station's haystack.
 * Writes matching pointers to out[] and returns how many. */
LONG       db_filter(Station *const *src, LONG n, const char *query, Station **out);

enum { SORT_VOTES, SORT_NAME, SORT_COUNTRY, SORT_BITRATE, SORT_COUNT };
void       db_sort(Station **items, LONG n, LONG mode);

/* Short display form of the directory's long ISO country names. */
const char *db_country_short(const char *country);
/* "rock,pop" -> "rock, pop" */
void       db_format_tags(char *out, LONG size, const char *tags);

#endif
