# ApolloRadio - internet radio for the Apollo 68080 (MUI)
#
#   make            build ./ApolloRadio
#   make clean

CC       = m68k-amigaos-gcc
# Headers the compiler may lack (SDI_hook.h, SDI_compiler.h): make AMIGAINC=<dir>
# adds a directory searched after the compiler's own.
# -fbbb=...: every bbb post-optimiser pass except 'h' (shift) and 'e'. In gcc 6.5
# the shift pass turns ext.l+add.l into lsl.w while the register is still used as
# a .l index, which hangs the MP3 decoder. Pass 'e' drops the ext.l after move.w
# of an INT16 that is then used as a long (MPEG3_decode_scale2: HUFF_read_bits( h,
# len ) got a stale upper half and broke MPEG-2/2.5 decoding).
BBB      = -fbbb=abcfilmnprs0z
CFLAGS   = -O2 -m68080 -mhard-float -noixemul -fomit-frame-pointer $(BBB) \
           -Wall -Wno-attributes -Wno-pointer-sign -Isdk/include $(if $(AMIGAINC),-idirafter $(AMIGAINC)) -MMD -MP
# MPEGDEC (Stephane Tavenard), integer build with 68080 asm routines
DECFLAGS = -O2 -m68080 -mhard-float -noixemul -fomit-frame-pointer $(BBB) -w -MMD -MP
DECASFLAGS = -quiet -devpac -m68080 -Fhunk
LDFLAGS  = -noixemul -s
LDLIBS   = -lmui -lamiga

SRCS     = src/main.c src/widgets.c src/player.c src/arne.c src/net.c \
           src/dl.c src/stationdb.c src/util.c
# Decoder link order. The 080's I-cache is direct-mapped: a 32 KB period on the
# V4, 16 KB on the V2. The asm files use .text/.data, so all decoder code is in
# ONE hunk and its distances modulo the period are fixed here instead of by
# LoadSeg (separate hunks varied 10.7-12.6% CPU from load to load on the V4).
# Cold code (init/teardown, short-block IMDCT) is in .text.cold and tables in
# .text.tab (MPA_COLD / MPA_TAB in defs.h, "section" in the asm); the linker puts
# both after every object's .text. So the order below only arranges the hot
# .text: Layer I/II and sin() (cold) first, then the hot objects back to back
# (frame loop, bitstream, synthesis, L3 front end, Huffman, IMDCT, MPEGDEC frame
# entry), mpegtab (tables).
DECORDER = mpeg1dec mpeg2dec mathstub \
           mpeg3dec bitstr mpegsub MPEGSUBB-080 MPEGL3A-080 mpegimdc huff MPEGIMDA-080 mpegdec \
           mpegtab
OBJDIR   = build/obj
OBJS     = $(SRCS:src/%.c=$(OBJDIR)/%.o) $(DECORDER:%=$(OBJDIR)/dec/%.o)
TARGET   = ApolloRadio

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

$(OBJDIR)/%.o: src/%.c | $(OBJDIR)/dec
	$(CC) $(CFLAGS) -c -o $@ $<

$(OBJDIR)/dec/%.o: src/mpegdec/%.c | $(OBJDIR)/dec
	$(CC) $(DECFLAGS) -c -o $@ $<

$(OBJDIR)/dec/%.o: src/mpegdec/%.s | $(OBJDIR)/dec
	vasmm68k_mot $(DECASFLAGS) -o $@ $<

$(OBJDIR)/dec:
	mkdir -p $@

clean:
	rm -rf $(OBJDIR) $(TARGET)

-include $(wildcard $(OBJDIR)/*.d $(OBJDIR)/dec/*.d)

.PHONY: all clean
