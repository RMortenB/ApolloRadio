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

    File    :   MPEGIMDC.C

    Author  :   Stéphane TAVENARD

    (C) Copyright 1997-1999 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |27/05/1997| Initial revision                                     ST
    1   |05/06/1997| Added FPU Optimized version                          ST
    2   |02/05/1998| PPC Support                                          ST
    3   |24/05/1999| Added some const                                     ST

    ------------------------------------------------------------------------

    MPEG Audio IMDCT hybrid filter

------------------------------------------------------------------------------*/


#include "defs.h"
#include "mpegaud.h"
#include "mpegimdc.h"
#include "mpegimda.h"
#include "mpegsub.h" // MPEGDEC_v12
#include <math.h>




int MPEGIMDCT_hybrid( MPEGIMDCT *mpegimdct, MPEGAUD_FRACT_TYPE *in,
                      MPEGAUD_FRACT_TYPE *out, INT16 block_type, BOOL mixed,
                      INT16 ch, INT16 sb_max )
/*--------------------------------------------------------------------------
   Apply the hybrid imdct to a granule
   Return 0 if Ok
*/
{
   if( MPEGDEC_v12 ) MPEGIMDA_hybrid_v12( in, out, mpegimdct->prevblk[ ch ], block_type, mixed, sb_max );
   else MPEGIMDA_hybrid( in, out, mpegimdct->prevblk[ ch ], block_type, mixed, sb_max );

   return 0;

} /* MPEGIMDCT_hybrid */



MPA_COLD int MPEGIMDCT_reset( MPEGIMDCT *mpegimdct )
/*-----------------------------------------
   Reset the MPEGIMDCT module
*/
{
   if( !mpegimdct ) return -1;
   // Reset previous block buffer
   memset( mpegimdct->prevblk, 0, MPA_MAX_CHANNELS * MPA_GRANULE_SIZE * sizeof( MPEGIMDCT_BLOCK_TYPE ) );

   return 0;

} /* MPEGIMDCT_reset */


MPA_COLD void MPEGIMDCT_close( MPEGIMDCT *mpegimdct )
/*------------------------------------------
   Close the MPEGIMDCT module
*/
{
   if( !mpegimdct ) return;
   free( mpegimdct );

} /* MPEGIMDCT_close */

MPA_COLD MPEGIMDCT *MPEGIMDCT_open( void )
/*-------------------------------
   Open the MPEGIMDCT module
*/
{
   MPEGIMDCT *mpegimdct;

   mpegimdct = (MPEGIMDCT *)malloc( sizeof(MPEGIMDCT) );
   if( !mpegimdct ) return NULL;
   (void)MPEGIMDCT_reset( mpegimdct );

   return mpegimdct;

} /* MPEGIMDCT_open */


