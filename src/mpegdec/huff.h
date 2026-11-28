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

    File    :   HUFF.h

    Author  :   Stéphane TAVENARD

    $VER:   HUFF.h  0.3  (04/07/1997)

    (C) Copyright 1997-1997 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |17/03/1997| Initial revision                                     ST
    1   |31/03/1997| First aminet release                                 ST
    2   |07/06/1997| Added HUFF_fill_bytes                                ST
    3   |04/07/1997| Fix bug in HUFF_pos & HUFF_read_bits                 ST

    ------------------------------------------------------------------------

    Definition of Huffman Codes handling

------------------------------------------------------------------------------*/

#ifndef HUFF_H
#define HUFF_H

#include <stdio.h>

#define HUFF_BUFFER_SIZE 4096

// ApolloRadio: the 68080 decoder (MPEGL3A-080.s) reads the bits with bfextu
// straight from the ring buffer, so its first HUFF_MIRROR_SIZE bytes are
// repeated after its end. One call reads at most 287 pairs of 47 bits
// (1687 bytes) plus a 5-byte peek from a position below 4096 bytes.
#define HUFF_MIRROR_SIZE 2048

typedef struct {
   int buffer_size;
   unsigned char *buffer;
   int write_index;
   int pos;         // bit position of the next bit (0..HUFF_BUFFER_SIZE*8-1): read with
                    // bfextu from the ring, whose mirror makes any field contiguous
   INT16 nul_begin; // begin of last null zone
} HUFFMAN;

#define HUFF_MAX_BITS   32

extern void HUFF_close( HUFFMAN *h );
extern HUFFMAN *HUFF_open( void );

extern int HUFF_reset( HUFFMAN *h );
/*---------------------------------
   Reset an huffman stream
*/

// #3
#define HUFF_pos( h ) ((h)->pos)
#define HUFF_diff( start, stop ) (start <= stop)?(stop-start):((HUFF_BUFFER_SIZE<<3)+stop-start)

#define HUFF_fill_byte( h, b ) ( h->buffer[ h->write_index ] = b,\
                                 (h->write_index < HUFF_MIRROR_SIZE) ?\
                                 (h->buffer[ HUFF_BUFFER_SIZE + h->write_index ] = b) : 0,\
                                 h->write_index = (h->write_index + 1) & (HUFF_BUFFER_SIZE-1) )

#include "bitstr.h"
extern int HUFF_fill_bstr( HUFFMAN *h, BITSTREAM *bs, int count ); // main data, no copy buffer
/*-------------------------------------------------------------------------
   Write bytes to huffman buffer (#2)
*/

extern int HUFF_set_start( HUFFMAN *h, int start_pos );
extern int HUFF_seek( HUFFMAN *h, int seek_pos );

// Out-of-line HUFF_read_bits (ApolloRadio: for I-cache size)
extern unsigned long HUFF_get_bits( HUFFMAN *h, int count );

#define HUFF_read_bits( h, c ) HUFF_get_bits( h, c )

extern int HUFF_decode_pair( HUFFMAN *h, INT16 table, INT16 count, INT16 *x );

extern int HUFF_decode_quad( HUFFMAN *h, INT16 table, INT16 max_bits,
                             INT16 val_count, INT16 val_top, INT16 *x );

#endif /* HUFF_H */
