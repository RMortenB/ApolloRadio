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

    File    :   MPEGSUB.C

    Author  :   Stéphane TAVENARD

    (C) Copyright 1997-1998 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |20/02/1997| Initial revision                                     ST
    1   |31/03/1997| First Aminet release                                 ST
    2   |27/04/1997| Added MPEGSUB_init                                   ST
    3   |18/05/1997| Optimized Subband synthesis                          ST
    4   |27/05/1997| Removed IMDCT -> now MPEGIMDCT module                ST
    5   |05/06/1997| Added FPU Optimized version                          ST
    6   |01/11/1997| Use non static vars of asm optimized funcs           ST
    7   |21/06/1998| Added MPEGSUB_scale                                  ST

    ------------------------------------------------------------------------

    MPEG Audio Common layers Sub routines

------------------------------------------------------------------------------*/


#include "defs.h"
#include "mpegaud.h"
#include "mpegsub.h"
#include "mpegtab.h"
#include <assert.h>
#include <math.h>


#include "mpegsubb.h"
#include <exec/execbase.h>
extern struct ExecBase *SysBase;

/* 1 on V4 cores from 12969 on ($DFF3EA > 12900): the 64-bit AMMX set (LOAD/STORE, PCMP, TRANS,
   VPERM, ...) is gone there and its opcodes are reused, so the decoder takes the kernels that
   don't use it: the MAC window, dct32 and alias reduction (MPEGSUB_mac), the integer MS stereo
   (MPEGL3A-080.s reads MPEGDEC_v12) and the IMDCT on the 128-bit registers (MPEGIMDA-v12.s).
   0 on older V4 cores and on the V2. */
int MPEGDEC_v12 = 0;
int MPEGSUB_mac = 0;

#define V12_MIN_CORE 12901 /* new AMMX/FPU encodings */

static MPA_COLD UWORD core_rev( void )
{
   if( !(SysBase->AttnFlags & (1 << 10)) ) return 0; /* AFB_68080 */
   return *(volatile UWORD *)0xDFF3EA; /* the V2 reads 0 */
}

/* macw_dew[p] row j: w[j][(i + p) & 15], i = 0..31. Sample m of row j meets w[(m - start) & 15]:
   with off = (-start) & 15 that's word off + m of the row, read from macw_dew[off & 1] at word
   (off & ~1) + m, so the move.l pairs stay 4-aligned. Word-mode MAC: movec returns the exact sum
   of s*w (mod 2^32, as the AMMX code), asr.l #(scaled_shift - 1) gives window_band's result. */
#define MAC_OK( m ) ( (m)->w_width == 16 && (m)->freq_div == 1 && (m)->scaled_shift >= 1 )
static MPA_COLD void mac_table( MPEGSUB *mpegsub )
{
   INT16 j, i, p;

   for( p = 0; p < 2; p++ ) {
      for( j = 0; j < MPA_SBLIMIT; j++ )
         for( i = 0; i < 32; i++ )
            mpegsub->macw_dew[ p ][ j * 32 + i ] = mpegsub->scaled_dewindow[ j * 16 + ((i + p) & 15) ];
      for( i = 0; i < 32; i++ ) mpegsub->macw_dew[ p ][ MPA_SBLIMIT * 32 + i ] = 0;
   }
}





#define SUB_TYPE INT16

#define SUB_DCT_TYPE INT32

#define SUB_BAND_BITS MPEGAUD_FRACT_BITS
#define SUB_DEW_BITS MPEGTAB_DEW_BITS
#define SH 1
#define SUB_COS_BITS (16-SH)
#define SUB_OUT_BITS 16
#define SUB_IMDCT_BITS 14

// Align to BAND_BITS bit the result
#define MULT_COS( a, b ) (((a) * (b))>>(SUB_COS_BITS))
// Align to 16 bit the result
#define MULT_DEW( a, b ) ((a) * (b))
//#define SCALE_DEW( s ) ((s)>>(SUB_DEW_BITS+SUB_BAND_BITS-16+SUB_OUT_BITS-15)) // #7 Removed
#define SCALE_DEW( s ) ((s)>>(dew_shift)) // #7 Scaled dewindow
#define MULT_IMDCT( a, b ) (((a) * (b))>>(SUB_IMDCT_BITS))

// Fixed point version with 16-bit decimals
#define cos1_64  (32808>>SH)
#define cos3_64  (33127>>SH)
#define cos5_64  (33780>>SH)
#define cos7_64  (34802>>SH)
#define cos9_64  (36248>>SH)
#define cos11_64 (38203>>SH)
#define cos13_64 (40796>>SH)
#define cos15_64 (44224>>SH)
#define cos17_64 (48794>>SH)
#define cos19_64 (55008>>SH)
#define cos21_64 (63738>>SH)
#define cos23_64 (76640>>SH)
#define cos25_64 (97266>>SH)
#define cos27_64 (134859>>SH)
#define cos29_64 (223321>>SH)
#define cos31_64 (667812>>SH)
#define cos1_32  (32927>>SH)
#define cos3_32  (34242>>SH)
#define cos5_32  (37155>>SH)
#define cos7_32  (42390>>SH)
#define cos9_32  (51653>>SH)
#define cos11_32 (69513>>SH)
#define cos13_32 (112882>>SH)
#define cos15_32 (334309>>SH)
#define cos1_16  (33410>>SH)
#define cos3_16  (39410>>SH)
#define cos5_16  (58981>>SH)
#define cos7_16  (167963>>SH)
#define cos1_8   (35468>>SH)
#define cos3_8   (85627>>SH)
#define cos1_4   (46341>>SH)


INT16 MPEGSUB_synthesis( MPEGSUB *mpegsub,
                         MPEGAUD_FRACT_TYPE *bandPtr,
                         INT16 channel, INT16 *samples )
/*------------------------------------------------------------------
   SubBand synthesis filter
   -> Return # of pcm samples calculated
*/
{
   SUB_TYPE           *buf0, *buf1;
   SUB_TYPE           *buf_ptr;
   INT16               b_offset = mpegsub->b_offset[ channel ];
   MPEGAUD_FRACT_TYPE *bb = &mpegsub->bb[ channel ][ 0 ];

   if( b_offset & 1 ) { // Odd
      buf0 = &bb[ MPA_HANNING_SIZE + b_offset ];
      buf1 = &bb[ b_offset ];
      buf_ptr = &bb[ MPA_HANNING_SIZE ];
   }
   else { // Even
      buf0 = &bb[ b_offset ];
      buf1 = &bb[ MPA_HANNING_SIZE + b_offset ];
      buf_ptr = &bb[ 0 ];
   }

//   MPEGSUBB_filter_band( bandPtr, buf0, buf1 );
   if( MPEGSUB_mac && mpegsub->freq_div == 1 )
      MPEGSUBB_filter_band_mac( bandPtr, buf0, buf1 ); // V4 MAC dct32
   else
   MPEGSUBB_filter_band( bandPtr, buf0, buf1, mpegsub->freq_div ); // #6

//   MPEGSUBB_window_band( buf_ptr, samples, b_offset );
   if( MPEGSUB_mac && MAC_OK( mpegsub ) )
   { INT16 off = -b_offset & 15; // start = b_offset & 15 (w_begin 0)
      MPEGSUBB_window_mac( buf_ptr, samples, &mpegsub->macw_dew[ off & 1 ][ off & ~1 ],
                           mpegsub->scaled_shift - 1 ); }
   else
   MPEGSUBB_window_band( buf_ptr, samples, mpegsub->scaled_dewindow /* #7 */, b_offset,
                         mpegsub->w_begin, mpegsub->w_width, mpegsub->freq_div,
                         mpegsub->scaled_shift /* #7 */ ); // #6
     mpegsub->b_offset[ channel ] = (b_offset - 1) & 15;

   return mpegsub->pcm_count;
}

MPA_COLD int MPEGSUB_reset( MPEGSUB *mpegsub )
/*-----------------------------------
   Reset the MPEGSUB module
*/
{
   INT16 ch;

   if( !mpegsub ) return -1;
   // Reset sub band buffer
   memset( mpegsub->bb, 0, MPA_MAX_CHANNELS * 2 * MPA_HANNING_SIZE * sizeof( MPEGAUD_FRACT_TYPE ) );
   // Reset offsets
   for( ch=0; ch<MPA_MAX_CHANNELS; ch++ ) {
      mpegsub->b_offset[ ch ] = 0;
   }

   return 0;

} /* MPEGSUB_reset */

// #7 Begin
MPA_COLD int MPEGSUB_scale( MPEGSUB *mpegsub, INT32 scale_percent ) {
/*--------------------------------------------------------
   Set the scale of the output of synthesis filter
   input: scale_percent = scale in % (100 is nominal value)
   return 0 if Ok
*/
   INT16 i;

   if( mpegsub->scale_percent == scale_percent ) return 0;

   if( scale_percent <= 0 ) return -1;
   if( scale_percent > 10000 ) return -2;

   {
      INT32 s, c;

      s = MPEGTAB_DEW_BITS;
      c = scale_percent;
      while( (c <= 50) && (s < 17) ) {
         c <<= 1;
         s++;
      }
      while( (c > 100) && (s > 2) ) {
         c >>= 1;
         s--;
      }
      if( s == 2 ) c = 100; // Limit max scale
      mpegsub->scaled_shift = s;
      c <<= 14;
      c /= 100;
      for( i=0; i<MPA_HANNING_SIZE; i++ ) {
         mpegsub->scaled_dewindow[ i ] = (MPEGTAB_DEW_TYPE)(((INT32)MPT_dewindow[ i ] * c)>>14);
      }
      mac_table( mpegsub );
   }
   mpegsub->scale_percent = scale_percent;
   return 0;
}
// #7 End

MPA_COLD void MPEGSUB_close( MPEGSUB *mpegsub )
/*------------------------------------
   Close the MPEGSUB module
*/
{
   if( !mpegsub ) return;
   free( mpegsub );

} /* MPEGSUB_close */

MPA_COLD MPEGSUB *MPEGSUB_open( void )
/*----------------------------------------------------
   Open the MPEGSUB module
*/
{
   MPEGSUB *mpegsub;

   mpegsub = (MPEGSUB *)malloc( sizeof(MPEGSUB) );
   if( !mpegsub ) return NULL;
   if( core_rev() >= V12_MIN_CORE ) { MPEGDEC_v12 = 1; MPEGSUB_mac = 1; } /* no AMMX fallback there */
   (void)MPEGSUB_reset( mpegsub );
   mpegsub->scale_percent = 0; // #7
   MPEGSUB_scale( mpegsub, 100 ); // #7

   // ApolloRadio: full rate, quality HIGH
   mpegsub->pcm_count = MPA_SBLIMIT;
   mpegsub->w_begin = 0;
   mpegsub->w_width = 16;
   mpegsub->freq_div = 1;
   mpegsub->quality = 2;

   return mpegsub;

} /* MPEGSUB_open */


