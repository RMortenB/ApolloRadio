# ApolloRadio

Internet radio for the Apollo 68080 (Vampire V4 / ApolloOS), with a MUI
interface. It's an Amiga port of the RadioStreamer Android app: the same
Radio Browser station directory, search, favourites and recently played
list, redesigned as a desktop Amiga program rather than a touch UI.

## Features

- **Station directory** of about 42,000 MP3 stations from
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
  rows, so 42,000 entries scroll and refilter instantly. Mouse wheel,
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

Only MP3 stations are listed, because the built-in decoder handles MP3 only
(MPEG-1/2/2.5, Layers I-III).
AAC and Ogg streams are reported as unsupported.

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

```
make                    # ./ApolloRadio
make AMIGAINC=<dir>     # with extra headers (SDI_*.h) from <dir>
make clean
```

## Test switches

Environment variables read at start-up, for tracking down problems by
taking one part out at a time (`SetEnv NAME value`, then start ApolloRadio).
The LCD's third line names the active ones while playing.

| Variable | Effect |
|---|---|
| `APOLLORADIO_FILE=<path>` | Every *Play* plays this MP3 file in an endless loop, with no networking at all: the player never opens `bsdsocket.library` (it waits on timer.device instead), and no click reports or directory downloads are made. |
| `APOLLORADIO_AUDIO=NULL` | Decode and resample as usual, but touch no audio hardware; the playhead runs on the E-clock exactly as with Arne. |
| `APOLLORADIO_AUDIO=PAULA` / `ARNE` | Force Paula 8-bit or Arne output instead of choosing by board. |
| `APOLLORADIO_NOANIM=1` | No spectrum analyser and no scrolling title; the LCD still updates when the state or title changes. |

## Source layout

| File | Purpose |
|---|---|
| `src/main.c` | MUI application: window, actions, filtering, ARexx, settings |
| `src/widgets.c` | Custom MUI classes: LCD display, spectrum analyser, glyph buttons, virtual list, ticker, logo banner |
| `src/player.c` | Player process: HTTP(S) stream → ICY demux → ring buffer → MPEGDEC |
| `src/mpegdec/` | MPEGDEC by Stephane Tavenard (integer build); `MPEGIMDA-080.s`/`MPEGSUBB-080.s` are AMMX IMDCT, DCT and window routines, `MPEGL3A-080.s` the Layer III front end (Huffman, requantiser, MS stereo). The player process sets SR bit 11 so the OS saves the AMMX/E-register state |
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

ApolloRadio is free software, licensed under the GNU Lesser General Public
License version 3 or later; see `COPYING.LESSER` (and `COPYING`, the GPL it
builds on).

- `src/mpegdec/`: MPEGDEC / MPEGALibrary, Copyright (C) 1997-1999 Stephane
  Tavenard, released by him under the LGPL 3 or later. The 68080 versions of
  its assembly routines and the other changes made for ApolloRadio are under
  the same licence.
- `sdk/include/`: AmiSSL and OpenSSL headers, Copyright the AmiSSL Open Source
  Team and the OpenSSL Project Authors, under the Apache License 2.0; see
  `sdk/LICENSE`.
