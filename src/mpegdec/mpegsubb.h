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

    File    :   MPEGSUBB.h

    Author  :   Stéphane TAVENARD

    (C) Copyright 1997-1998 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |10/04/1997| Initial revision                                     ST
    1   |01/11/1997| Suppressed static vars                               ST
    2   |21/06/1998| Use external dewindow                                ST

    ------------------------------------------------------------------------

    MPEG SUBroutines optimized !

------------------------------------------------------------------------------*/

#ifndef MPEGSUBB_H
#define MPEGSUBB_H

#define R(r) __asm(#r)
void MPEGSUBB_filter_band( INT16 *band_ptr R(a0), INT16 *out_filter0 R(a1), INT16 *out_filter1 R(a2),
                           INT16 freq_div R(d0) );
void MPEGSUBB_window_band( INT16 *out_filter R(a0), INT16 *out_sample R(a1), INT16 *dewindow R(a2),
                           INT16 buffer_offset R(d0), INT16 w_begin R(d1), INT16 w_width R(d2),
                           INT16 freq_div R(d3), INT32 dew_shift R(d4) );
void MPEGSUBB_antialias( INT16 *xr R(a0), INT16 sblimit R(d0) );
/* V4 MAC kernels (cores from 12969 on; word mode works from 12894d) */
void MPEGSUBB_filter_band_mac( INT16 *band R(a0), INT16 *out_0 R(a1), INT16 *out_1 R(a2) );
void MPEGSUBB_antialias_mac( INT16 *xr R(a0), INT16 sblimit R(d0) );
void MPEGSUBB_window_mac( INT16 *out_filter R(a0), INT16 *out_sample R(a1), INT16 *macw_dew R(a2),
                          INT16 shift R(d1) );
#undef R
#endif /* MPEGSUBB_H */
