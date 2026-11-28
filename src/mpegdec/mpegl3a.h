/*
 * Part of ApolloRadio's build of MPEGALibrary. Free software under the GNU
 * Lesser General Public License, version 3 or later (see COPYING.LESSER).
 */
/* ApolloRadio: Layer III front end in 68080 assembly (MPEGL3A-080.s). */
#ifndef MPEGL3A_H
#define MPEGL3A_H

typedef struct {
   UINT32 *val;   // nbits-wide lookup: leaf pair or node pointer (count1: 4 INT16 per entry)
   UINT8 *len;    // bits used by a leaf, 0 = node
   UINT32 nbits;
} HUFFA_TAB;

typedef struct {
   INT16 count;       // samples in the band
   INT16 k;           // scalefactor term (preflag, scalefac_scale, subblock gain applied)
} MPEG3A_DQBAND;      // MPEG3A_dequant derives the tables and the shift from gk - 2k

#define R(r) __asm(#r)
UINT32 HUFFA_pairs( UINT8 *buf R(a0), INT16 *x R(a1), const HUFFA_TAB *t R(a2),
                    UINT32 pos R(d0), UINT32 count R(d1), UINT32 linbits R(d2) );
UINT32 HUFFA_quads( UINT8 *buf R(a0), INT16 *x R(a1), const HUFFA_TAB *t R(a2),
                    UINT32 pos R(d0), INT32 max_bits R(d1), UINT32 n R(d2) );
INT16 *MPEG3A_dequant( INT16 *is R(a0), INT16 *xr R(a1), const MPEG3A_DQBAND *b R(a2),
                       UINT32 nb R(d0), const INT32 *pow43 R(a3), UINT32 zeros R(d1),
                       INT32 gk R(d2), const INT32 *pow4 R(d3), const INT32 *pre R(d4) );
void MPEG3A_ms( INT16 *x0 R(a0), INT16 *x1 R(a1), UINT32 n R(d0) );     // AMMX
// Side info from its bytes (mode bit 0: MPEG-1, bit 1: stereo) and MPEG-1 scalefactors
// from the Huffman ring (mode 0 long / 1 short / 2 mixed, mask: long band groups to read)
void MPEG3A_side_info( const UINT8 *sib R(a0), void *si R(a1), UINT32 mode R(d0), UINT32 channels R(d1) );
UINT32 MPEG3A_scale1( const UINT8 *buf R(a0), void *sf R(a1), UINT32 pos R(d0), UINT32 slen1 R(d1),
                      UINT32 slen2 R(d2), UINT32 mode R(d3), UINT32 mask R(d4) );
#undef R

#define MPEG3A_MS MPEG3A_ms

#endif
