/*
 * ApolloRadio - AAC decoding (FAAD2, src/faad2) for the player.
 *
 * ADTS streams: AAC-LC, HE-AAC (SBR) and HE-AAC v2 (PS). Output is 16-bit
 * interleaved stereo (mono is doubled, more channels are mixed down).
 */
#ifndef APOLLORADIO_AACDEC_H
#define APOLLORADIO_AACDEC_H

#include <exec/types.h>

#define AAC_MAX_FRAME   8192     /* an ADTS frame is at most 8191 bytes */
#define AAC_PCM_FRAMES  2048     /* stereo frames per decoded AAC frame, at most */

typedef struct AacDec AacDec;

/* Offset of the first ADTS header in buf that is followed by another one at
 * its frame length (or ends the buffer exactly), or -1. */
LONG    aac_find_sync(const UBYTE *buf, LONG len);

/* half: downsampled SBR (HE-AAC output at the core rate, 22.05/24 kHz), for
 * Paula. buf must start with an ADTS header. NULL on failure. */
AacDec *aac_open(const UBYTE *buf, LONG len, BOOL half);
void    aac_close(AacDec *d);

/* Decodes one frame from buf (which must start at a header). Returns the stereo
 * frames written to out (0 if the frame gave no audio) or -1 on an error;
 * *used is always set (on error: 1 byte, to resync). */
LONG    aac_decode(AacDec *d, const UBYTE *buf, LONG len, LONG *used, WORD *out);

/* After a decode: output rate, source channels and the format name
 * ("AAC", "HE-AAC", "HE-AACv2"). */
LONG    aac_rate(AacDec *d);
LONG    aac_channels(AacDec *d);
const char *aac_format(AacDec *d);

#endif
