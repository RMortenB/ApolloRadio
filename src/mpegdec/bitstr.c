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

    File    :   BITSTR.c

    Author  :   Stéphane TAVENARD

    (C) Copyright 1997-1998 Stéphane TAVENARD
        All Rights Reserved

    #Rev|   Date   |                      Comment
    ----|----------|--------------------------------------------------------
    0   |21/02/1997| Initial revision                                     ST
    1   |31/03/1997| First Aminet release                                 ST
    2   |19/04/1997| Added async I/O                                      ST
    3   |03/05/1997| Added file access spec                               ST
    4   |07/05/1997| Added stream_size in stream access spec              ST
    5   |07/06/1997| Added BSTR_read_bytes                                ST
    6   |04/07/1997| Added stream size calc with fseek & ftell            ST
    7   |19/07/1997| Change BSTR_seek error handling & defaut Amiga I/O   ST
    8   |01/11/1997| Added Hooks support (for AMIGA Version)              ST
    9   |02/05/1998| Added PPC support (for AMIGA Version)                ST
    10  |16/06/1998| Added BSTR_pos() function                            ST
    11  |23/06/1998| Optimized ppc cache                                  ST

    ------------------------------------------------------------------------

    BitStream files handling
    Pure C Version

------------------------------------------------------------------------------*/

#include "defs.h" // #8
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bitstr.h"


/* Default file I/O functions (#3) */


/* End of default file I/O functions */

MPA_COLD void BSTR_close( BITSTREAM *bitstream )
{
   if( bitstream ) {
      if( bitstream->buffer ) {
         free( bitstream->buffer );
      }
      if( bitstream->file_handle ) { // #3
         if( bitstream->baccess.close ) {
            bitstream->baccess.close( bitstream->file_handle );
         }
      }

      free( bitstream );
   }
}

MPA_COLD BITSTREAM *BSTR_open( BITSTREAM_ACCESS *bs_access, char *filename, long buffer_size )
/*-----------------------------------------------------------------------------------
   Open a BitStream for read
   Inputs:
      bs_access = specify how to access to the bitstream (functions)
               if NULL, use standard file i/o
      filename = name of the bitstream
      buffer_size = # of bytes read for each access
*/
{
   BITSTREAM *bs;

   bs = (BITSTREAM *)malloc( sizeof( BITSTREAM ) );
   if( !bs ) return NULL;
   memset( bs, 0, sizeof( BITSTREAM ) );
   if( bs_access ) { // #3
      bs->baccess = *bs_access;
   }
   else {
      free( bs ); // no default file I/O in the player build
      return NULL;
   }
   // Buffer size must be 4-bytes aligned
   buffer_size &= ~3;

   bs->buffer = malloc( buffer_size );
   if( !bs->buffer ) {
      BSTR_close( bs );
      return NULL;
   }
   bs->buffer_size = buffer_size;

   if( !bs->baccess.open ) { // #3
      BSTR_close( bs );
      return NULL;
   }
   bs->file_handle = bs->baccess.open( filename, buffer_size, &bs->bitstream_size );

   if( !bs->file_handle ) {
      BSTR_close( bs );
      return NULL;
   }
//   (void)BSTR_seek( bs, 0 );

   bs->buffer_ptr = bs->buffer; // #10
   bs->buffer_len = 0; // #10
   bs->buffer_pos = 0; // #10

   return bs;
}

static int fill_buffer( BITSTREAM *bitstream )
{
   bitstream->buffer[ 1 ] = bitstream->buffer[ 2 ] = bitstream->buffer[ 3 ] = 0;

   if( bitstream->end_of_stream ) return 1; // #3

   if( !bitstream->baccess.read ) return 1; // #3

   bitstream->remain_bytes = bitstream->baccess.read( bitstream->file_handle,
                                                      bitstream->buffer,
                                                      bitstream->buffer_size ); // #3

   bitstream->buffer_len = bitstream->remain_bytes; // #10
   bitstream->buffer_pos += (long)bitstream->buffer_ptr - (long)bitstream->buffer; // #10

   bitstream->buffer_ptr = bitstream->buffer;
   bitstream->cache_size = 0;

   if( bitstream->remain_bytes <= 0 ) {
      bitstream->end_of_stream = 1;
      return 1; /* empty */
   }
   else if( bitstream->remain_bytes < 4 ) {
      bitstream->remain_bytes = 4;
   }

   return 0;

} /* fill_buffer */


#define FILL_CACHE( b ) { if( b->remain_bytes <= 0 ) fill_buffer( b ); b->remain_bytes -= 4;\
   b->bit_cache = (((unsigned long)b->buffer_ptr[0])<<24) |\
                  (((unsigned long)b->buffer_ptr[1])<<16)|\
                                  (((unsigned long)b->buffer_ptr[2])<<8) |\
                                  ((unsigned long)b->buffer_ptr[3]); b->buffer_ptr+=4;\
   }


MPA_COLD int BSTR_seek( BITSTREAM *bitstream, long seek_byte_pos ) // seek / resync / open only
{
   int err;

   // #10 Begin
   // Optimize seek if inside current buffer
   long offset_pos = seek_byte_pos - bitstream->buffer_pos;

   if( bitstream->buffer_len > 0 ) {
      if( (offset_pos >= 0) && (offset_pos < bitstream->buffer_len) ) {
         // Use current buffer
         long remain = offset_pos & 3; // Remainder
         offset_pos &= ~3; // align to 32 bit
         bitstream->remain_bytes = bitstream->buffer_len - offset_pos;
         bitstream->buffer_ptr = bitstream->buffer + offset_pos;
         bitstream->cache_size = 0;
         bitstream->bits = 0;
         FILL_CACHE( bitstream );
         bitstream->cache_size = 32;
         // Skip remainder
         while( remain-- ) (void)BSTR_read_byte( bitstream );
         return 0;
      }
   }
   // #10 End
   if( bitstream->baccess.seek ) {
      err = bitstream->baccess.seek( bitstream->file_handle, seek_byte_pos );
      if( err ) return err; // #7
   }
   bitstream->remain_bytes = 0;
   bitstream->buffer_ptr = bitstream->buffer;
   bitstream->end_of_stream = 0;
   bitstream->cache_size = 0;
   bitstream->bits = 0;
   bitstream->buffer_len = 0; // #10
   bitstream->buffer_pos = seek_byte_pos; // #10
   return 0;
}


/* #10 Begin */
long BSTR_pos( BITSTREAM *bitstream ) {

   return bitstream->buffer_pos + (long)bitstream->buffer_ptr - (long)bitstream->buffer
          - (bitstream->cache_size >> 3);
}
/* #10 End */

unsigned long BSTR_read_byte( BITSTREAM *b )
{
   if( b->cache_size < 8 ) {
      FILL_CACHE( b );
      b->cache_size = 32;
   }
   if( b->cache_size & 7 ) { // Not aligned
      b->bit_cache <<= b->cache_size & 7;
      b->cache_size &= ~7;
   }

   b->bits = b->bit_cache >> 24;
   b->bit_cache <<= 8;
   b->cache_size -= 8;
   return b->bits;
}

unsigned int BSTR_read_bytes( BITSTREAM *b, unsigned int count, char *buffer )
{
   if( count == 0 ) return 0;

   if( b->cache_size & 7 ) { // Not aligned
      b->bit_cache <<= b->cache_size & 7;
      b->cache_size &= ~7;
   }
   while( (b->cache_size > 0) && (count > 0) ) { // ApolloRadio: was count-- > 0, which wrapped
      *buffer++ = b->bit_cache >> 24;             // count (unsigned) when it ended inside the
      b->bit_cache <<= 8;                         // cache: short reads (HUFF_fill_bstr at the
      b->cache_size -= 8;                         // ring's end) then copied ~4 GB
      count--;
   }
   while( count > 3 ) {
      register int to_fill;

      if( b->remain_bytes <= 0 ) {
         if( fill_buffer( b ) ) return 0;
      }
      to_fill = count & ~3; // Important 4-bytes aligned
      // Note: b->remain_bytes is always 4-bytes aligned
      if( to_fill > b->remain_bytes ) to_fill = b->remain_bytes;

      memcpy( buffer, b->buffer_ptr, to_fill );
      count -= to_fill;
      buffer += to_fill;
      b->remain_bytes -= to_fill;
      b->buffer_ptr += to_fill;
   }

   // Not 4 bytes aligned -> use cached read
   while( count > 0 ) {
      *buffer++ = BSTR_read_byte( b );
      count--;
   }

   b->bits = (unsigned int)*(buffer-1);
   return 1;
}

unsigned long BSTR_read_bits_cache( BITSTREAM *b, unsigned int count )
{
   register unsigned long bits;

   bits = b->bit_cache >> (32 - count);
   count -= b->cache_size;

   FILL_CACHE( b );
   b->cache_size = 32 - count;

   bits |= b->bit_cache >> (32 - count);
   b->bit_cache <<= count;

   return bits;
}

