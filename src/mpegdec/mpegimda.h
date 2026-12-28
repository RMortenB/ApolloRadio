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

    File    :   MPEGIMDA.h

    Author  :   Stéphane TAVENARD

    $VER:   MPEGIMDA.h  0.0  (04/03/1997)

    (C) Copyright 1997-1997 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |04/03/1997| Initial revision                                     ST

    ------------------------------------------------------------------------

    MPEG IMDCT optimzed ! definitions

------------------------------------------------------------------------------*/

#ifndef MPEGIMDA_H
#define MPEGIMDA_H

#define R(r) __asm(#r)
void MPEGIMDA_hybrid( INT16 *in R(a0), INT16 *out R(a1), INT16 *prev R(a2),
                      INT16 block_type R(d0), INT16 mixed R(d1), INT16 sb_max R(d2) );
// V4 cores from 12969 on (MPEGIMDA-v12.s): 8 subbands at a time on the 128-bit AMMX
// registers. Same results; prevblk has another layout there, so a decoder uses one of the
// two for its whole life (MPEGDEC_v12, mpegsub.c).
void MPEGIMDA_hybrid_v12( INT16 *in R(a0), INT16 *out R(a1), INT16 *prev R(a2),
                          INT16 block_type R(d0), INT16 mixed R(d1), INT16 sb_max R(d2) );
#undef R
#endif /* MPEGIMDA_H */
