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

    File    :   MPEG2DEC.H

    Author  :   Stéphane TAVENARD

    $VER:   MPEG2DEC.H  0.1  (31/03/1997)

    (C) Copyright 1997-1997 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |23/02/1997| Initial revision                                     ST
    1   |31/03/1997| First Aminet release                                 ST

    ------------------------------------------------------------------------

    MPEG layer II decoding functions definitions

------------------------------------------------------------------------------*/

#ifndef MPEG2DEC_H
#define MPEG2DEC_H

int MPEG2_reset( MPA_STREAM *mps );
/*--------------------------------------------------------------------------
   Reset the decoder
*/

INT32 MPEG2_decode_frame( MPA_STREAM *mps );
/*--------------------------------------------------------------------------
   Decode the current frame
   Return # of decoded samples
*/

#endif /* MPEG2DEC_H */
