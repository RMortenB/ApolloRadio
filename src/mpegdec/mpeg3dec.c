/*
* This file is part of MPEGALibrary.
* Copyright (C) 1999 Stephane Tavenard
* 
* MPEGALibrary is free software: you can redistribute it and/or modify
* it under the terms of the GNU Lesser General Public License as published by
* the Free Software Foundation, either version 3 of the License, or
* (at your option) any later version.
*
* MPEGALibrary is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU Lesser General Public License for more details.
*
* You should have received a copy of the GNU Lesser General Public License
* along with MPEGALibrary.  If not, see <http://www.gnu.org/licenses/>.
*
* Modified for ApolloRadio (Apollo 68080), 2026; changes are marked "ApolloRadio".
*
*/
/*------------------------------------------------------------------------------

    File    :   MPEG3DEC.c

    Author  :   Stéphane TAVENARD

    $VER:   MPEG3DEC.c  1.1  (24/05/1999)

    (C) Copyright 1997-1999 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |15/03/1997| Initial revision                                     ST
    1   |31/03/1997| First aminet release                                 ST
    2   |13/05/1997| Fixed bug in imdct_number                            ST
    3   |23/05/1997| Added MPEGDEC_ERR_xxx                                ST
    4   |27/05/1997| Added MPEGIMDCT                                      ST
    5   |05/06/1997| FPU Optimized version                                ST
    6   |07/06/1997| Use now BSTR_read_bytes & HUFF_fill_bytes            ST
    7   |08/07/1997| Optimized dequantization for INT arithmetic          ST
    8   |13/07/1997| Optimized mono_forced decoding                       ST
    9   |14/07/1997| Optimized stereo function with nul bands             ST
    10  |14/07/1997| Added MPEG3_get_nul_pos, optimized dequantization    ST
    11  |24/05/1999| Suppressed all static vars to allow multi-decoding   ST

    ------------------------------------------------------------------------

    MPEG layer III decoding functions

------------------------------------------------------------------------------*/


#include "defs.h"
#include "bitstr.h"
#include "mpegaud.h"
#include "mpegtab.h"

#include "mpegsub.h"
#include "mpegimdc.h" // #4

#include "mpegsubb.h"

#include "mpegdec.h"
#include "mpeg3dec.h"

// One call per bit field instead of ~40 bytes of inlined macro each: the side info and
// scalefactor parsers run once per frame / granule, I-cache footprint matters more here
#include <math.h>

#include "mpegl3a.h" // ApolloRadio: 68080 front end


static int MPEG3_main_data_slots( MPA_STREAM *mps )
/*--------------------------------------------------------------------------
   Return the main data slots of current MPEG III frame
*/
{
   INT32 slots;
   MPA_HEADER *h = &mps->header;


   slots = ( 144000 * mps->bitrate ) / mps->sfreq;

   if( h->ID == MPA_ID_1 ) { // MPEG1
      if( mps->stereo ) slots -= 36;
      else slots -= 21;
   } else { // MPEG2
      slots >>= 1;
      if( mps->stereo ) slots -= 21;
      else slots -= 13;
   }

   if( h->padding_bit ) slots++;
   if( h->protection_bit ) slots -= 2;
   return slots;

} /* MPEG3_main_data_slots */

// Side info and MPEG-1 scalefactors in MPEGL3A-080.s (bfextu at a bit position). The asm
// uses these struct offsets (mpegaud.h); a mismatch fails the build here.
#define OFS( t, f ) __builtin_offsetof( t, f )
typedef char mpeg3a_offsets_ok[ (OFS( MPA_SIDE_INFO, ch[ 0 ].scfsi ) == 4 && OFS( MPA_SIDE_INFO, ch[ 0 ].gr ) == 12 &&
   sizeof( ((MPA_SIDE_INFO *)0)->ch[ 0 ] ) == 80 && sizeof( MPA_GRANULE_INFO ) == 36 &&
   OFS( MPA_GRANULE_INFO, window_switching_flag ) == 8 && OFS( MPA_GRANULE_INFO, table_select ) == 14 &&
   OFS( MPA_GRANULE_INFO, subblock_gain ) == 20 && OFS( MPA_GRANULE_INFO, region0_count ) == 26 &&
   OFS( MPA_GRANULE_INFO, count1table_select ) == 34 && OFS( MPA_SCALE_FAC3, s ) == 46 &&
   sizeof( MPA_SCALE_FAC3 ) == 124 ) ? 1 : -1 ];
#undef OFS

static int MPEG3_decode_side_info( MPA_STREAM *mps )
{
   UINT8 sib[ 32 + 4 ]; // 17/32 bytes (MPEG-1 mono/stereo) or 9/17 (LSF), +4 for bfextu
   BOOL mpeg1 = (mps->header.ID == MPA_ID_1);
   BOOL mono = (mps->channels == 1);

   // byte aligned here (after the header and CRC)
   if( !BSTR_read_bytes( mps->bitstream, mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17), (char *)sib ) )
      return MPEGDEC_ERR_EOF;
   MPEG3A_side_info( sib, &mps->side_info, (mpeg1 ? 1 : 0) | (mps->stereo ? 2 : 0), mps->channels );
   return MPEGDEC_ERR_NONE;
}

MPA_TAB static const INT16 slen[ 2 ][ 16 ] = {
   {0, 0, 0, 0, 3, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4},
   {0, 1, 2, 3, 0, 1, 2, 3, 1, 2, 3, 1, 2, 3, 2, 3}
};

static int MPEG3_decode_scale1( MPA_STREAM *mps, INT16 gr, INT16 ch )
{
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];
   HUFFMAN *h = mps->huffman;
   UINT32 mode = 0, mask = 15;

   if( (gi->window_switching_flag) && (gi->block_type == 2) ) mode = gi->mixed_block_flag ? 2 : 1;
   else if( gr ) {
      const BOOL *scfsi = mps->side_info.ch[ ch ].scfsi;
      mask = (scfsi[ 0 ] == 0) | (scfsi[ 1 ] == 0) << 1 | (scfsi[ 2 ] == 0) << 2 | (scfsi[ 3 ] == 0) << 3;
   }
   h->pos = MPEG3A_scale1( h->buffer, &mps->scale_fac3[ ch ], h->pos, slen[ 0 ][ gi->scalefac_compress ],
                           slen[ 1 ][ gi->scalefac_compress ], mode, mask ) & ((HUFF_BUFFER_SIZE<<3)-1);
   return MPEGDEC_ERR_NONE;
}

MPA_TAB static const INT16 sfb_bt[ 6 ][ 3 ][ 4 ] = {
   { {6,  5,  5, 5}, {9,  9,  9,  9}, {6,  9,  9,  9} },
   { {6,  5,  7, 3}, {9,  9,  12, 6}, {6,  9,  12, 6} },
   { {11, 10, 0, 0}, {18, 18, 0,  0}, {15, 18, 0,  0} },
   { {7,  7,  7, 0}, {12, 12, 12, 0}, {6,  15, 12, 0} },
   { {6,  6,  6, 3}, {12, 9,  9,  6}, {6,  12, 9,  6} },
   { {8,  8,  5, 0}, {15, 12, 9,  0}, {6,  18, 9,  0} }
};

// MPEG-2/2.5 (LSF) only; MPEG-1 streams never run it: out of the hot .text (defs.h)
MPA_LSF __attribute__((noinline))
static int MPEG3_decode_scale2( MPA_STREAM *mps, INT16 gr, INT16 ch )
/*--------------------------------------------------------------------------
   Decode the scales of MPEG2-III stream
   Return 0 if Ok
*/
{
   INT16 i, j, k, sfb, win;
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];
   MPA_SCALE_FAC3 *sf = &mps->scale_fac3[ ch ];
   HUFFMAN *h = mps->huffman;
   INT16 block_type_number, block_number;
   INT16 slen[ 4 ];
   INT16 sfb_nb, len;
   INT16 scalefac[ 36 ]; /* #11 suppressed static */
   INT16 is_max[ 36 ]; /* #11 suppressed static */
//memset( sf, 0, sizeof( MPA_SCALE_FAC3 ) );
   block_type_number = 0;
   if( gi->block_type == 2 ) block_type_number = (gi->mixed_block_flag)?2:1;

   if( ( (mps->header.mode_extension == 1) || (mps->header.mode_extension == 3) ) &&
       ( ch == 1 ) ) {
      INT16 int_scalefac_comp = gi->scalefac_compress >> 1;

      if( int_scalefac_comp < 180 ) {
         slen[ 0 ] = int_scalefac_comp  / 36 ;
         slen[ 1 ] = (INT16)(int_scalefac_comp % 36) / 6;
         slen[ 2 ] = (INT16)(int_scalefac_comp % 36) % 6;
         slen[ 3 ] = 0;
         gi->preflag = 0;
         block_number = 3;
      }
      else if( int_scalefac_comp < 244 ) {
         slen[ 0 ] = ((INT16)(int_scalefac_comp - 180) % 64) >> 4;
         slen[ 1 ] = ((INT16)(int_scalefac_comp - 180) % 16) >> 2;
         slen[ 2 ] =  (INT16)(int_scalefac_comp - 180) % 4;
         slen[ 3 ] = 0;
         gi->preflag = 0;
         block_number = 4;
      }
      else {
         slen[ 0 ] = (INT16)(int_scalefac_comp - 244) / 3;
         slen[ 1 ] = (INT16)(int_scalefac_comp - 244) % 3;
         slen[ 2 ] = 0 ;
         slen[ 3 ] = 0;
         gi->preflag = 0;
         block_number = 5;
      }
   }
   else {
      INT16 scalefac_comp = gi->scalefac_compress;

      if( scalefac_comp < 400 ) {
         slen[ 0 ] = (INT16)(scalefac_comp >> 4) / 5;
         slen[ 1 ] = (INT16)(scalefac_comp >> 4) % 5;
         slen[ 2 ] = (INT16)(scalefac_comp % 16) >> 2;
         slen[ 3 ] = (INT16)(scalefac_comp % 4);
         gi->preflag = 0;
         block_number = 0;
      }
      else if( scalefac_comp  < 500 ) {
         slen[ 0 ] = ((INT16)(scalefac_comp - 400) >> 2) / 5;
         slen[ 1 ] = ((INT16)(scalefac_comp - 400) >> 2) % 5;
         slen[ 2 ] =  (INT16)(scalefac_comp - 400) % 4;
         slen[ 3 ] = 0;
         gi->preflag = 0;
         block_number = 1;
      }
      else {
         slen[ 0 ] = (INT16)(scalefac_comp - 500) / 3;
         slen[ 1 ] = (INT16)(scalefac_comp - 500) % 3;
         slen[ 2 ] = 0;
         slen[ 3 ] = 0;
         gi->preflag = 1;
         block_number = 2;
      }
   }

   k = 0;
   for( i=0; i<4; i++ ) {
      sfb_nb = sfb_bt[ block_number ][ block_type_number ][ i ];
      len = slen[ i ];
      if( len ) {
         for( j=0; j<sfb_nb; j++ ) {
            scalefac[ k ] = HUFF_read_bits( h, len );
            is_max[ k++ ] = (1<<len) - 1;
         }
      }
      else {
         for( j=0; j<sfb_nb; j++ ) {
            scalefac[ k ] = 0;
            is_max[ k++ ] = 0;
         }
      }
   }
   while( k < 36 ) scalefac[ k++ ] = 0;

   k = 0;

   if( (gi->window_switching_flag) && (gi->block_type == 2) ) {
      if( gi->mixed_block_flag ) { // Mixed block
// *** WARNING
// *** WARNING  sfb<8 seems to be inexact, sfb<6 seems to be ok (? NO, conform to ISO/IEC)
// *** WARNING
         for( sfb=0; sfb<6; sfb++ ) {
            sf->l[ sfb ] = scalefac[ k ];
            mps->is_max_l[ sfb ] = is_max[ k++ ];
         }
         for( sfb=3; sfb<12; sfb++ ) {
            for( win=0; win<3; win++ ) {
               sf->s[ win ][ sfb ] = scalefac[ k ];
               mps->is_max_s[ win ][ sfb ] = is_max[ k++ ];
            }
         }
         sf->s[ 0 ][ 12 ] = sf->s[ 1 ][ 12 ] = sf->s[ 2 ][ 12 ] = 0;
      }
      else { // Short blocks
         for( sfb=0; sfb<12; sfb++ ) {
            for( win=0; win<3; win++ ) {
               sf->s[ win ][ sfb ] = scalefac[ k ];
               mps->is_max_s[ win ][ sfb ] = is_max[ k++ ];
            }
         }
         sf->s[ 0 ][ 12 ] = sf->s[ 1 ][ 12 ] = sf->s[ 2 ][ 12 ] = 0;
      }
   }
   else { // Long blocks 0, 1 or 3
      for( sfb=0; sfb<21; sfb++ ) {
         sf->l[ sfb ] = scalefac[ k ];
         mps->is_max_l[ sfb ] = is_max[ k++ ];
      }
      sf->l[ 21 ] = sf->l[ 22 ] = 0;
   }
   return MPEGDEC_ERR_NONE;

} /* MPEG3_decode_scale2 */

// Note: où sont utilisées  sf->s[ w ][ 12 ]...
// et  sf->l[ 21 ] = sf->l[ 22 ] ?

// ApolloRadio: row 2 is MPEG 2.5 (not ISO; the tables mpg123 and ffmpeg use): 11025 and
// 12000 Hz have the 22050 long / 16000 short bands, 8000 Hz has its own. MPEGA used the
// MPEG 2 rows (22050/24000/16000) for MPEG 2.5, wrong on short blocks.
#define SFB_ROW( mps ) ( (mps)->header.half_freq ? 2 : (mps)->header.ID )

MPA_TAB static const INT16 sfBandIndex_l[ 3 ][ 3 ][ 23 ] = {
  { {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
    {0,6,12,18,24,30,36,44,54,66,80,96,114,136,162,194,232,278,330,394,464,540,576},
    {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576} },
  { {0,4,8,12,16,20,24,30,36,44,52,62,74,90,110,134,162,196,238,288,342,418,576},
    {0,4,8,12,16,20,24,30,36,42,50,60,72,88,106,128,156,190,230,276,330,384,576},
    {0,4,8,12,16,20,24,30,36,44,54,66,82,102,126,156,194,240,296,364,448,550,576} },
  { {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
    {0,6,12,18,24,30,36,44,54,66,80,96,116,140,168,200,238,284,336,396,464,522,576},
    {0,12,24,36,48,60,72,88,108,132,160,192,232,280,336,400,476,566,568,570,572,574,576} }
};

MPA_TAB static const INT16 sfBandIndex_s[ 3 ][ 3 ][ 14 ] = {
  { {0,4,8,12,18,24,32,42,56,74,100,132,174,192},
    {0,4,8,12,18,26,36,48,62,80,104,136,180,192},
    {0,4,8,12,18,26,36,48,62,80,104,134,174,192} },
  { {0,4,8,12,16,22,30,40,52,66,84,106,136,192},
    {0,4,8,12,16,22,28,38,50,64,80,100,126,192},
    {0,4,8,12,16,22,30,42,58,78,104,138,180,192} },
  { {0,4,8,12,18,26,36,48,62,80,104,134,174,192},
    {0,4,8,12,18,26,36,48,62,80,104,134,174,192},
    {0,8,16,24,36,52,72,96,124,160,162,164,166,192} }
};


static int MPEG3_huffman_decode( MPA_STREAM *mps, INT16 *is,
                                 INT16 gr, INT16 ch, int part2_start )
/*--------------------------------------------------------------------------
   Decode the huffman data of MPEG III stream
   Return 0 if Ok
*/
{
   INT16 i;
   INT16 region1Start;
   INT16 region2Start;
   INT16 region_stop;
   INT16 *isp;
   INT16 htable;
   INT16 huff_count;
   INT16 max_val;
   int pos, count;
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];
   HUFFMAN *h = mps->huffman;

   if( (gi->window_switching_flag) && (gi->block_type == 2) ) {
      region1Start = 36;  // sfb[9/3]*3=36
      region2Start = 576; // No Region2 for short block case
   }
   else {
      const INT16 *band = sfBandIndex_l[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];

      region1Start = band[ gi->region0_count + 1 ];
      region2Start = band[ gi->region0_count + gi->region1_count + 2 ];
   }

   /* Read bigvalues area. */
   i = 0;
   isp = is;
   region_stop = (gi->big_values) << 1;

   max_val = MPA_SBLIMIT * MPA_SSLIMIT;
   if( max_val > 574 ) max_val = 574;
   if( region_stop > max_val ) region_stop = max_val;

   if( region1Start > region_stop ) region1Start = region_stop;
   if( region2Start > region_stop ) region2Start = region_stop;


   if( region_stop > 0 ) {
      huff_count = region1Start-i;
      if( huff_count > 0 ) {
         HUFF_decode_pair( h, gi->table_select[ 0 ], (INT16)(huff_count>>1), isp );
         isp += huff_count;
         i += huff_count;
      }
      huff_count = region2Start-i;
      if( huff_count > 0 ) {
         HUFF_decode_pair( h, gi->table_select[ 1 ], (INT16)(huff_count>>1), isp );
         isp += huff_count;
         i += huff_count;
      }
      huff_count = region_stop-i;
      if( huff_count > 0 ) {
         HUFF_decode_pair( h, gi->table_select[ 2 ], (INT16)(huff_count>>1), isp );
         isp += huff_count;
         i += huff_count;
      }
   }
   /* Read count1 area. */
   htable = gi->count1table_select;
   pos = HUFF_pos( h );
   count = HUFF_diff( part2_start, pos ); // bits already used
   region_stop = gi->part2_3_length - count; // max bits to use
   HUFF_decode_quad( h, htable, region_stop, i, max_val, isp );

   return MPEGDEC_ERR_NONE;

} /* MPEG3_huffman_decode */


// MPEG-2/2.5 short blocks: the null bands of each window (MPA_LSF: cold by default)
MPA_LSF __attribute__((noinline))
static void MPEG3_nul_pos_lsf( MPA_STREAM *mps, INT16 *is, MPA_GRANULE_INFO *gi, INT16 ch,
                               const INT16 *band_l, const INT16 *band_s, INT16 nul_begin )
{
   INT16 sfb;

         INT16 w;
         INT16 sfb_top = mps->sfb_nul_s[ 0 ][ ch ];
         INT16 sfb_min = (gi->mixed_block_flag) ? 3 : 0;

         mps->sfb_nul_s_top[ ch ] = 0;
         for( w=0; w<3; w++ ) {
            register INT16 index;
            register INT16 cnt;
            register INT16 *isp;

            sfb = sfb_top;
            if( sfb <= sfb_min ) index = 0; else // ApolloRadio: no band_s[-1] read
            index = (band_s[ sfb-1 ]*3) + ((INT16)(band_s[ sfb ]-band_s[ sfb-1 ])*(INT16)(w+1)) -1;
            if( nul_begin < index ) index = nul_begin;
            while( sfb > sfb_min ) {
               isp = &is[ index ];
               cnt = 1 + index - ((band_s[ sfb-1 ]*3) + ((INT16)(band_s[ sfb ]-band_s[ sfb-1 ])*w) );
               while( cnt-- ) if( *isp-- ) break;
               if( cnt >= 0 ) break;
               sfb--;
               index = (band_s[ sfb-1 ]*3) + ((INT16)(band_s[ sfb ]-band_s[ sfb-1 ])*(INT16)(w+1)) -1;
            }
            mps->sfb_nul_s[ w ][ ch ] = sfb;
            if( sfb > mps->sfb_nul_s_top[ ch ] ) mps->sfb_nul_s_top[ ch ] = sfb;
            if( (sfb == sfb_min) && (sfb_min > 0) ) { // Find into long blocks now
               sfb = 6;
               index = band_l[ sfb ]-1;
               if( nul_begin < index ) index = nul_begin;
               while( sfb > 0 ) {
                  isp = &is[ index ];
                  cnt = 1 + index - band_l[ sfb-1 ];
                  while( cnt-- ) if( *isp-- ) break;
                  if( cnt >= 0 ) break;
                  sfb--;
                  index = band_l[ sfb ]-1;
               }
               mps->sfb_nul_l[ ch ] = sfb;
            }
         }

      }

// #10 Begin
static INT16 MPEG3_get_nul_pos( MPA_STREAM *mps, INT16 *is, INT16 gr, INT16 ch )
/*--------------------------------------------------------------------------
   Get nul pos of the current samples of MPEG III stream
   Return 0 if Ok
*/
{
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];
   const INT16 *band_l = sfBandIndex_l[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
   const INT16 *band_s = sfBandIndex_s[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
   INT16 nul_begin = mps->huffman->nul_begin; // = big_value*2 + count1*4 (normaly)
   INT16 sfb;

   if( (gi->window_switching_flag) && (gi->block_type == 2) ) { // Short blocks
      INT16 nul_s;

      nul_s = (INT16)(nul_begin + 2) / 3;
      if( gi->mixed_block_flag ) { // First 2 subbands are long blocks
         if( nul_begin > 36 ) { // can be in short blocks
            sfb = 12;
            while( (sfb >= 3) && (band_s[ sfb ] >= nul_s) ) sfb--; // ApolloRadio: test index first
            mps->sfb_nul_s_top[ ch ] = mps->sfb_nul_s[ 0 ][ ch ] =
            mps->sfb_nul_s[ 1 ][ ch ] = mps->sfb_nul_s[ 2 ][ ch ] = sfb+1;
            mps->sfb_nul_l[ ch ] = 8;
         }
         else {
            sfb = 7;
            while( (sfb >= 0) && (band_l[ sfb ] >= nul_begin) ) sfb--; // ApolloRadio: no band_l[-1] read
            mps->sfb_nul_l[ ch ] = sfb+1;
            mps->sfb_nul_s_top[ ch ] = mps->sfb_nul_s[ 0 ][ ch ] =
            mps->sfb_nul_s[ 1 ][ ch ] = mps->sfb_nul_s[ 2 ][ ch ] = 3;
         }
      }
      else {
         sfb = 12;
         while( (sfb >= 0) && (band_s[ sfb ] >= nul_s) ) sfb--; // ApolloRadio: no band_s[-1] read
         mps->sfb_nul_s_top[ ch ] = mps->sfb_nul_s[ 0 ][ ch ] =
         mps->sfb_nul_s[ 1 ][ ch ] = mps->sfb_nul_s[ 2 ][ ch ] = sfb+1;
         mps->sfb_nul_l[ ch ] = 0;
      }
      if( mps->header.ID == MPA_ID_2 ) // Each null band should be evaluated for each window
         MPEG3_nul_pos_lsf( mps, is, gi, ch, band_l, band_s, nul_begin );
   }
   else { // Long Blocks
      sfb = 21;
      while( (sfb >= 0) && (band_l[ sfb ] >= nul_begin) ) sfb--; // ApolloRadio: no band_l[-1] read
      mps->sfb_nul_l[ ch ] = sfb+1;
      mps->sfb_nul_s[ 0 ][ ch ] = mps->sfb_nul_s[ 1 ][ ch ] = mps->sfb_nul_s[ 2 ][ ch ]  = 0;
      mps->sfb_nul_s_top[ ch ] = 0;
   }
   // ApolloRadio: number of subbands the IMDCT must run. Short blocks: nul_begin is a
   // bitstream-order position; after reordering the data of a band can reach the band's
   // end (3*band_s[ sfb+1 ]). Joint stereo: both channels need the larger of the two
   // (MPEGA copied channel 0's value, which cut channel 1 off when channel 0 was quiet).
   {
      INT16 lines = nul_begin;
      INT16 m;
      if( (gi->window_switching_flag) && (gi->block_type == 2) ) {
         sfb = 0;
         while( (sfb < 13) && (band_s[ sfb ]*3 < nul_begin) ) sfb++;
         lines = band_s[ sfb ]*3;
      }
      m = 1 + (INT16)(lines + (MPA_SSLIMIT-1)) / MPA_SSLIMIT;
      if( m > MPA_SBLIMIT ) m = MPA_SBLIMIT;
      if( m > MPA_SBLIMIT ) m = MPA_SBLIMIT;
      mps->imdct_max[ ch ] = m;
      if( (mps->header.mode == MPA_MODE_JOINT_STEREO) && (ch > 0) ) {
         if( mps->imdct_max[ 0 ] < m ) mps->imdct_max[ 0 ] = m;
         else mps->imdct_max[ 1 ] = mps->imdct_max[ 0 ];
      }
   }

   return MPEGDEC_ERR_NONE;

} /* MPEG3_get_nul_pos */
// #10 End


static INT32 *pow_4_3_pre = NULL; // ApolloRadio: pow_4_3 >> (exponent - 1) (MPEGL3A-080.s)

MPA_TAB static const INT16 pretab[ 22 ] = {0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2,0};

#define POW_TYPE INT32
#define POW_2_BITS 13
#define POW_4_3_BITS MPEGTAB_POW_BITS // 18 usually

// The one-off table set-up of MPEG3_dequantize_samples, out of the hot .text
MPA_COLD __attribute__((noinline)) static int MPEG3_dequant_init( POW_TYPE **pow_4_3_p, const POW_TYPE *pow_2 )
{
   POW_TYPE *pow_4_3, *pow4, xrk;
   int i, k;
   pow_4_3 = (POW_TYPE *)malloc( 8192 * 4 * sizeof(POW_TYPE) );
   if( !pow_4_3 ) return MPEGDEC_ERR_MEM;
   for( k=0; k<4; k++ ) {
      pow4 = &pow_4_3[ k*8192 ];
      xrk = pow_2[ k ];
      for( i=0; i<8192; i++ ) pow4[ i ] = xrk * (MPT_pow_4_3[ i ]>>8);
   }
   pow_4_3_pre = (POW_TYPE *)malloc( 8192 * 4 * sizeof(POW_TYPE) );
   if( !pow_4_3_pre ) { free( pow_4_3 ); return MPEGDEC_ERR_MEM; } // no leak on the retry
   for( i=0; i<8192 * 4; i++ ) { // one bit more than the result: MPEG3A_dequant rounds (unsigned)
      UINT32 p = (UINT32)pow_4_3[ i ];
      int e = MPT_pow_4_3[ i & (8192-1) ] & 0xFF;
      pow_4_3_pre[ i ] = (POW_TYPE)( e ? p >> (e - 1) : p << 1 );
   }
   *pow_4_3_p = pow_4_3;
   return MPEGDEC_ERR_NONE;
}

static INT16 MPEG3_dequantize_samples( MPA_STREAM *mps, INT16 *is,
                                       MPEGAUD_FRACT_TYPE *xr,
                                       INT16 gr, INT16 ch )
/*--------------------------------------------------------------------------
   Dequantize the current samples of MPEG III stream
   Return 0 if Ok
*/
{
   static BOOL init = FALSE;
   static POW_TYPE pow_2[ 4 ] = { 8192, 4870, 5792, 6888 }; // Init for POW_2_BITS = 13 (rounded to lowest)
   INT16 sh, xrk_sh;
   POW_TYPE *pow4; // #7

   static POW_TYPE *pow_4_3 = NULL;
   #define POW_4_3_MAX 8192


   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];
   MPA_SCALE_FAC3 *scf = &mps->scale_fac3[ ch ];
   const INT16 *band_l = sfBandIndex_l[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
   const INT16 *band_s = sfBandIndex_s[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
   INT16 sfb;
   INT16 k, window;
   INT16 gk;
   register MPEGAUD_FRACT_TYPE *xrp;
   register INT16 *isp;

// #7 Begin
#define DEQ( sa ) if( sa >= 0 ) {\
                     sh = xrk_sh + (MPT_pow_4_3[ sa ] & 0xFF);\
                     if( sh < 32 ) *xrp = pow4[ sa ]>>sh;\
                     else *xrp = 0;\
                  }\
                  else {\
                     sh = xrk_sh + (MPT_pow_4_3[ -(sa) ] & 0xFF);\
                     if( sh < 32 ) *xrp = -(pow4[ -(sa) ]>>sh);\
                     else *xrp = 0;\
                  }

   if( !init ) {
      if( MPEG3_dequant_init( &pow_4_3, pow_2 ) ) return MPEGDEC_ERR_MEM;

      init = TRUE;
   }

   isp = is;
   xrp = xr;
   gk = gi->global_gain + 178;

   // ApolloRadio: the same bands as the C loops below, run by MPEGL3A-080.s.
   // xrk_sh is clamped to 32: any shift of 32 or more gives 0 there too.
   {
      MPEG3A_DQBAND bands[ 40 ]; // 22 long, or 8 long + 3 x 13 short (<= 39)
      MPEG3A_DQBAND *b = bands;
      INT16 top;
#if POW_2_BITS != 13 || MPEGAUD_FRACT_BITS != 14 || POW_4_3_MAX != 8192
#error MPEG3A_dequant assumes these values
#endif
#define DQ_BAND( n, kk ) { b->count = (n); b->k = (kk); b++; } // tables + shift: in the asm

      if( (gi->window_switching_flag) && (gi->block_type == 2) ) { // Short blocks
         sfb = 0;
         if( gi->mixed_block_flag ) {
            while( band_l[ sfb+1 ] < 36 ) {
               k = scf->l[ sfb ];
               if( gi->preflag ) k += pretab[ sfb ];
               if( gi->scalefac_scale ) k <<= 1;
               DQ_BAND( band_l[ sfb+1 ] - band_l[ sfb ], k );
               sfb++;
            }
            sfb = 3;
         }
         while( sfb<mps->sfb_nul_s_top[ ch ] ) {
            for( window=0; window<3; window++ ) {
               k = scf->s[ window ][ sfb ];
               if( gi->scalefac_scale ) k <<= 1;
               k += (gi->subblock_gain[ window ] << 2);
               DQ_BAND( band_s[ sfb+1 ] - band_s[ sfb ], k );
            }
            sfb++;
         }
         top = band_s[ sfb ]*3;
      }
      else { // Long blocks
         for( sfb=0; sfb<mps->sfb_nul_l[ ch ]; sfb++ ) {
            k = scf->l[ sfb ];
            if( gi->preflag ) k += pretab[ sfb ];
            if( gi->scalefac_scale ) k <<= 1;
            DQ_BAND( band_l[ sfb+1 ] - band_l[ sfb ], k );
         }
         top = band_l[ sfb ];
      }
#undef DQ_BAND
      MPEG3A_dequant( isp, xrp, bands, b - bands, MPT_pow_4_3,
                      (top < MPA_GRANULE_SIZE) ? MPA_GRANULE_SIZE - top : 0, // + zero fill
                      gk, pow_4_3, pow_4_3_pre );
      return MPEGDEC_ERR_NONE;
   }

   if( (gi->window_switching_flag) && (gi->block_type == 2) ) { // Short blocks
      sfb = 0;
      if( gi->mixed_block_flag ) { // First 2 subbands are long blocks
         while( band_l[ sfb+1 ] < 36 ) {
            register INT16 i = band_l[ sfb+1 ] - band_l[ sfb ];
            k = scf->l[ sfb ];
            if( gi->preflag ) k += pretab[ sfb ];
            if( gi->scalefac_scale ) k <<= 1;
            // #7 Begin
//            xrk = pow_2[ (gk - (k<<1)) & 3 ];
            pow4 = &pow_4_3[ ((gk - (k<<1)) & 3) * POW_4_3_MAX ];
            xrk_sh = POW_2_BITS-MPEGAUD_FRACT_BITS - ((gk - (k<<1)-388+3)>>2);
            // #7 End
            while( i-- ) {
               if( *isp ) {
                  DEQ( *isp );
                  xrp++;
               }
               else *xrp++ = (MPEGAUD_FRACT_TYPE)0;
               isp++;
            }
            sfb++;
         }
         sfb = 3; // Start of short blocks now
      }
      // Short part
//      while( sfb<13 ) {
      while( sfb<mps->sfb_nul_s_top[ ch ] ) {
         for( window=0; window<3; window++ ) {
            register INT16 i = band_s[ sfb+1 ] - band_s[ sfb ];
            k = scf->s[ window ][ sfb ];
            if( gi->scalefac_scale ) k <<= 1;
            k += (gi->subblock_gain[ window ] << 2);
            // #7 Begin
//            xrk = pow_2[ (gk - (k<<1)) & 3 ];
            pow4 = &pow_4_3[ ((gk - (k<<1)) & 3) * POW_4_3_MAX ];
            xrk_sh = POW_2_BITS-MPEGAUD_FRACT_BITS - ((gk - (k<<1)-388+3)>>2);
            // #7 End
            while( i-- ) {
               if( *isp ) {
                  DEQ( *isp );
                  xrp++;
               }
               else *xrp++ = (MPEGAUD_FRACT_TYPE)0;
               isp++;
            }
         }
         sfb++;
      }

      {
         register INT16 i = MPA_GRANULE_SIZE - (band_s[ sfb ]*3);
         if( i > 0 ) {
            while( i-- ) *xrp++ = (MPEGAUD_FRACT_TYPE)0;
         }
      }
   }
   else { // Long blocks
//      for( sfb=0; sfb<22; sfb++ ) {
      for( sfb=0; sfb<mps->sfb_nul_l[ ch ]; sfb++ ) {
         register INT16 i = band_l[ sfb+1 ] - band_l[ sfb ];
         k = scf->l[ sfb ];
         if( gi->preflag ) k += pretab[ sfb ];
         if( gi->scalefac_scale ) k <<= 1;
         // #7 Begin
//         xrk = pow_2[ (gk - (k<<1)) & 3 ];
         pow4 = &pow_4_3[ ((gk - (k<<1)) & 3) * POW_4_3_MAX ];
         xrk_sh = POW_2_BITS-MPEGAUD_FRACT_BITS - ((gk - (k<<1)-388+3)>>2);
         // #7 End
         while( i-- ) {
            if( *isp ) {
               DEQ( *isp );
               xrp++;
            }
            else *xrp++ = (MPEGAUD_FRACT_TYPE)0;
            isp++;
         }
      }

      {
         register INT16 i = MPA_GRANULE_SIZE - band_l[ sfb ];
         if( i > 0 ) {
            while( i-- ) *xrp++ = (MPEGAUD_FRACT_TYPE)0;
         }
      }
   }

   return MPEGDEC_ERR_NONE;

} /* MPEG3_dequantize_samples */


#define MAX_POS1 7
#define MAX_POS2 32

// #9 INT32 -> INT16 for ST_TYPE
#define ST_TYPE INT16
#define ST_BITS 14
#define ST_MULT( a, b ) (((INT32)(ST_TYPE)(a) * (ST_TYPE)(b) + (1<<(ST_BITS-1)))>>ST_BITS) // rounded (as MPEG3A_ms)
// Precalc tables for ST_BITS = 14
MPA_TAB static const ST_TYPE tan_pos0[ MAX_POS1 ] = {
   0x0000, 0x0D86, 0x176C, 0x2000, 0x2893, 0x3279, 0x4000
};
MPA_TAB static const ST_TYPE tan_pos1[ MAX_POS1 ] = {
   0x4000, 0x3279, 0x2893, 0x2000, 0x176C, 0x0D86, 0x0000
};
MPA_TAB static const ST_TYPE pow_io0[ 2 ][ MAX_POS2 ] = {
   0x4000, 0x35D1, 0x4000, 0x2D41, 0x4000, 0x260D, 0x4000, 0x2000,
   0x4000, 0x1AE8, 0x4000, 0x16A0, 0x4000, 0x1306, 0x4000, 0x1000,
   0x4000, 0x0D74, 0x4000, 0x0B50, 0x4000, 0x0983, 0x4000, 0x0800,
   0x4000, 0x06BA, 0x4000, 0x05A8, 0x4000, 0x04C1, 0x4000, 0x0400,
   0x4000, 0x2D41, 0x4000, 0x2000, 0x4000, 0x16A0, 0x4000, 0x1000,
   0x4000, 0x0B50, 0x4000, 0x0800, 0x4000, 0x05A8, 0x4000, 0x0400,
   0x4000, 0x02D4, 0x4000, 0x0200, 0x4000, 0x016A, 0x4000, 0x0100,
   0x4000, 0x00B5, 0x4000, 0x0080, 0x4000, 0x005A, 0x4000, 0x0040
};
MPA_TAB static const ST_TYPE pow_io1[ 2 ][ MAX_POS2 ] = {
   0x4000, 0x4000, 0x35D1, 0x4000, 0x2D41, 0x4000, 0x260D, 0x4000,
   0x2000, 0x4000, 0x1AE8, 0x4000, 0x16A0, 0x4000, 0x1306, 0x4000,
   0x1000, 0x4000, 0x0D74, 0x4000, 0x0B50, 0x4000, 0x0983, 0x4000,
   0x0800, 0x4000, 0x06BA, 0x4000, 0x05A8, 0x4000, 0x04C1, 0x4000,
   0x4000, 0x4000, 0x2D41, 0x4000, 0x2000, 0x4000, 0x16A0, 0x4000,
   0x1000, 0x4000, 0x0B50, 0x4000, 0x0800, 0x4000, 0x05A8, 0x4000,
   0x0400, 0x4000, 0x02D4, 0x4000, 0x0200, 0x4000, 0x016A, 0x4000,
   0x0100, 0x4000, 0x00B5, 0x4000, 0x0080, 0x4000, 0x005A, 0x4000
};

// The full stereo processing is only needed for intensity stereo (rare): cold, not
// inlined. MPEG3_stereo below (hot) does the MS case itself and calls this for IS.
#define MPEG3_stereo MPEG3_stereo_is
MPA_COLD __attribute__((noinline))
static int MPEG3_stereo( MPA_STREAM *mps, MPEGAUD_FRACT_TYPE *xr, INT16 gr )
/*--------------------------------------------------------------------------
   Decode the stereo data of a granule
   Return 0 if Ok
*/
{
   const INT16 *band_l = sfBandIndex_l[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
   const INT16 *band_s = sfBandIndex_s[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
   MPA_SCALE_FAC3 *sf = &mps->scale_fac3[ 1 ];
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ 0 ].gr[ gr ];

   BOOL ms_stereo = (mps->header.mode == MPA_MODE_JOINT_STEREO) &&
                    (mps->header.mode_extension & 0x2);
   BOOL i_stereo = (mps->header.mode == MPA_MODE_JOINT_STEREO) &&
                   (mps->header.mode_extension & 0x1);

   INT16 sfb;
   INT16 i, j, sb, sbmax; // #9: sbmax

   BOOL lsf = (mps->header.ID == MPA_ID_2);

   #define MAX_POS1 7
   #define MAX_POS2 32

   const ST_TYPE *pow_iok0;
   const ST_TYPE *pow_iok1;
   register MPEGAUD_FRACT_TYPE *xrp0, *xrp1, temp;
   register ST_TYPE sq2 = 0.7071067812 * (1<<ST_BITS);

   if( lsf ) {
      if( gi->scalefac_compress & 1 ) {
         pow_iok0 = pow_io0[ 1 ]; pow_iok1 = pow_io1[ 1 ];
      }
      else {
         pow_iok0 = pow_io0[ 0 ]; pow_iok1 = pow_io1[ 0 ];
      }
   }
   else {
      pow_iok0 = tan_pos0; pow_iok1 = tan_pos1;
   }

   if( (mps->stereo) && i_stereo ) {
      ST_TYPE k0, k1;
      INT16 sfb_top;
      INT16 max_sfb = 0;
      INT16 ispos;
      INT16 is_illegal;

      if( gi->window_switching_flag && (gi->block_type == 2) ) {
         // #9 Begin
         sbmax = mps->sfb_nul_s_top[ 0 ];
         if( sbmax < mps->sfb_nul_s_top[ 1 ] ) sbmax = mps->sfb_nul_s_top[ 1 ];
         sbmax++;
         if( sbmax > 13 ) sbmax = 13;
         // #9 End

         for( j=0; j<3; j++ ) {
            sfb_top = mps->sfb_nul_s[ j ][ 1 ];
            if( (gi->mixed_block_flag) && (sfb_top < 3) ) sfb_top = 3; // Normaly not !!!
            if( sfb_top > max_sfb ) max_sfb = sfb_top;

            is_illegal = (lsf)?mps->is_max_s[ j ][ 0 ]:7;
            // Implicit: ispos == is_illegal here (not nul bands)
            ispos = is_illegal;
            for( sfb=0; sfb<sfb_top; sfb++ ) {
               sb = band_s[ sfb+1 ] - band_s[ sfb ];

               i = 3 * band_s[ sfb ] + j * sb;
               xrp0 = &xr[ i ]; xrp1 = &xr[ MPA_GRANULE_SIZE + i ];

               if( ms_stereo ) while( sb-- ) {
                  temp = ST_MULT( (*xrp0 + *xrp1), sq2 );
                  *xrp1 = ST_MULT( (*xrp0 - *xrp1), sq2 );
                  *xrp0++ = temp; xrp1++;
               }
            }
            while( sfb < sbmax ) { // #9: sbmax instead of 13
               sb = band_s[ sfb+1 ] - band_s[ sfb ];

               i = 3 * band_s[ sfb ] + j * sb;
               xrp0 = &xr[ i ]; xrp1 = &xr[ MPA_GRANULE_SIZE + i ];

               if( sfb < 12 ) {
                  ispos = sf->s[ j ][ sfb ]; // keep previous ispos for last sfb
                  is_illegal = (lsf)?mps->is_max_s[ j ][ sfb ]:7;
               }
               if( ispos == is_illegal ) {
                  if( ms_stereo ) while( sb-- ) {
                     temp = ST_MULT( (*xrp0 + *xrp1), sq2 );
                     *xrp1 = ST_MULT( (*xrp0 - *xrp1), sq2 );
                     *xrp0++ = temp; xrp1++;
                  }
               }
               else { // ispos != is_illegal
                  k0 = pow_iok0[ ispos ];
                  k1 = pow_iok1[ ispos ];
                  while( sb-- ) {
                     temp = ST_MULT( *xrp0, k0 );
                     *xrp1 = ST_MULT( *xrp0, k1 );
                     *xrp0++ = temp; xrp1++;
                  }
               }
               sfb++;
            }
         }
         if( gi->mixed_block_flag ) {
            INT16 sfb_max = (lsf)?6:8;
            xrp0 = xr; xrp1 = &xr[ MPA_GRANULE_SIZE ];

            if( max_sfb <= 3 ) { // Top of nul bands in long blocks
               sfb = mps->sfb_nul_l[ 1 ]; // Begin of nul bands
            }
            else {
               sfb = sfb_max; // Begin of nul band not in long blocks
            }
            sb = band_l[ sfb ];
//            is_illegal = (lsf)?mps->is_max_l[ 0 ]:7; // removed ...
            // Implicit: ispos == is_illegal here (not nul bands)
//            ispos = is_illegal; // removed becoz assigned just after for( ; ...)
            if( ms_stereo ) while( sb--) {
               temp = ST_MULT( (*xrp0 + *xrp1), sq2 );
               *xrp1 = ST_MULT( (*xrp0 - *xrp1), sq2 );
               *xrp0++ = temp; xrp1++;
            }
            else {
               xrp0 += sb;
               xrp1 += sb;
            }
            for( ; sfb<sfb_max; sfb++ ) {
               sb = band_l[ sfb+1 ] - band_l[ sfb ];
               ispos = sf->l[ sfb ];
               is_illegal = (lsf)?mps->is_max_l[ sfb ]:7;
               if( ispos == is_illegal ) {
                  if( ms_stereo ) while( sb-- ) {
                     temp = ST_MULT( (*xrp0 + *xrp1), sq2 );
                     *xrp1 = ST_MULT( (*xrp0 - *xrp1), sq2 );
                     *xrp0++ = temp; xrp1++;
                  }
                  else {
                     xrp0 += sb;
                     xrp1 += sb;
                  }
               }
               else { // ispos != is_illegal
                  k0 = pow_iok0[ ispos ];
                  k1 = pow_iok1[ ispos ];
                  while( sb-- ) {
                     temp = ST_MULT( *xrp0, k0 );
                     *xrp1 = ST_MULT( *xrp0, k1 );
                     *xrp0++ = temp; xrp1++;
                  }
               }
            }
         }
      }
      else { // Long blocks, intensity stereo

         // #9 Begin
         sbmax = mps->sfb_nul_l[ 0 ];
         if( sbmax < mps->sfb_nul_l[ 1 ] ) sbmax = mps->sfb_nul_l[ 1 ];
         sbmax++;
         if( sbmax > 22 ) sbmax = 22;
         // #9 End

         xrp0 = xr; xrp1 = &xr[ MPA_GRANULE_SIZE ];

         sfb = mps->sfb_nul_l[ 1 ]; // Begin of nul bands
         sb = band_l[ sfb ];
         is_illegal = (lsf)?mps->is_max_l[ 0 ]:7;
         // Implicit: ispos == is_illegal here (not nul bands)
         ispos = is_illegal;
         if( ms_stereo ) while( sb--) {
            temp = ST_MULT( (*xrp0 + *xrp1), sq2 );
            *xrp1 = ST_MULT( (*xrp0 - *xrp1), sq2 );
            *xrp0++ = temp; xrp1++;
         }
         else {
            xrp0 += sb;
            xrp1 += sb;
         }
         for( ; sfb<sbmax; sfb++ ) { // #9: sbmax instead of 22
            sb = band_l[ sfb+1 ] - band_l[ sfb ];
            if( sfb < 21 ) {
               ispos = sf->l[ sfb ]; // keep previous ispos for last sfb
               is_illegal = (lsf)?mps->is_max_l[ sfb ]:7;
            }
            if( ispos == is_illegal ) {
               if( ms_stereo ) while( sb-- ) {
                  temp = ST_MULT( (*xrp0 + *xrp1), sq2 );
                  *xrp1 = ST_MULT( (*xrp0 - *xrp1), sq2 );
                  *xrp0++ = temp; xrp1++;
               }
               else {
                  xrp0 += sb;
                  xrp1 += sb;
               }
            }
            else { // ispos != is_illegal
               k0 = pow_iok0[ ispos ];
               k1 = pow_iok1[ ispos ];
               while( sb-- ) {
                  temp = ST_MULT( *xrp0, k0 );
                  *xrp1 = ST_MULT( *xrp0, k1 );
                  *xrp0++ = temp; xrp1++;
               }
            }
         }
      }
   }
   else if( (mps->stereo) && ms_stereo ) { // MS stereo

      xrp0 = xr; xrp1 = &xr[ MPA_GRANULE_SIZE ];

      // #9 Begin
      sb = mps->imdct_max[ 0 ];
      if( sb < mps->imdct_max[ 1 ] ) sb = mps->imdct_max[ 1 ];
      sb = (INT16)(sb+1) * MPA_SSLIMIT;
      if( sb > MPA_GRANULE_SIZE ) sb = MPA_GRANULE_SIZE;
      // #9 End

      MPEG3A_MS( xrp0, xrp1, sb ); // ApolloRadio: AMMX
   }
   else { //Normal stereo or mono -> nothing to do !
      // Nothing
   }

   return MPEGDEC_ERR_NONE;

} /* MPEG3_stereo */

#undef MPEG3_stereo
static int MPEG3_stereo( MPA_STREAM *mps, MPEGAUD_FRACT_TYPE *xr, INT16 gr )
{
   INT16 sb;
   if( !mps->stereo || mps->header.mode != MPA_MODE_JOINT_STEREO ) return MPEGDEC_ERR_NONE;
   if( mps->header.mode_extension & 0x1 ) return MPEG3_stereo_is( mps, xr, gr );
   if( mps->header.mode_extension & 0x2 ) { // MS only: as in MPEG3_stereo_is
      sb = mps->imdct_max[ 0 ];
      if( sb < mps->imdct_max[ 1 ] ) sb = mps->imdct_max[ 1 ];
      sb = (INT16)(sb+1) * MPA_SSLIMIT;
      if( sb > MPA_GRANULE_SIZE ) sb = MPA_GRANULE_SIZE;
      MPEG3A_MS( xr, &xr[ MPA_GRANULE_SIZE ], sb ); // ApolloRadio: AMMX
   }
   return MPEGDEC_ERR_NONE;
}


// #8 Begin

// #8 End

static int MPEG3_reorder( MPA_STREAM *mps, MPEGAUD_FRACT_TYPE *xr,
                          MPEGAUD_FRACT_TYPE *ro, INT16 gr, INT16 ch )
/*--------------------------------------------------------------------------
   Reorder a granule (block type 2)
   Return 0 if Ok
*/
{
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];
   register MPEGAUD_FRACT_TYPE *pro;
   register MPEGAUD_FRACT_TYPE *pxr0, *pxr1, *pxr2;
   const INT16 *sfbindex;
   INT16 sfb, freq;
   INT16 sfb_start, sfb_lines;

   // In ISO/IEC 11172-3 window_switching_flag is set if window type <> 0
   // so, must be set if gi->block_type == 2 !
   if( gi->window_switching_flag && (gi->block_type == 2) ) {
      pro = ro;
      pxr2 = xr;
      sfbindex = sfBandIndex_s[ SFB_ROW( mps ) ][ mps->header.sampling_frequency ];
      sfb = 13;
      if( gi->mixed_block_flag ) { // No Reorder for the 2 first subbands
         freq = (2*MPA_SSLIMIT);
         while( freq-- ) *pro++ = *pxr2++;
         sfb -= 3;
         sfbindex += 3;
      }

      while( sfb-- ) {
         sfb_start = *sfbindex++;
         sfb_lines = *sfbindex - sfb_start;
         pxr0 = pxr2;
         pxr1 = pxr0 + sfb_lines;
         pxr2 = pxr1 + sfb_lines;
         freq = sfb_lines;
         while( freq-- ) {
            *pro++ = *pxr0++;
            *pro++ = *pxr1++;
            *pro++ = *pxr2++;
         }
      }
   }
   else {   // Long blocks are in good order
      memcpy( ro, xr, MPA_GRANULE_SIZE * sizeof(MPEGAUD_FRACT_TYPE) );
   }

   return MPEGDEC_ERR_NONE;

} /* MPEG3_reorder */


#define ALIAS_TYPE INT16
#define ALIAS_BITS 15
#define ALIAS_MULT( bu, cx ) (((bu) * (cx))>>(ALIAS_BITS))

static int MPEG3_antialias( MPA_STREAM *mps, MPEGAUD_FRACT_TYPE *xr,
                            INT16 gr, INT16 ch, INT16 sb_max )
/*--------------------------------------------------------------------------
   Apply the antialiasing buterfflies on a granule
   Return 0 if Ok
*/
{
   MPA_GRANULE_INFO *gi = &mps->side_info.ch[ ch ].gr[ gr ];


   INT16 sblim;

   if( gi->window_switching_flag && (gi->block_type == 2) ) {
      if( !gi->mixed_block_flag ) return MPEGDEC_ERR_NONE;
      sblim = 1;
   }
   else sblim = sb_max-1;

   if( MPEGSUB_mac ) MPEGSUBB_antialias_mac( xr, sblim ); // V4 MAC (mpegsub.c)
   else MPEGSUBB_antialias( xr, sblim );

   return MPEGDEC_ERR_NONE;

} /* MPEG3_antialias */

// #10 Begin
// #10 End

MPA_COLD int MPEG3_reset( MPA_STREAM *mps )
/*--------------------------------------------------------------------------
   Reset the decoder
*/
{
   int err;
   HUFFMAN *h = mps->huffman;

   // Reset the huffman decoder
   err = HUFF_reset( h );

   return err;

} /* MPEG3_reset */

INT32 MPEG3_decode_frame( MPA_STREAM *mps )
/*--------------------------------------------------------------------------
   Decode the current frame
   Return # of decoded samples
*/
{
   INT16 max_gr, gr, ch;
   int slots;
   BITSTREAM *bs = mps->bitstream;
   HUFFMAN *h = mps->huffman;
   int status;
   int start, seek_pos;
   INT16 pcm_offset[ 2 ];
   INT16 sb_max;
   INT16 channels = mps->channels;
   int err;

#define ERR_CHECK( i ) err = i; if( err ) return err

   ERR_CHECK( MPEG3_decode_side_info( mps ) );

   status = HUFF_set_start( h, mps->side_info.main_data_begin );
   slots = MPEG3_main_data_slots( mps );
   if( slots < 0 ) return MPEGDEC_ERR_BADFRAME; // ApolloRadio: free format / bad header would read a huge count

   (void)HUFF_fill_bstr( h, bs, slots ); // (end of stream: caught just below)

   if( BSTR_end( bs ) ) return MPEGDEC_ERR_EOF; // #2

   if( status ) {
      return 0; // Can't decode this frame (not enough data)
   }

   max_gr = (mps->header.ID == MPA_ID_1)?2:1;

   pcm_offset[ 0 ] = pcm_offset[ 1 ] = 0;
   seek_pos = HUFF_pos( h );
   for( gr=0; gr<max_gr; gr++ ) {
      for( ch=0; ch<mps->channels; ch++ ) {
         // WE HAVE TO SEEK IN HUFFMAN DATA
         // use part2_3_length of each granule
         HUFF_seek( h, seek_pos );
         start = HUFF_pos( h );
         // calculate next seek position with actual part2_3_length
         seek_pos += mps->side_info.ch[ ch ].gr[ gr ].part2_3_length;
         if( mps->header.ID == MPA_ID_1 ) {
            ERR_CHECK( MPEG3_decode_scale1( mps, gr, ch ) );
         }
         else {
            ERR_CHECK( MPEG3_decode_scale2( mps, gr, ch ) );
         }
         ERR_CHECK( MPEG3_huffman_decode( mps, mps->is, gr, ch, start ) );
         MPEG3_get_nul_pos( mps, mps->is, gr, ch ); // #10
         ERR_CHECK( MPEG3_dequantize_samples( mps, mps->is, &mps->xr[ ch ][ 0 ], gr, ch ) );
      }

      if( channels == 2 ) { // #8
         ERR_CHECK( MPEG3_stereo( mps, &mps->xr[ 0 ][ 0 ], gr ) );
      }

//      sb_max = MPEG3_imdct_number( mps, gr ); // #10
      for( ch=0; ch<channels; ch++ ) {
         INT16 ss;
         MPEGAUD_FRACT_TYPE *sub;
         INT16 *pcm;
         sb_max = mps->imdct_max[ ch ]; // #10
         pcm = mps->pcm[ ch ];
         if( mps->side_info.ch[ ch ].gr[ gr ].window_switching_flag &&
             (mps->side_info.ch[ ch ].gr[ gr ].block_type == 2) ) {
            ERR_CHECK( MPEG3_reorder( mps, &mps->xr[ ch ][ 0 ], &mps->lr[ 0 ][ 0 ], gr, ch ) );
            ERR_CHECK( MPEG3_antialias( mps, &mps->lr[ 0 ][ 0 ], gr, ch, sb_max ) );
            sub = &mps->lr[ 1 ][ 0 ];
            MPEGIMDCT_hybrid( mps->mpegimdct, &mps->lr[ 0 ][ 0 ], sub,
                              mps->side_info.ch[ ch ].gr[ gr ].block_type,
                              (BOOL)mps->side_info.ch[ ch ].gr[ gr ].mixed_block_flag,
                              ch, sb_max ); // #4

         }
         else {
            ERR_CHECK( MPEG3_antialias( mps, &mps->xr[ ch ][ 0 ], gr, ch, sb_max ) );
            sub = &mps->lr[ 1 ][ 0 ];
            MPEGIMDCT_hybrid( mps->mpegimdct, &mps->xr[ ch ][ 0 ], sub,
                              mps->side_info.ch[ ch ].gr[ gr ].block_type,
                              (BOOL)mps->side_info.ch[ ch ].gr[ gr ].mixed_block_flag,
                              ch, sb_max ); // #4
         }
         for( ss=0; ss<MPA_SSLIMIT; ss++ ) {
            pcm_offset[ ch ] += MPEGSUB_synthesis( mps->mpegsub, sub, ch, &pcm[ pcm_offset[ ch ] ] );
            sub += MPA_SBLIMIT;
         }
      }
   }
   HUFF_seek( h, seek_pos );

   return (INT32)pcm_offset[ 0 ];

} /* MPEG3_decode_frame */

