/*
 * ApolloRadio - AAC decoding with FAAD2 (src/faad2, float build with the 68080
 * kernels). Compiled with the FAAD2 flags, so FAAD2's internal headers stay
 * out of player.c.
 */
#include <string.h>
#include "neaacdec.h"
#include "common.h"
#include "structs.h"
#include "aacdec.h"

struct AacDec {
    NeAACDecHandle h;
    LONG rate, channels;
    UBYTE sbr, ps;
};

static int aac_adts_header(const UBYTE *b, LONG len, LONG *flen)
{
    LONG n;
    if (len < 7 || b[0] != 0xff || (b[1] & 0xf6) != 0xf0)
        return 0;                    /* syncword, layer 0 */
    if (((b[2] >> 2) & 15) > 11)
        return 0;                    /* sampling frequency index */
    n = ((LONG)(b[3] & 3) << 11) | ((LONG)b[4] << 3) | (b[5] >> 5);
    if (n < 7)
        return 0;
    *flen = n;
    return 1;
}

LONG aac_find_sync(const UBYTE *buf, LONG len)
{
    LONG i, n, m;
    for (i = 0; i + 7 <= len; i++) {
        if (!aac_adts_header(buf + i, len - i, &n))
            continue;
        if (i + n == len)
            return i;
        if (i + n + 7 <= len && aac_adts_header(buf + i + n, len - i - n, &m) &&
            buf[i + n + 2] == buf[i + 2] && (buf[i + n + 3] & 0xc0) == (buf[i + 3] & 0xc0))
            return i;                /* same rate, profile and channel layout */
    }
    return -1;
}

AacDec *aac_open(const UBYTE *buf, LONG len, BOOL half)
{
    AacDec *d = faad_malloc(sizeof(AacDec));
    NeAACDecConfigurationPtr cfg;
    unsigned long rate;
    unsigned char ch;

    if (!d)
        return NULL;
    memset(d, 0, sizeof(*d));
    if (!(d->h = NeAACDecOpen())) {
        faad_free(d);
        return NULL;
    }
    cfg = NeAACDecGetCurrentConfiguration(d->h);
    cfg->outputFormat = FAAD_FMT_16BIT;
    cfg->downMatrix = 1;             /* 5.1 -> stereo */
    NeAACDecSetConfiguration(d->h, cfg);
    if (NeAACDecInit(d->h, (unsigned char *)buf, len, &rate, &ch) < 0) {
        NeAACDecClose(d->h);
        faad_free(d);
        return NULL;
    }
    if (half) {   /* not in the API: what NeAACDecInit itself sets for rates above 24 kHz */
        ((NeAACDecStruct *)d->h)->forceUpSampling = 0;
        ((NeAACDecStruct *)d->h)->downSampledSBR = 1;
    }
    d->rate = rate;
    d->channels = ch;
    return d;
}

void aac_close(AacDec *d)
{
    if (d) {
        NeAACDecClose(d->h);
        faad_free(d);
    }
}

LONG aac_decode(AacDec *d, const UBYTE *buf, LONG len, LONG *used, WORD *out)
{
    NeAACDecFrameInfo fi;
    const WORD *pcm;
    LONG n, i;

    pcm = NeAACDecDecode(d->h, &fi, (unsigned char *)buf, len);
    if (fi.error) {
        *used = 1;
        return -1;
    }
    *used = fi.bytesconsumed ? fi.bytesconsumed : 1;
    if (!pcm || !fi.samples || !fi.channels)
        return 0;
    d->rate = fi.samplerate;
    d->channels = fi.channels;
    d->sbr = fi.sbr;
    d->ps = fi.ps;
    n = fi.samples / fi.channels;
    if (n > AAC_PCM_FRAMES)
        n = AAC_PCM_FRAMES;
    if (fi.channels == 2)
        memcpy(out, pcm, n * 4);
    else if (fi.channels == 1)
        for (i = 0; i < n; i++) {
            out[2 * i] = out[2 * i + 1] = pcm[i];
        }
    else   /* downMatrix gives 2 channels for 5.1; anything else: the first two */
        for (i = 0; i < n; i++) {
            out[2 * i] = pcm[i * fi.channels];
            out[2 * i + 1] = pcm[i * fi.channels + 1];
        }
    return n;
}

LONG aac_rate(AacDec *d) { return d->rate; }
LONG aac_channels(AacDec *d) { return d->channels; }
const char *aac_format(AacDec *d)
{
    return d->ps ? "HE-AACv2" : d->sbr ? "HE-AAC" : "AAC";
}
