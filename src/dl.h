/*
 * ApolloRadio - background jobs against the Radio Browser API
 * (https://www.radio-browser.info): downloading the station directory
 * and reporting station clicks.
 */
#ifndef APOLLORADIO_DL_H
#define APOLLORADIO_DL_H

#include <exec/types.h>
#include "stationdb.h"

enum { DL_IDLE, DL_RUNNING, DL_DONE, DL_FAILED };

typedef struct DlStatus {
    LONG state;
    LONG stations;      /* parsed so far */
    LONG bytes;         /* downloaded so far */
    LONG totalBytes;    /* -1 if unknown */
    char server[64];
    char error[160];
} DlStatus;

/* Starts the download in its own process. Result is written to cachePath
 * and handed over through dl_take_result(). */
BOOL       dl_start(const char *cachePath);
void       dl_get_status(DlStatus *out);
StationDB *dl_take_result(void);    /* main task, once state == DL_DONE */
void       dl_abort_and_wait(void); /* at exit */

/* Fire-and-forget "this station was played" report. */
void       api_register_click(const char *uuid);
void       api_wait_idle(void);     /* at exit */

#endif
