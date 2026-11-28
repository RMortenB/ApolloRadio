/*
 * ApolloRadio - custom MUI classes:
 *   Lcd      : three-line "hi-fi display" with marquee scrolling and a
 *              signal-strength meter
 *   Spectrum : LED-style FFT spectrum analyser with peak caps
 *   Glyph    : button drawing a pixel-art glyph (play, stop, star, ...)
 *   Ticker   : timer input handler target that calls a C function
 *   Logo     : the APOLLO RADIO banner strip (RGB on RTG, grey on native)
 */
#ifndef APOLLORADIO_WIDGETS_H
#define APOLLORADIO_WIDGETS_H

#include <exec/types.h>
#include <intuition/classusr.h>

#define WTAG(n) (0xFED40000UL + (n))

/* Lcd */
#define MUIA_Lcd_Line1   WTAG(1)   /* STRPTR, station name */
#define MUIA_Lcd_Line2   WTAG(2)   /* STRPTR, scrolls when too long */
#define MUIA_Lcd_Line3   WTAG(3)   /* STRPTR, technical info */
#define MUIA_Lcd_State   WTAG(4)   /* LCDS_* */
#define MUIA_Lcd_Level   WTAG(5)   /* 0..100, -1 hides the meter */
#define MUIM_Lcd_Tick    WTAG(6)

enum { LCDS_STOP, LCDS_PLAY, LCDS_BUSY, LCDS_ERROR };

/* Spectrum */
#define MUIA_Spectrum_Source WTAG(20)  /* LONG (*)(WORD *buf, LONG n) */
#define MUIA_Spectrum_Rate   WTAG(21)  /* LONG (*)(void) */
#define MUIM_Spectrum_Tick   WTAG(22)

/* Glyph button */
#define MUIA_Glyph_Type  WTAG(40)
#define MUIA_Glyph_Lit   WTAG(41)      /* BOOL: draw in accent colour */
#define MUIA_Glyph_Label WTAG(42)      /* STRPTR, optional text */

enum { GLYPH_PLAY, GLYPH_STOP, GLYPH_STAR, GLYPH_STAR_EMPTY, GLYPH_HOME, GLYPH_REFRESH, GLYPH_CLEAR };

/* Ticker */
#define MUIA_Ticker_Func WTAG(60)      /* void (*)(void) */
#define MUIM_Ticker_Tick WTAG(61)

/* VList: virtual station list (only visible rows are rendered) */
#define MUIA_VList_Active      WTAG(80)   /* isg LONG, -1 = none */
#define MUIA_VList_DoubleClick WTAG(81)   /* ..g notify: row double-clicked / Return */
#define MUIA_VList_TitleClick  WTAG(82)   /* ..g notify: header column clicked */
#define MUIA_VList_Top         WTAG(83)   /* .sg LONG, first visible row */
#define MUIA_VList_SortColumn  WTAG(84)   /* .s. column showing the sort arrow */
#define MUIA_VList_EmptyText   WTAG(85)   /* .s. STRPTR shown when empty */
#define MUIA_VList_Count       WTAG(86)   /* ..g LONG */
#define MUIM_VList_SetItems    WTAG(87)   /* (Station **items, LONG count) - array not copied */
#define MUIM_VList_Refresh     WTAG(88)   /* redraw rows (favourite / playing marks) */

enum { VCOL_MARK, VCOL_NAME, VCOL_COUNTRY, VCOL_TAGS, VCOL_KBPS, VCOL_VOTES, VCOL_COUNT };

#define VROW_FAV     1
#define VROW_PLAYING 2

struct MUIP_VList_SetItems { ULONG MethodID; APTR items; LONG count; };

/* rowFlags(station) returns VROW_* bits. Returns the group containing the
 * list and its scrollbar; *list receives the list object itself. */
Object *VListNew(LONG (*rowFlags)(APTR station), const char *emptyText, Object **list);

BOOL widgets_init(void);
void widgets_cleanup(void);

Object *LcdObjectNew(void);
Object *SpectrumObjectNew(LONG (*source)(WORD *, LONG), LONG (*rate)(void));
Object *GlyphButtonNew(LONG type, const char *label, char key, const char *help);
Object *TickerObjectNew(void (*func)(void));
Object *LogoObjectNew(void);

#endif
