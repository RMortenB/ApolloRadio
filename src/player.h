/*
 * ApolloRadio - streaming player process.
 *
 * Runs as its own process: connects (HTTP/HTTPS), strips ICY metadata,
 * decodes MP3 (built-in MPEGDEC) or AAC (built-in FAAD2) and plays through SAGA Arne or Paula. The GUI
 * talks to it with fire-and-forget messages and polls a shared status
 * block.
 */
#ifndef APOLLORADIO_PLAYER_H
#define APOLLORADIO_PLAYER_H

#include <exec/types.h>

enum {
    PS_IDLE,
    PS_CONNECTING,
    PS_BUFFERING,
    PS_PLAYING,
    PS_RECONNECTING,
    PS_ERROR
};

typedef struct PlayerInfo {
    LONG  state;
    LONG  bufferPct;      /* buffering progress / ring fill in % */
    LONG  bitrate;        /* kbps */
    LONG  frequency;      /* Hz */
    LONG  channels;
    LONG  layer;
    char  format[16];     /* "MP3 L3", "AAC", "HE-AAC", "HE-AACv2" */
    ULONG serial;         /* serial passed to player_play() */
    char  title[256];     /* ICY StreamTitle (Latin-1) */
    char  icyName[128];
    char  message[160];   /* error or status detail */
} PlayerInfo;

BOOL  player_start(void);
void  player_shutdown(void);
void  player_play(const char *url, ULONG serial);
void  player_stop(void);
void  player_set_volume(LONG percent);
/* Copies status; returns a counter that changes whenever status changes. */
ULONG player_get_info(PlayerInfo *out);
/* Fills mono samples (-32768..32767) around the current playback point.
 * Returns the number of samples written (0 when silent). */
LONG  player_get_vis(WORD *out, LONG count);
const char *player_last_init_error(void);
/* Test switch APOLLORADIO_FILE: playing a local file, no networking at all. */
BOOL  player_file_mode(void);

#endif
