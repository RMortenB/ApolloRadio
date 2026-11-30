; output-080.s - 68080 float to 16-bit PCM for FAAD2's float build
; Part of ApolloRadio's build of FAAD2; GPL 2 or later, like FAAD2 (see COPYING).
;
; FAAD2's to_PCM_16bit clips in floating point (two fcmp/fbcc per sample, ~14 cycles
; each on the 68080) and rounds by adding +-0.5 and truncating. Here fmove.l rounds to
; nearest (differs only on exact .5 ties) and the clip is an integer compare that
; almost never branches.
;
; void pcm16_stereo_080(const float *l, const float *r, int16_t *out, int n)
;   out[2i] = clip(round(l[i])), out[2i+1] = clip(round(r[i])); n a multiple of 2
; void pcm16_mono_080(const float *in, int16_t *out, int n)
;   n a multiple of 2

               machine  68080
               fpu      1
               XDEF     _pcm16_stereo_080,_pcm16_mono_080
               section  .text,code

_pcm16_stereo_080:
               movem.l  d2-d4/a2,-(sp)
               movem.l  20(sp),a0-a2           ; l, r, out
               move.l   32(sp),d2              ; n
               move.l   #32767,d3
               move.l   #-32768,d4
               lsr.l    #1,d2
               subq.l   #1,d2
               bmi.b    .sdone
.sl:           fmove.s  (a0)+,fp0
               fmove.s  (a1)+,fp1
               fmove.l  fp0,d0
               fmove.s  (a0)+,fp0
               fmove.l  fp1,d1
               fmove.s  (a1)+,fp1
               cmp.l    d3,d0
               bgt.b    .sh0
.sb0:          cmp.l    d4,d0
               blt.b    .sl0
.sc0:          cmp.l    d3,d1
               bgt.b    .sh1
.sb1:          cmp.l    d4,d1
               blt.b    .sl1
.sc1:          move.w   d0,(a2)+
               move.w   d1,(a2)+
               fmove.l  fp0,d0
               fmove.l  fp1,d1
               cmp.l    d3,d0
               bgt.b    .sh2
.sb2:          cmp.l    d4,d0
               blt.b    .sl2
.sc2:          cmp.l    d3,d1
               bgt.b    .sh3
.sb3:          cmp.l    d4,d1
               blt.b    .sl3
.sc3:          move.w   d0,(a2)+
               move.w   d1,(a2)+
               subq.l   #1,d2
               bpl.b    .sl
.sdone:        movem.l  (sp)+,d2-d4/a2
               rts
.sh0:          move.l   d3,d0
               bra.b    .sc0
.sl0:          move.l   d4,d0
               bra.b    .sc0
.sh1:          move.l   d3,d1
               bra.b    .sc1
.sl1:          move.l   d4,d1
               bra.b    .sc1
.sh2:          move.l   d3,d0
               bra.b    .sc2
.sl2:          move.l   d4,d0
               bra.b    .sc2
.sh3:          move.l   d3,d1
               bra.b    .sc3
.sl3:          move.l   d4,d1
               bra.b    .sc3

_pcm16_mono_080:
               movem.l  d2-d4,-(sp)
               movem.l  16(sp),a0-a1           ; in, out
               move.l   24(sp),d2              ; n
               move.l   #32767,d3
               move.l   #-32768,d4
               lsr.l    #1,d2
               subq.l   #1,d2
               bmi.b    .mdone
.ml:           fmove.s  (a0)+,fp0
               fmove.s  (a0)+,fp1
               fmove.l  fp0,d0
               fmove.l  fp1,d1
               cmp.l    d3,d0
               bgt.b    .mh0
.mb0:          cmp.l    d4,d0
               blt.b    .ml0
.mc0:          cmp.l    d3,d1
               bgt.b    .mh1
.mb1:          cmp.l    d4,d1
               blt.b    .ml1
.mc1:          move.w   d0,(a1)+
               move.w   d1,(a1)+
               subq.l   #1,d2
               bpl.b    .ml
.mdone:        movem.l  (sp)+,d2-d4
               rts
.mh0:          move.l   d3,d0
               bra.b    .mc0
.ml0:          move.l   d4,d0
               bra.b    .mc0
.mh1:          move.l   d3,d1
               bra.b    .mc1
.ml1:          move.l   d4,d1
               bra.b    .mc1
