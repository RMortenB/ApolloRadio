;------------------------------------------------------------------------------
;
;   File    :   MPEGL3A-080.s
;
;   Layer III front end for the Apollo 68080 (ApolloRadio, 2026-11):
;   Huffman big values and count1 quads, the requantiser inner loop and
;   MS stereo, in place of MPEGDEC's C loops in huff.c and mpeg3dec.c.
;   Bit-exact with MPEGDEC's C code.
;
;   Part of ApolloRadio's build of MPEGALibrary. Free software under the GNU
;   Lesser General Public License, version 3 or later (see COPYING.LESSER).
;
;   68080 notes:
;   - the bit reader is a memory bitfield, bfextu (buf){pos:n}, on a ring
;     buffer with a mirror after its end (huff.c), so there is no bit cache
;     to refill and no wrap test;
;   - one table entry gives a whole pair (sign bits included in the index),
;     written with one move.l; the length is a byte table (upper bits of the
;     register stay 0, so it adds straight to the bit position);
;   - signs in the requantiser use predicated bpl.s + neg (no mispredicts);
;   - loops end in subq.l #1 + bne.s, or cmp + bne.s (fused / paired);
;   - AMMX data lives in E registers only. The caller's task has
;     SR bit 11 set (player.c).
;
;------------------------------------------------------------------------------

               XDEF     _HUFFA_pairs
               XDEF     _HUFFA_quads
               XDEF     _MPEG3A_dequant
               XDEF     _MPEG3A_ms
               XREF     _MPEGDEC_v12
               XDEF     _MPEG3A_side_info
               XDEF     _MPEG3A_scale1

               section  .text,code         ; merged with the C code: one hunk (see Makefile)

; HUFFA_TAB (huff.c)
HT_VAL         equ      0               ; ULONG val[ 1<<nbits ]: leaf (x<<16)|(y&$ffff), or node ptr
HT_LEN         equ      4               ; UBYTE len[ 1<<nbits ]: bits of a leaf (code + signs), 0 = node
HT_NBITS       equ      8               ; ULONG index width

;------------------------------------------------------------------------------
; ULONG HUFFA_pairs( UBYTE *buf a0, INT16 *x a1, HUFFA_TAB *t a2,
;                    ULONG pos d0, ULONG count d1, ULONG linbits d2 )
; Decodes count (>0) pairs from bit position pos, returns the new position.
;
; A node (slow path) is 4 bytes [K][M][x][y]: skip K bits; if M=0 the code
; is (x,y), else index the next M bits into 2^M entries [Lrest][0][x][y]
; that follow the node. Signs and linbits are then read one by one.
;------------------------------------------------------------------------------
_HUFFA_pairs
               movem.l  d2-d7/a2-a6,-(sp)
               move.l   d0,d7                ; d7 = bit position
               move.l   d2,d5                ; d5 = linbits
               move.l   HT_NBITS(a2),d6      ; d6 = index width
               move.l   HT_LEN(a2),a3        ; a3 = len[]
               move.l   HT_VAL(a2),a2        ; a2 = val[]
               lea      (a1,d1.l*4),a6       ; a6 = end of output
               moveq.l  #0,d1                ; d1 = len, upper 24 bits stay 0
.loop
               bfextu   (a0){d7:d6},d0
               move.l   (a2,d0.l*4),d2       ; pair, or node
               move.b   (a3,d0.l),d1         ; leaf length
               beq.s    .node
               add.l    d1,d7
               move.l   d2,(a1)+             ; x, y
               cmp.l    a6,a1
               bne.s    .loop
.done
               move.l   d7,d0
               movem.l  (sp)+,d2-d7/a2-a6
               rts

.node
               move.l   d2,a4
               moveq.l  #0,d3
               move.b   (a4),d3              ; K
               add.l    d3,d7
               move.b   1(a4),d3             ; M
               beq.s    .code
               bfextu   (a0){d7:d3},d3
               lea      4(a4,d3.l*4),a4      ; sub entry
               moveq.l  #0,d3
               move.b   (a4),d3              ; Lrest
               add.l    d3,d7
.code
               moveq.l  #0,d4
               moveq.l  #0,d3
               move.b   2(a4),d4             ; x
               move.b   3(a4),d3             ; y
               tst.l    d5
               beq.s    .xsign
               cmp.b    #15,d4
               bne.s    .xsign
               bfextu   (a0){d7:d5},d0       ; linbits (1..13)
               add.l    d0,d4
               add.l    d5,d7
               cmp.l    #8191,d4             ; clamp: pow_4_3 has 8192 entries (as huff.c)
               bls.s    .xok
               move.l   #8191,d4
.xok
.xsign
               tst.l    d4
               beq.s    .y
               bftst    (a0){d7:1}
               beq.s    .xpos
               neg.l    d4
.xpos
               addq.l   #1,d7
.y
               tst.l    d5
               beq.s    .ysign
               cmp.b    #15,d3
               bne.s    .ysign
               bfextu   (a0){d7:d5},d0
               add.l    d0,d3
               add.l    d5,d7
               cmp.l    #8191,d3             ; clamp: pow_4_3 has 8192 entries (as huff.c)
               bls.s    .yok
               move.l   #8191,d3
.yok
.ysign
               tst.l    d3
               beq.s    .store
               bftst    (a0){d7:1}
               beq.s    .ypos
               neg.l    d3
.ypos
               addq.l   #1,d7
.store
               move.w   d4,(a1)+
               move.w   d3,(a1)+
               cmp.l    a6,a1
               bne      .loop
               bra      .done

;------------------------------------------------------------------------------
; ULONG HUFFA_quads( UBYTE *buf a0, INT16 *x a1, HUFFA_QTAB *t a2,
;                    ULONG pos d0, LONG max_bits d1, ULONG n d2 )
; Decodes count1 quads while fewer than max_bits bits are used and fewer
; than n quads are done (the C loop's two conditions). Returns the number
; of quads. HUFFA_QTAB: val8 (4 INT16 per entry, signs included),
; len[] (code + sign bits), nbits (10 for table A, 8 for table B).
;------------------------------------------------------------------------------
_HUFFA_quads
               movem.l  d2-d7/a2-a3,-(sp)
               move.l   d0,d7                ; bit position
               move.l   d0,d6
               add.l    d1,d6                ; d6 = end position
               move.l   d2,d4                ; quads left
               moveq.l  #0,d0
               tst.l    d4
               beq.s    .qdone
               move.l   HT_NBITS(a2),d5
               move.l   HT_LEN(a2),a3
               move.l   HT_VAL(a2),a2
               moveq.l  #0,d1
.qloop
               cmp.l    d6,d7
               bge.s    .qdone
               bfextu   (a0){d7:d5},d0
               move.l   (a2,d0.l*8),d2       ; two consecutive reads: fused on the V4
               move.l   4(a2,d0.l*8),d3
               move.b   (a3,d0.l),d1
               add.l    d1,d7
               move.l   d2,(a1)+
               move.l   d3,(a1)+
               subq.l   #1,d4
               bne.s    .qloop
.qdone
               move.l   (sp),d0              ; n (saved d2)
               sub.l    d4,d0
               movem.l  (sp)+,d2-d7/a2-a3
               rts

;------------------------------------------------------------------------------
; INT16 *MPEG3A_dequant( INT16 *is a0, INT16 *xr a1, DQBAND *b a2, ULONG nb d0,
;                        ULONG *pow43 a3, ULONG zeros d1, LONG gk d2,
;                        INT32 *pow4 d3, INT32 *pre d4 )
; For each of nb bands { INT16 count; INT16 k; } (k: scalefactor term, already
; with preflag / scale / subblock gain), as mpeg3dec.c's C loops with t = gk - 2k:
;    pow4/pre = the tables + (t & 3) * 8192 entries,
;    shift = 13 - 14 - ((t - 385) >> 2), clamped to <= 32 (32 or more gives 0),
;    xr = sign(is) * round(pow4[|is|] / 2^(shift + (MPT_pow_4_3[|is|] & $ff)))
; (rounded half up on the magnitude; MPEGA truncated toward zero), then zeros more
; samples of 0. Returns the new xr.
; shift >= 0 (nearly always): pre[v] = pow4[v] >> (exp[v] - 1) (unsigned, one bit
; more than the result needs) is precomputed; floors of power-of-2 divisions nest, so
; (pre[v] + 2^shift) >> (shift + 1) is exactly the rounded value: one load, add and
; shift per sample. Signs without branches: m = v >> 15, |v| = (v ^ m) - m, and the
; 16-bit result likewise.
; shift < 0 (global gain above about 210): the exact two-table loop, rounded when
; exp + shift >= 1; below that asr.l acts mod 64 like the C code's shift.
;------------------------------------------------------------------------------
_MPEG3A_dequant
               movem.l  d2-d7/a2-a6,-(sp)
               move.l   d4,-(sp)             ; 16(sp) = pre tables
               move.l   d3,-(sp)             ; 12(sp) = pow4 tables
               move.l   d2,-(sp)             ; 8(sp) = gk
               move.l   d1,-(sp)             ; 4(sp) = zeros
               move.l   d0,-(sp)             ; (sp) = bands left
               moveq.l  #15,d7               ; sign mask shift
               tst.l    d0
               beq.w    .zero
.band
               moveq.l  #0,d0
               move.w   (a2)+,d0             ; count
               move.w   (a2)+,d6             ; k
               ext.l    d6
               add.l    d6,d6
               neg.l    d6
               add.l    8(sp),d6             ; t = gk - 2k
               moveq.l  #3,d5
               and.l    d6,d5
               moveq.l  #15,d1
               lsl.l    d1,d5                ; (t & 3) * 8192 * 4
               move.l   12(sp),a4
               add.l    d5,a4                ; pow4
               move.l   16(sp),a6
               add.l    d5,a6                ; pre
               sub.l    #385,d6
               asr.l    #2,d6
               not.l    d6                   ; shift = -1 - ((t - 385) >> 2)
               moveq.l  #32,d1
               cmp.l    d1,d6
               ble.s    .shok
               move.l   d1,d6
.shok
               lea      (a1,d0.l*2),a5       ; end of the band in xr
               tst.w    d6
               bmi.w    .slow
               moveq.l  #1,d1
               lsl.l    d6,d1                ; 2^shift (0 for shift 32)
               movea.l  d1,a4                ; rounding term (a4: slow path only)
               addq.l   #1,d6                ; shift + 1
               lsr.l    #1,d0
               bcc.s    .feven
               move.w   (a0)+,d0             ; odd count: one sample first
               move.w   d0,d1
               asr.w    d7,d1
               eor.w    d1,d0
               sub.w    d1,d0
               move.l   (a6,d0.w*4),d2
               add.l    a4,d2
               lsr.l    d6,d2
               eor.w    d1,d2
               sub.w    d1,d2
               move.w   d2,(a1)+
.feven
               cmp.l    a5,a1
               beq.s    .next
.fast                                        ; two samples per turn
               move.w   (a0)+,d0
               move.w   (a0)+,d3
               move.w   d0,d1
               move.w   d3,d4
               asr.w    d7,d1                ; m
               asr.w    d7,d4
               eor.w    d1,d0
               eor.w    d4,d3
               sub.w    d1,d0                ; |v|
               sub.w    d4,d3
               move.l   (a6,d0.w*4),d2
               move.l   (a6,d3.w*4),d5
               add.l    a4,d2
               add.l    a4,d5
               lsr.l    d6,d2
               lsr.l    d6,d5
               eor.w    d1,d2
               eor.w    d4,d5
               sub.w    d1,d2
               sub.w    d4,d5
               move.w   d2,(a1)+
               move.w   d5,(a1)+
               cmp.l    a5,a1
               bne.s    .fast
.next
               subq.l   #1,(sp)
               bne.w    .band
               bra.s    .zero

.slow                                        ; shift < 0: exact two-table path
               cmp.l    a5,a1
               beq.s    .next
.sl
               move.w   (a0)+,d0
               bpl.s    .s1
               neg.w    d0
.s1            move.l   (a4,d0.w*4),d1
               move.b   3(a3,d0.w*4),d2
               add.b    d6,d2
               ble.s    .s3                  ; exp + shift <= 0: no rounding bit
               moveq.l  #-1,d3
               add.b    d2,d3
               moveq.l  #1,d4
               lsl.l    d3,d4
               add.l    d4,d1                ; + 2^(exp + shift - 1)
               lsr.l    d2,d1
               bra.s    .s4
.s3            asr.l    d2,d1
.s4
               tst.w    -2(a0)
               bpl.s    .s2
               neg.l    d1
.s2            move.w   d1,(a1)+
               cmp.l    a5,a1
               bne.s    .sl
               bra.s    .next

.zero
               move.l   4(sp),d0             ; zeros
               beq.s    .end
               moveq.l  #0,d1
               lsr.l    #1,d0
               bcc.s    .zl
               move.w   d1,(a1)+
.zl            tst.l    d0
               beq.s    .end
.zloop         move.l   d1,(a1)+
               subq.l   #1,d0
               bne.s    .zloop
.end
               lea      20(sp),sp
               move.l   a1,d0
               movem.l  (sp)+,d2-d7/a2-a6
               rts

;------------------------------------------------------------------------------
; void MPEG3A_ms( INT16 *x0 a0, INT16 *x1 a1, ULONG n d0 )
; MS stereo: x0' = ((INT16)(x0+x1) * 11585 + 8192) >> 14, x1' likewise with (INT16)(x0-x1)
; (rounded; MPEGA truncated). AMMX: v*11585>>14 = v*46340>>16 = v + ((v*-19196)>>16)
; (pmulh is the floor of the high word), and the rounding bit is bit 15 of the low
; word (pmull): low < 0 gives a -1 mask, subtracted. 4 samples per step, the rest
; (n & 3) in integer.
;------------------------------------------------------------------------------
_MPEG3A_ms
               movem.l  d2-d7/a2,-(sp)
               tst.l    _MPEGDEC_v12         ; core 12969+: no 64-bit AMMX (mpegsub.c)
               bne.s    .xv12
               move.l   d0,d7
               lsr.l    #2,d7                ; quads
               beq.s    .xtail
               lea      ms_k,a2
               load     (a2),e8              ; 4 x -19196
               load     8(a2),e9             ; 0
.xq
               load     (a0),e0              ; l
               load     (a1),e1              ; r
               paddw    e0,e1,e2             ; s = l + r
               psubw    e1,e0,e3             ; d = l - r
               pmulh    e8,e2,e4
               pmulh    e8,e3,e5
               pmull    e8,e2,e6             ; low words: bit 15 = rounding bit
               pmull    e8,e3,e7
               paddw    e2,e4,e4
               paddw    e3,e5,e5
               pcmpgtw  e6,e9,e6             ; 0 > low: -1
               pcmpgtw  e7,e9,e7
               psubw    e6,e4,e4
               psubw    e7,e5,e5
               store    e4,(a0)+
               store    e5,(a1)+
               subq.l   #1,d7
               bne.s    .xq
.xtail
               and.l    #3,d0
.xv12
               tst.l    d0
               beq.s    .xend
               bsr.s    ms_int_loop
.xend
               movem.l  (sp)+,d2-d7/a2
               rts

;------------------------------------------------------------------------------
; MPEG3A_ms's tail: the last n & 3 samples, one at a time
; a0/a1 = x0/x1, d0 = n (> 0); uses d1-d7
;------------------------------------------------------------------------------
ms_int_loop
               move.w   #11585,d6
               moveq.l  #14,d5
               move.l   #8192,d4             ; rounding
.il
               move.w   (a0),d1
               move.w   (a1),d2
               move.w   d1,d3
               add.w    d2,d3                ; (INT16)(l + r)
               sub.w    d2,d1                ; (INT16)(l - r)
               muls.w   d6,d3
               muls.w   d6,d1
               add.l    d4,d3
               add.l    d4,d1
               asr.l    d5,d3
               asr.l    d5,d1
               move.w   d3,(a0)+
               move.w   d1,(a1)+
               subq.l   #1,d0
               bne.s    .il
               rts

;------------------------------------------------------------------------------
; Side info and MPEG-1 scalefactors (mpeg3dec.c, MPEG3_decode_side_info and
; MPEG3_decode_scale1): fields taken with bfextu at a bit position kept in d7, as
; the Huffman code above. Offsets: MPA_SIDE_INFO / MPA_GRANULE_INFO /
; MPA_SCALE_FAC3 (mpegaud.h), checked by mpeg3dec.c at compile time.
;------------------------------------------------------------------------------
SI_MDB         equ      0               ; main_data_begin
SI_PRIV        equ      2               ; private_bits
SI_SCFSI       equ      4               ; ch[ 0 ].scfsi[ 4 ]
SI_GR          equ      12              ; ch[ 0 ].gr[ 2 ]
SI_CH          equ      80              ; sizeof ch[ 0 ]
GI_SIZE        equ      36
GI_P23         equ      0               ; part2_3_length
GI_BIGV        equ      2               ; big_values
GI_GAIN        equ      4               ; global_gain
GI_SCFC        equ      6               ; scalefac_compress
GI_WSF         equ      8               ; window_switching_flag
GI_BT          equ      10              ; block_type
GI_MIXED       equ      12              ; mixed_block_flag
GI_TSEL        equ      14              ; table_select[ 3 ]
GI_SBG         equ      20              ; subblock_gain[ 3 ]
GI_R0          equ      26              ; region0_count
GI_R1          equ      28              ; region1_count
GI_PRE         equ      30              ; preflag
GI_SCS         equ      32              ; scalefac_scale
GI_C1T         equ      34              ; count1table_select
SF_L           equ      0               ; l[ 23 ]
SF_S           equ      46              ; s[ 3 ][ 13 ]
SF_ROW         equ      26              ; sizeof s[ 0 ]

; field: d2 = next \1 bits (1..8), d7 += \1
FLD            macro
               bfextu   (a0){d7:\1},d2
               addq.l   #\1,d7
               endm

;------------------------------------------------------------------------------
; void MPEG3A_side_info( UINT8 *sib a0, MPA_SIDE_INFO *si a1, ULONG mode d0,
;                        ULONG channels d1 )
; mode bit 0: MPEG-1 (else LSF), bit 1: stereo. sib holds the side info bytes,
; 4 more readable. Writes the same fields as the C version, and no others.
;------------------------------------------------------------------------------
_MPEG3A_side_info
               movem.l  d2-d7/a2-a3,-(sp)
               btst     #0,d0
               beq.s    .lsf
               bfextu   (a0){0:9},d2         ; MPEG-1
               move.w   d2,SI_MDB(a1)
               moveq.l  #9,d7
               moveq.l  #5,d3
               btst     #1,d0
               beq.s    .p1
               moveq.l  #3,d3
.p1
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,SI_PRIV(a1)
               lea      SI_SCFSI(a1),a2
               move.l   d1,d4
.scfsi
               moveq.l  #3,d5
.scf1
               FLD      1
               move.w   d2,(a2)+
               dbra     d5,.scf1
               lea      SI_CH-8(a2),a2
               subq.l   #1,d4
               bne.s    .scfsi
               moveq.l  #2,d6                ; granules
               moveq.l  #4,d5                ; scalefac_compress width
               bra.s    .grs
.lsf
               bfextu   (a0){0:8},d2
               move.w   d2,SI_MDB(a1)
               moveq.l  #8,d7
               moveq.l  #1,d3
               btst     #1,d0
               beq.s    .p2
               moveq.l  #2,d3
.p2
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,SI_PRIV(a1)
               moveq.l  #1,d6
               moveq.l  #9,d5
.grs
               lea      SI_GR(a1),a3         ; ch[ 0 ].gr[ gr ]
.gr
               move.l   a3,a2
               move.l   d1,d4
.ch
               moveq.l  #12,d3
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,GI_P23(a2)
               moveq.l  #9,d3
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,GI_BIGV(a2)
               FLD      8
               move.w   d2,GI_GAIN(a2)
               bfextu   (a0){d7:d5},d2
               add.l    d5,d7
               move.w   d2,GI_SCFC(a2)
               FLD      1
               move.w   d2,GI_WSF(a2)
               tst.l    d2
               beq.s    .nows
               FLD      2
               move.w   d2,GI_BT(a2)
               move.l   d2,d3                ; block_type
               FLD      1
               move.w   d2,GI_MIXED(a2)
               FLD      5
               move.w   d2,GI_TSEL(a2)
               FLD      5
               move.w   d2,GI_TSEL+2(a2)
               FLD      3
               move.w   d2,GI_SBG(a2)
               FLD      3
               move.w   d2,GI_SBG+2(a2)
               FLD      3
               move.w   d2,GI_SBG+4(a2)
               moveq.l  #7,d2                ; region0_count: 8 for pure short blocks
               cmp.l    #2,d3
               bne.s    .r07
               tst.w    GI_MIXED(a2)
               bne.s    .r07
               moveq.l  #8,d2
.r07
               move.w   d2,GI_R0(a2)
               moveq.l  #20,d3
               sub.l    d2,d3
               move.w   d3,GI_R1(a2)
               bra.s    .tail
.nows
               FLD      5
               move.w   d2,GI_TSEL(a2)
               FLD      5
               move.w   d2,GI_TSEL+2(a2)
               FLD      5
               move.w   d2,GI_TSEL+4(a2)
               FLD      4
               move.w   d2,GI_R0(a2)
               FLD      3
               move.w   d2,GI_R1(a2)
               clr.w    GI_BT(a2)
.tail
               btst     #0,d0
               beq.s    .nopre
               FLD      1
               move.w   d2,GI_PRE(a2)
.nopre
               FLD      1
               move.w   d2,GI_SCS(a2)
               FLD      1
               move.w   d2,GI_C1T(a2)
               lea      SI_CH(a2),a2
               subq.l   #1,d4
               bne      .ch
               lea      GI_SIZE(a3),a3
               subq.l   #1,d6
               bne      .gr
               movem.l  (sp)+,d2-d7/a2-a3
               rts

;------------------------------------------------------------------------------
; ULONG MPEG3A_scale1( UINT8 *buf a0, MPA_SCALE_FAC3 *sf a1, ULONG pos d0,
;                      ULONG slen1 d1, ULONG slen2 d2, ULONG mode d3, ULONG mask d4 )
; MPEG-1 scalefactors from the Huffman ring at bit position pos; returns the new
; position (not wrapped). mode 0: long blocks, the band groups 0-5, 6-10, 11-15,
; 16-20 whose bit in mask is set (scfsi / granule 0); 1: short; 2: mixed.
; A width of 0 reads nothing and gives 0, as HUFF_read_bits.
;------------------------------------------------------------------------------
_MPEG3A_scale1
               movem.l  d2-d7/a2,-(sp)
               move.l   d0,d7
               move.l   d2,d6                ; d6 = slen2, d1 = slen1
               tst.l    d3
               bne.s    .short
               move.l   d1,d3
               lea      SF_L(a1),a2
               moveq.l  #5,d5               ; sfb 0-5
               btst     #0,d4
               beq.s    .g1
               bsr.s    sf_run
.g1
               lea      SF_L+12(a1),a2
               moveq.l  #4,d5               ; 6-10
               btst     #1,d4
               beq.s    .g2
               bsr.s    sf_run
.g2
               move.l   d6,d3
               lea      SF_L+22(a1),a2
               moveq.l  #4,d5               ; 11-15
               btst     #2,d4
               beq.s    .g3
               bsr.s    sf_run
.g3
               lea      SF_L+32(a1),a2
               moveq.l  #4,d5               ; 16-20
               btst     #3,d4
               beq.s    .g4
               bsr.s    sf_run
.g4
               clr.w    SF_L+42(a1)          ; l[ 21 ], l[ 22 ]
               clr.w    SF_L+44(a1)
               bra.s    .done
.short
               lea      SF_S(a1),a2
               moveq.l  #5,d5               ; short: sfb 0-5 (slen1)
               cmp.l    #2,d3
               bne.s    .s1
               move.l   d1,d3                ; mixed: l[ 0..7 ], then sfb 3-5
               move.l   a2,-(sp)
               lea      SF_L(a1),a2
               moveq.l  #7,d5
               bsr.s    sf_run
               move.l   (sp)+,a2
               addq.l   #6,a2
               moveq.l  #2,d5
.s1
               move.l   d1,d3
               bsr.s    sf_runs
               move.l   d6,d3
               moveq.l  #5,d5               ; sfb 6-11 (slen2)
               bsr.s    sf_runs
               clr.w    (a2)                 ; s[ 0..2 ][ 12 ]
               clr.w    SF_ROW(a2)
               clr.w    2*SF_ROW(a2)
.done
               move.l   d7,d0
               movem.l  (sp)+,d2-d7/a2
               rts

; d5+1 fields of d3 bits (0: zeros) to (a2)+, d7 = bit position; uses d2
sf_run
               tst.l    d3
               beq.s    .z
.r
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,(a2)+
               dbra     d5,.r
               rts
.z
               clr.w    (a2)+
               dbra     d5,.z
               rts

; d5+1 short-block bands of d3 bits, windows 0-2 each: (a2), SF_ROW(a2),
; 2*SF_ROW(a2), then a2 += 2; uses d2
sf_runs
               tst.l    d3
               beq.s    .z
.r
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,(a2)
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,SF_ROW(a2)
               bfextu   (a0){d7:d3},d2
               add.l    d3,d7
               move.w   d2,2*SF_ROW(a2)
               addq.l   #2,a2
               dbra     d5,.r
               rts
.z
               clr.w    (a2)
               clr.w    SF_ROW(a2)
               clr.w    2*SF_ROW(a2)
               addq.l   #2,a2
               dbra     d5,.z
               rts

               section  .data,data
               cnop     0,8
ms_k           dc.w     -19196,-19196,-19196,-19196
               dc.w     0,0,0,0
