/*
 * ApolloRadio - direct audio output, no AHI: 16-bit stereo on the Apollo
 * SAGA "Arne" chip (Vampire V4), or 8-bit stereo on Paula channels 0/1 on
 * the V2 boards, which have no Arne. Chosen from the board ID at init.
 *
 * One looping DMA channel plays a ring of 16-bit stereo frames from fast
 * RAM. The playback position is derived from the E-clock and the channel
 * period, kept honest by the channel's "block start" request bit that
 * fires each time the ring wraps. Decoded audio is resampled to the exact
 * hardware rate (PAL clock / period), so nothing drifts.
 */
#ifndef APOLLORADIO_ARNE_H
#define APOLLORADIO_ARNE_H

#include <exec/types.h>

BOOL arne_init(void);              /* main task, before the player starts */
void arne_cleanup(void);
BOOL arne_present(void);           /* 68080 */
BOOL arne_is_paula(void);          /* after arne_init: TRUE on a V2 (Paula 8-bit) */
BOOL arne_is_null(void);           /* test switch APOLLORADIO_AUDIO=NULL: no audio hardware */

void arne_start(LONG srcRate);     /* player task */
void arne_stop(void);
BOOL arne_running(void);
void arne_poll(void);              /* call often: volume glide, wrap sync, underruns */
LONG arne_queued_ms(void);         /* audio queued ahead of the playhead */
void arne_write(const WORD *stereo, LONG frames);  /* at srcRate, interleaved */
void arne_set_volume(LONG percent);
void arne_set_lowpass(BOOL on);    /* Paula anti-alias filter, any task, takes effect at once */

/* Any task: mono samples at the playhead for the visualiser. */
LONG arne_get_vis(WORD *out, LONG count);
LONG arne_vis_rate(void);

#endif
