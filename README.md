# ApolloRadio

Internet radio for the Apollo 68080, on the Vampire V4 (ApolloOS) and the
V2 boards (V500, V600, V1200), with a MUI interface. It plays MP3 and AAC
streams (AAC-LC, HE-AAC, HE-AAC v2) with built-in decoders that have 68080
assembly kernels. It's an Amiga port of the RadioStreamer Android app: the same
Radio Browser station directory, search, favourites and recently played
list, redesigned as a desktop Amiga program rather than a touch UI.

## Features

- **Station directory** of the MP3 and AAC stations from
  [radio-browser.info](https://www.radio-browser.info). It's downloaded
  once in the background and cached in `PROGDIR:ApolloRadio.stations`.
  Use *Update* to refresh it.
- **Search** across name, country, language and genre tags, where every
  word must match. Typing more letters only narrows the previous results,
  so it stays instant.
- **Sorting** by popularity, name, country or bitrate, from the Sort
  gadget or by clicking a column title.
- **Favourites** and **Recently Played** (the last 30) pages. Both are
  stored in `ENVARC:ApolloRadio/`, and the last station played is ready
  to resume at the next start.
- **Now Playing panel**:
  - a hi-fi style LCD with the station, a scrolling song title (ICY
    metadata), stream details and a signal/buffer meter
  - a 20-band LED FFT spectrum analyser with peak caps, synchronised to
    what you actually hear
- **Audio** goes straight to the hardware, not through AHI: the SAGA *Arne*
  chip as 16-bit stereo DMA (channel 15) on the V4, or Paula channels 0 and 1
  as 8-bit stereo on the V2, which has no Arne. Streams are resampled to the exact
  hardware rate, so pitch is correct and the buffer never drifts.
- **HTTP and HTTPS streams** (AmiSSL), including redirects, `.pls`/`.m3u`
  playlists and automatic reconnects.
- **Virtual station list**: a custom MUI class that draws only the visible
  rows, so about 49,000 entries scroll and refilter instantly. Mouse wheel,
  cursor keys and Return all work.
- **ARexx port** `APOLLORADIO`; see below.

## Requirements

- An Apollo 68080: a Vampire V4 (16-bit SAGA Arne audio) or a V2 (V500,
  V600, V1200: 8-bit Paula audio on channels 0 and 1, resampled to 28.6 kHz).
  On the V2 the Amiga's "LED" audio filter is switched off while ApolloRadio
  runs; *Settings > Paula low-pass filter* adds an optional anti-alias filter
  (off by default).
- MUI 3.8 or newer; developed against MUI 5.
- A TCP/IP stack providing `bsdsocket.library` (AROSTCP, Roadshow and
  others).
- AmiSSL 5 for HTTPS stations. About 60% of the directory needs it; plain
  HTTP stations work without it.
- Optional: `openurl.library`, for the *Station site* button (the station's homepage from the directory).

MP3 (MPEG-1/2/2.5, Layers I-III, built-in MPEGDEC) and AAC stations are listed.
AAC is decoded by a built-in FAAD2 with 68080 FPU kernels: AAC-LC, HE-AAC and
HE-AAC v2, as ADTS streams (`audio/aac`, `audio/aacp`). On the V2, HE-AAC is
decoded at the core rate (downsampled SBR, 22.05/24 kHz), which Paula plays
anyway. MP4-wrapped, Ogg, Opus and FLAC streams are reported as unsupported.

## Using it

Double-click a station, or select it and press Return or *Play*.
*Favourite* toggles the selected station, or the playing one if nothing
is selected. Volume, sort order and the active page are remembered
between runs (`ENVARC:ApolloRadio/Settings`). To keep the window's
position and size, use MUI's snapshot gadget.

### ARexx

```
ADDRESS APOLLORADIO
'PLAY jazz'          /* first favourite, then directory station matching the name */
'PLAY http://...'    /* the directory station with exactly this stream URL */
'PLAY'               /* resume the current station */
'STOP'
'VOLUME 60'
'SEARCH norway rock' /* RESULT = number of matches */
'NOWPLAYING'         /* RESULT = "Station - Title" */
'FAVOURITE'
'UPDATE'             /* download the directory again */
'QUIT'
```

## Building

ApolloRadio cross-compiles with an m68k-amigaos GCC 6.5 (amiga-gcc, with the
MUI and NDK headers and libnix) and `vasmm68k_mot` for the decoder's 68080
assembly. The AmiSSL SDK headers it needs are bundled in `sdk/include`. If the
compiler lacks `SDI_hook.h` and `SDI_compiler.h`, point `AMIGAINC` at a
directory that has them; it is searched after the compiler's own headers.

The Makefile passes `-fbbb=abcfilmnprs0z` to disable two of bbb's passes. The
shift pass (`h`) miscompiles `ext.l`/`add.l` into `lsl.w` while the register is
still used as a 32-bit index, which hangs the MP3 decoder. Pass `e` drops the
`ext.l` after a `move.w` of a 16-bit value that is then used as a long, which
corrupts the MPEG-2/2.5 scalefactor reads.

The link needs `-m68080 -mhard-float` too (the Makefile has it), or libnix's
soft-float `libm` is linked: it returns doubles in d0/d1 while FAAD2, compiled
for the FPU, reads them from fp0.

```
make                    # ./ApolloRadio
make AMIGAINC=<dir>     # with extra headers (SDI_*.h) from <dir>
make clean
```

The FAAD2 kernels in `src/faad2/libfaad` are generated and checked in. To regenerate
them (Python 3, in that directory):

```
python3 gen_dct4_080.py --check -o sbr_dct-080.s
python3 gen_ps_080.py --check -o ps_dec-080.s
python3 fpu12.py sbr_dct-080.s sbr_dct-v12.s
python3 fpu12.py ps_dec-080.s ps_dec-v12.s
```

## Test switches

Environment variables read at start-up, for tracking down problems by
taking one part out at a time (`SetEnv NAME value`, then start ApolloRadio).
The LCD's third line names the active ones while playing.

| Variable | Effect |
|---|---|
| `APOLLORADIO_FILE=<path>` | Every *Play* plays this MP3 file (or AAC, if the name ends in `.aac`) in an endless loop, with no networking at all: the player never opens `bsdsocket.library` (it waits on timer.device instead), and no click reports or directory downloads are made. |
| `APOLLORADIO_AUDIO=NULL` | Decode and resample as usual, but touch no audio hardware; the playhead runs on the E-clock exactly as with Arne. |
| `APOLLORADIO_AUDIO=PAULA` / `ARNE` | Force Paula 8-bit or Arne output instead of choosing by board. |
| `APOLLORADIO_NOANIM=1` | No spectrum analyser and no scrolling title; the LCD still updates when the state or title changes. |
| `APOLLORADIO_DUMP=<path>` | For the first stream played, writes the bytes the decoder reads (MP3) or the ADTS frames given to FAAD2 (AAC) to `<path>.in` and the decoded PCM (16-bit big-endian stereo) to `<path>.pcm`. |

## Source layout

| File | Purpose |
|---|---|
| `src/main.c` | MUI application: window, actions, filtering, ARexx, settings |
| `src/widgets.c` | Custom MUI classes: LCD display, spectrum analyser, glyph buttons, virtual list, ticker, logo banner |
| `src/player.c` | Player process: HTTP(S) stream → ICY demux → ring buffer → MPEGDEC or FAAD2 |
| `src/aacdec.c` | FAAD2 wrapper for the player: ADTS sync, frame decode to 16-bit stereo, downsampled SBR on Paula |
| `src/faad2/` | FAAD2 2.11.4, reduced to the float ADTS decoder ApolloRadio builds. `sbr_dct-080.s` holds the SBR QMF analysis and synthesis (32 and 64 bands) in 68080 asm; it is generated by `gen_dct4_080.py` (from `sbr_dct.c`'s tables and `sbr_dct32_gen.txt`), which also checks it in a simulator. `ps_dec-080.s` is the all-pass chain of the parametric stereo decorrelator (`gen_ps_080.py`), `output-080.s` the 16-bit output. The asm uses fp0-fp7 and E8-E23 as FP registers, which needs SR bit 11 (set by the player). V4 cores from 12969 on have a new FPU encoding: the `-v12.s` files are the same kernels re-encoded for it by `fpu12.py`, chosen at run time |
| `src/mpegdec/` | MPEGDEC by Stephane Tavenard (integer build); `MPEGIMDA-080.s`/`MPEGSUBB-080.s` are AMMX IMDCT, DCT and window routines, `MPEGL3A-080.s` the Layer III front end (Huffman, requantiser, MS stereo). The player process sets SR bit 11 so the OS saves the AMMX/E-register state. V4 cores from 12969 on dropped the 64-bit AMMX set: there the decoder uses `MPEGIMDA-v12.s` (IMDCT on the 128-bit registers) and the MAC window, DCT and alias reduction in `MPEGSUBB-080.s`, chosen at run time by the core revision |
| `src/arne.c` | Audio output, no AHI: SAGA Arne 16-bit (V4) or Paula 8-bit (V2, by board ID); looping DMA ring, E-clock playhead, resampler |
| `src/net.c` | Non-blocking TCP/TLS/HTTP with per-process bsdsocket/AmiSSL bases |
| `src/dl.c` | Background directory download (streaming JSON parser), click reports |
| `src/stationdb.c` | Station records, binary cache, text library files, search and sort |
| `src/util.c` | Arena allocator, Latin-1 string helpers, UTF-8 transliteration |

The GUI, player and downloader each run in their own process. Library
bases for bsdsocket and AmiSSL are per task on AmigaOS, so each process
owns a `NetCtx` reached through `tc_UserData`, and the inline stubs
resolve their base through it (see `net.c`).

## Licence

ApolloRadio is free software, licensed under the GNU General Public License
version 3 or later; see `COPYING`. (Up to 1.0 it was LGPL 3; linking FAAD2, which
is GPL 2 or later, makes the program as a whole GPL 3.) The parts listed below
keep their own licences.

- `src/faad2/`: FAAD2, Copyright (C) 2003-2005 M. Bakker, Nero AG and the FAAD2
  contributors, under the GPL 2 or later (`src/faad2/COPYING`). Code from FAAD2
  is copyright (c) Nero AG, www.nero.com. The 68080 kernels and the other changes
  made for ApolloRadio are under the same licence.
- `src/mpegdec/`: MPEGDEC / MPEGALibrary, Copyright (C) 1997-1999 Stephane
  Tavenard, released by him under the LGPL 3 or later (`COPYING.LESSER`). The
  68080 versions of its assembly routines and the other changes made for
  ApolloRadio are under the same licence.
- `sdk/include/`: AmiSSL and OpenSSL headers, Copyright the AmiSSL Open Source
  Team and the OpenSSL Project Authors, under the Apache License 2.0; see
  `sdk/LICENSE`.
