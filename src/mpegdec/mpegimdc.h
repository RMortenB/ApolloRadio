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

    File    :   MPEGIMDCT.H

    Author  :   Stéphane TAVENARD

    $VER:   MPEGIMDCT.H  0.0  (27/05/1997)

    (C) Copyright 1997-1997 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |27/05/1997| Initial revision                                     ST

    ------------------------------------------------------------------------

    MPEG Audio IMDCT hybrid filter definitions

------------------------------------------------------------------------------*/

#ifndef MPEGIMDCT_H
#define MPEGIMDCT_H

#define MPEGIMDCT_BLOCK_TYPE MPEGAUD_FRACT_TYPE

typedef struct {
   MPEGIMDCT_BLOCK_TYPE prevblk[ 2 ][ 18*32 ];
} MPEGIMDCT;

int MPEGIMDCT_reset( MPEGIMDCT *mpegimdct );
/*-----------------------------------------
   Reset the MPEGIMDCT module
*/

void MPEGIMDCT_close( MPEGIMDCT *mpegimdct );
/*------------------------------------------
   Close the MPEGIMDCT module
*/

MPEGIMDCT *MPEGIMDCT_open( void );
/*-------------------------------
   Open the MPEGIMDCT module
*/

int MPEGIMDCT_hybrid( MPEGIMDCT *mpegimdct, MPEGAUD_FRACT_TYPE *in,
                      MPEGAUD_FRACT_TYPE *out, INT16 block_type, BOOL mixed,
                      INT16 ch, INT16 sb_max );


#endif // MPEGIMDCT_H
