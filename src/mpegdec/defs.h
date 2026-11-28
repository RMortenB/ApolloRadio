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

    File    :   Defs.h

    Author  :   Stéphane TAVENARD

    (C) Copyright 1997-1997 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |19/02/1997| Initial revision                                     ST
    1   |02/05/1998| Adapted to PPC                                       ST

    ------------------------------------------------------------------------

    Global definitions

------------------------------------------------------------------------------*/

#ifndef DEFS_H
#define DEFS_H


typedef short BOOL;

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

typedef char  INT8;
typedef short INT16;
typedef long  INT32;
typedef unsigned char  UINT8;
typedef unsigned short UINT16;
typedef unsigned long  UINT32;

/*** Not sure that float is faster than double on ppc .... ***/
/*** And float seem to be buggy ... ***/

typedef float REAL;


#ifndef FALSE
#define FALSE 0
#endif

#ifndef TRUE
#define TRUE 1
#endif

#define FAR


// ApolloRadio: I-cache layout (see the Makefile). The 68080 I-cache is direct-mapped
// with a 32 KB period; init/teardown code and tables go to .text.cold / .text.tab,
// which the linker puts after the hot .text of all objects (same hunk).
#define MPA_COLD __attribute__((section(".text.cold")))
#define MPA_TAB  __attribute__((section(".text.tab")))
// Code only MPEG-2/2.5 (LSF) streams run (scalefactors, short-block null bands): cold,
// as the radio plays mostly MPEG-1. For mostly-LSF use (speech at 16-24 kHz, say)
// define it empty, which puts that code back into the hot .text.
#define MPA_LSF MPA_COLD

#endif /* DEFS_H */
