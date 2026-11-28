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

    File    :   BITSTR.h

    Author  :   Stéphane TAVENARD

    (C) Copyright 1997-1998 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |21/02/1997| Initial revision                                     ST
    1   |31/03/1997| First Aminet release                                 ST
    2   |19/04/1997| Added async I/O                                      ST
    3   |03/05/1997| Added stream access spec (& suppressed async I/O)    ST
    4   |07/05/1997| Added stream_size in stream access spec              ST
    5   |07/06/1997| Added BSTR_read_bytes                                ST
    6   |11/07/1997| Added LITTLE_ENDIAN define                           ST
    7   |01/11/1997| Added Hooks support (for AMIGA Version)              ST
    8   |02/05/1998| Added PPC support (for AMIGA Version)                ST
    9   |16/06/1998| Added BSTR_pos() function                            ST

    ------------------------------------------------------------------------

    C Definition of BitStream files handling
    Pure C Version

------------------------------------------------------------------------------*/

#ifndef BITSTR_H
#define BITSTR_H


#define BSTR_BUFF unsigned char

#include <stdio.h>




/* File stream access (#3)
   open:  open the bitstream, should return the file handle or NULL if failed)
          stream_size is the total size of the stream (in bytes, could be 0 if unknown)
   close: close the bitstream
   read:  read bytes from bitstream, return # of bytes read or <=0 if EOF
   seek:  seek to an absolute byte position inside the bitstream, return 0 if Ok
*/

typedef struct { // #3
   long  (*open)( char *stream_name, long buffer_size, long *stream_size );
   void (*close)( long handle );
   long (*read)( long handle, void *buffer, long num_bytes );
   int  (*seek)( long handle, long abs_byte_seek_pos );
} BITSTREAM_ACCESS;


typedef struct {
   BITSTREAM_ACCESS baccess; // #3
   long file_handle;         // #3
   long buffer_size;
   BSTR_BUFF *buffer;
   BSTR_BUFF *buffer_ptr;
   long remain_bytes;
   long bitstream_size;
   int end_of_stream;
   unsigned int bit_cache;
   int cache_size;
   unsigned int bits;
   long buffer_len; // #9
   long buffer_pos; // #9
} BITSTREAM;

#define BSTR_MAX_BITS 32

extern BITSTREAM *BSTR_open( BITSTREAM_ACCESS *bs_access, char *filename, long buffer_size );
/*------------------------------------------------------------------------------------------
   Open a BitStream for read
   Inputs:
      bs_access = specify how to access to the bitstream (functions)
               if NULL, use standard file i/o
      filename = name of the bitstream
      buffer_size = # of bytes read for each access
*/

extern void BSTR_close( BITSTREAM *bitstream );

extern int BSTR_seek( BITSTREAM *bitstream, long seek_byte_pos );

extern long BSTR_pos( BITSTREAM *bitstream ); // #9

#define BSTR_end( b ) b->end_of_stream

extern unsigned long BSTR_read_byte( BITSTREAM *b );
extern unsigned int BSTR_read_bytes( BITSTREAM *b, unsigned int count, char *buffer ); // #5

extern unsigned long BSTR_read_bits_cache( BITSTREAM *bitstream, unsigned int bit_count );

#define BSTR_read_bits( b, c ) ((b->cache_size >= (c)) ? \
                                (b->cache_size -= c, b->bits = b->bit_cache >> (32-(c)),\
                                 b->bit_cache <<= c, b->bits) :\
                                 BSTR_read_bits_cache( b, c ))

#endif
