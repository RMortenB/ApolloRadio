/*
 * ApolloRadio - custom MUI classes (LCD display, spectrum analyser,
 * glyph buttons, ticker, banner logo).
 */
#include <proto/exec.h>
#include <exec/memory.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/utility.h>
#include <proto/muimaster.h>
#include <clib/alib_protos.h>
#include <libraries/mui.h>
#include <graphics/gfxmacros.h>
#include <SDI_hook.h>
#include <string.h>
#define __NOLIBBASE__
#include <proto/cybergraphics.h>
#undef __NOLIBBASE__
#include <cybergraphx/cybergraphics.h>

#include "widgets.h"
#include "util.h"
#include "stationdb.h"
#include "logo.h"
#include <libraries/keymap.h>
#include <stdio.h>

static struct MUI_CustomClass *lcdClass, *specClass, *glyphClass, *tickerClass, *logoClass;
static struct Library *CyberGfxBase;

/* ------------------------------------------------------------------ */
/* Shared helpers                                                     */
/* ------------------------------------------------------------------ */

#define RGB32(c) ((ULONG)(c) * 0x01010101UL)

static LONG pen_get(Object *obj, ULONG rgb)
{
    struct ColorMap *cm = _screen(obj)->ViewPort.ColorMap;
    return ObtainBestPen(cm, RGB32((rgb >> 16) & 0xFF), RGB32((rgb >> 8) & 0xFF), RGB32(rgb & 0xFF),
                         OBP_Precision, PRECISION_IMAGE, TAG_DONE);
}

static void pen_put(Object *obj, LONG *pen)
{
    if (*pen >= 0)
        ReleasePen(_screen(obj)->ViewPort.ColorMap, *pen);
    *pen = -1;
}

/* Colours of the logo and the spectrum. On RTG screens (cybergraphics, more
 * than 8 bits) they are drawn as RGB, without pens: pens are scarce there, and
 * the V2's driver draws pen colours with red and blue swapped.
 * On native screens (OCS/AGA, and 8-bit RTG) they get a grey pen instead,
 * which needs far fewer pens. */
typedef struct {
    ULONG rgb;          /* 0xRRGGBB, when pen < 0 and rgb is used */
    LONG pen;           /* native screens: the grey pen, -1 = none */
    BOOL direct;
} Col;

static BOOL screen_rtg(Object *obj)
{
    struct BitMap *bm = _screen(obj)->RastPort.BitMap;
    return CyberGfxBase && GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX) &&
           GetCyberMapAttr(bm, CYBRMATTR_DEPTH) > 8;
}

/* grey: 0..255, the shade used on native screens */
static void col_get(Object *obj, Col *c, BOOL rtg, ULONG rgb, ULONG grey)
{
    c->rgb = rgb;
    c->direct = rtg;
    c->pen = rtg ? -1 : pen_get(obj, grey * 0x010101UL);
}

static void col_put(Object *obj, Col *c)
{
    pen_put(obj, &c->pen);
    c->direct = FALSE;
}

/* RectFill in a Col; x1/y1 inclusive, no clipping (see fill()) */
static void col_rect(struct RastPort *rp, const Col *c, LONG x0, LONG y0, LONG x1, LONG y1)
{
    if (c->direct)
        FillPixelArray(rp, x0, y0, x1 - x0 + 1, y1 - y0 + 1, c->rgb);
    else if (c->pen >= 0) {
        SetAPen(rp, c->pen);
        RectFill(rp, x0, y0, x1, y1);
    }
}

typedef struct {
    struct BitMap *bm;
    struct RastPort rp;
    LONG w, h;
} OffBuf;

static BOOL off_ensure(OffBuf *o, Object *obj, LONG w, LONG h)
{
    struct BitMap *friend = _rp(obj)->BitMap;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (o->bm && o->w == w && o->h == h)
        return TRUE;
    if (o->bm) {
        WaitBlit();
        FreeBitMap(o->bm);
    }
    o->bm = AllocBitMap(w, h, GetBitMapAttr(friend, BMA_DEPTH), BMF_MINPLANES, friend);
    if (!o->bm)
        return FALSE;
    InitRastPort(&o->rp);
    o->rp.BitMap = o->bm;
    o->w = w;
    o->h = h;
    return TRUE;
}

static void off_free(OffBuf *o)
{
    if (o->bm) {
        WaitBlit();
        FreeBitMap(o->bm);
    }
    o->bm = NULL;
    o->w = o->h = 0;
}

/* Offscreen rastports have no layer and therefore no clipping: anything
 * drawn outside the bitmap would overwrite foreign memory. Every drawing
 * primitive below goes through these bounds checks. */
static BOOL rp_bounds(struct RastPort *rp, LONG *w, LONG *h)
{
    if (rp->Layer || !rp->BitMap)
        return FALSE;
    *w = GetBitMapAttr(rp->BitMap, BMA_WIDTH);
    *h = GetBitMapAttr(rp->BitMap, BMA_HEIGHT);
    return TRUE;
}

static void fill(struct RastPort *rp, LONG pen, LONG x0, LONG y0, LONG x1, LONG y1)
{
    LONG w, h;
    if (rp_bounds(rp, &w, &h)) {
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w - 1) x1 = w - 1;
        if (y1 > h - 1) y1 = h - 1;
    }
    if (x1 < x0 || y1 < y0)
        return;
    SetAPen(rp, pen);
    RectFill(rp, x0, y0, x1, y1);
}

static void col_fill(struct RastPort *rp, const Col *c, LONG x0, LONG y0, LONG x1, LONG y1)
{
    LONG w, h;
    if (rp_bounds(rp, &w, &h)) {
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w - 1) x1 = w - 1;
        if (y1 > h - 1) y1 = h - 1;
    }
    if (x1 < x0 || y1 < y0)
        return;
    col_rect(rp, c, x0, y0, x1, y1);
}

/* Fills a rectangle with alternating rows: bg on even rows, scan on odd
 * rows (odd = relative to the rastport, or flipped with phase 1). One
 * RectFill with an area pattern instead of one fill per scanline. */
static void fill_scan(struct RastPort *rp, LONG bg, LONG scan, LONG phase,
                      LONG x0, LONG y0, LONG x1, LONG y1)
{
    static UWORD patN[2] = { 0x0000, 0xFFFF }, patI[2] = { 0xFFFF, 0x0000 };
    LONG w, h;
    if (rp_bounds(rp, &w, &h)) {
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w - 1) x1 = w - 1;
        if (y1 > h - 1) y1 = h - 1;
    }
    if (x1 < x0 || y1 < y0)
        return;
    SetAPen(rp, scan);
    SetBPen(rp, bg);
    SetDrMd(rp, JAM2);
    SetAfPt(rp, phase ? patI : patN, 1);
    RectFill(rp, x0, y0, x1, y1);
    SetAfPt(rp, NULL, 0);
    SetDrMd(rp, JAM1);
}

/* Text at (x, y = top of the line), clipped to the bitmap. */
static void text_at(struct RastPort *rp, LONG x, LONG y, const char *s, LONG len)
{
    LONG w, h;
    if (len <= 0)
        return;
    if (rp_bounds(rp, &w, &h)) {
        if (x < 0 || y < 0 || y + rp->TxHeight > h)
            return;
        /* +2: algorithmic bold is a pixel wider than TextLength() says */
        while (len > 0 && x + TextLength(rp, (STRPTR)s, len) + 2 > w)
            len--;
        if (len <= 0)
            return;
    }
    Move(rp, x, y + rp->TxBaseline);
    Text(rp, (STRPTR)s, len);
}

/* ------------------------------------------------------------------ */
/* Pixel-art glyphs (11x11)                                           */
/* ------------------------------------------------------------------ */

static const char *const glyphs[][11] = {
    { /* play */
      "XX.........", "XXXX.......", "XXXXXX.....", "XXXXXXXX...", "XXXXXXXXXX.", "XXXXXXXXXXX",
      "XXXXXXXXXX.", "XXXXXXXX...", "XXXXXX.....", "XXXX.......", "XX........." },
    { /* stop */
      "...........", ".XXXXXXXXX.", ".XXXXXXXXX.", ".XXXXXXXXX.", ".XXXXXXXXX.", ".XXXXXXXXX.",
      ".XXXXXXXXX.", ".XXXXXXXXX.", ".XXXXXXXXX.", ".XXXXXXXXX.", "..........." },
    { /* star */
      ".....X.....", ".....X.....", "....XXX....", "XXXXXXXXXXX", ".XXXXXXXXX.", "..XXXXXXX..",
      "...XXXXX...", "..XXXXXXX..", "..XXX.XXX..", ".XXX...XXX.", ".X.......X." },
    { /* star outline */
      ".....X.....", ".....X.....", "....X.X....", "XXXXX.XXXXX", ".X.......X.", "..X.....X..",
      "...X...X...", "..X.....X..", "..X..X..X..", ".X..X.X..X.", ".XXX...XXX." },
    { /* home */
      ".....X.....", "....XXX....", "...XXXXX...", "..XXXXXXX..", ".XXXXXXXXX.", "XXXXXXXXXXX",
      ".XXX...XXX.", ".XXX...XXX.", ".XXX...XXX.", ".XXX...XXX.", ".XXXXXXXXX." },
    { /* refresh (circular arrow) */
      "...XXXXX.X.", "..XX...XXX.", ".XX....XXX.", ".X....XXXX.", "XX.........", "XX.........",
      "XX.........", ".X.......X.", ".XX.....XX.", "..XX...XX..", "...XXXXX..." },
    { /* clear (x) */
      "...........", ".XX.....XX.", "..XX...XX..", "...XX.XX...", "....XXX....", "....XXX....",
      "...XX.XX...", "..XX...XX..", ".XX.....XX.", "...........", "..........." },
};

static void draw_glyph(struct RastPort *rp, LONG type, LONG x, LONG y, LONG s, LONG pen)
{
    LONG r, c;
    for (r = 0; r < 11; r++) {
        const char *row = glyphs[type][r];
        for (c = 0; c < 11; c++) {
            LONG c0 = c;
            if (row[c] != 'X')
                continue;
            while (c + 1 < 11 && row[c + 1] == 'X')
                c++;
            fill(rp, pen, x + c0 * s, y + r * s, x + (c + 1) * s - 1, y + (r + 1) * s - 1);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Lcd class                                                          */
/* ------------------------------------------------------------------ */

#define LCD_PAD    6
#define MARQ_GAP   60
#define MARQ_PAUSE 60   /* ticks to rest at the start of the text */

struct LcdData {
    char line1[160];
    char line2[300];
    char line3[200];
    LONG state, level;
    LONG scroll, pause, anim;
    BOOL shown, marqDirty;
    LONG marqW;
    BOOL mqActive, scrollOnly;          /* marquee placement from the last full draw */
    LONG mqX, mqY, mqAvail, mqH;
    OffBuf back, marq;
    LONG penBg, penScan, penFg, penDim, penHi, penOff, penErr;
};

static LONG lcd_line_h(Object *obj)
{
    return _font(obj)->tf_YSize;
}

static void lcd_render_marquee(Object *obj, struct LcdData *d, LONG lineY)
{
    struct RastPort *rp;
    LONG len = str_len(d->line2), tw, h = lcd_line_h(obj);
    struct RastPort tmp;

    InitRastPort(&tmp);
    SetFont(&tmp, _font(obj));
    tw = TextLength(&tmp, (STRPTR)d->line2, len);
    d->marqW = tw + MARQ_GAP;
    if (!off_ensure(&d->marq, obj, d->marqW, h))
        return;
    rp = &d->marq.rp;
    SetFont(rp, _font(obj));
    /* scanlines in the same phase as the panel */
    fill_scan(rp, d->penBg, d->penScan, lineY & 1, 0, 0, d->marqW - 1, h - 1);
    SetAPen(rp, d->penFg);
    SetDrMd(rp, JAM1);
    text_at(rp, 0, 0, d->line2, len);
    /* a small diamond separates repetitions */
    fill(rp, d->penDim, tw + MARQ_GAP / 2 - 1, h / 2 - 1, tw + MARQ_GAP / 2 + 1, h / 2 + 1);
    d->marqDirty = FALSE;
}

/* Draws text clipped to maxW using TextFit. */
static void lcd_text(struct RastPort *rp, const char *s, LONG x, LONG y, LONG maxW)
{
    struct TextExtent te;
    LONG len = str_len(s), fit;
    if (maxW <= 0 || len == 0)
        return;
    fit = TextFit(rp, (STRPTR)s, len, &te, NULL, 1, maxW, 32767);
    text_at(rp, x, y, s, fit);
}

static void lcd_draw(Object *obj, struct LcdData *d)
{
    LONG w = _mwidth(obj), h = _mheight(obj), lh = lcd_line_h(obj), x0, avail, meterW;
    LONG y1, y2, y3, gs;
    struct RastPort *rp;

    if (!off_ensure(&d->back, obj, w, h))
        return;
    rp = &d->back.rp;
    SetFont(rp, _font(obj));
    SetDrMd(rp, JAM1);

    fill_scan(rp, d->penBg, d->penScan, 0, 0, 0, w - 1, h - 1);

    y1 = LCD_PAD;
    y2 = y1 + lh + 3;
    y3 = y2 + lh + 3;
    gs = lh >= 11 ? lh / 11 : 1;

    /* state glyph */
    {
        LONG gx = LCD_PAD, gy = y1 + (lh - 11 * gs) / 2;
        switch (d->state) {
        case LCDS_PLAY:
            draw_glyph(rp, GLYPH_PLAY, gx, gy, gs, d->penHi);
            break;
        case LCDS_BUSY: {
            LONG i;
            for (i = 0; i < 3; i++)
                fill(rp, i == (d->anim / 6) % 3 ? d->penHi : d->penOff,
                     gx + i * 4 * gs, gy + 4 * gs, gx + i * 4 * gs + 2 * gs, gy + 6 * gs);
            break;
        }
        case LCDS_ERROR:
            draw_glyph(rp, GLYPH_CLEAR, gx, gy, gs, d->penErr);
            break;
        default:
            draw_glyph(rp, GLYPH_STOP, gx, gy, gs, d->penOff);
            break;
        }
        x0 = gx + 11 * gs + 8;
    }

    /* signal meter: five rising bars, top right */
    meterW = 0;
    if (d->level >= 0) {
        LONG i, bw = gs * 3, bx, lit = (d->level + 19) / 20;
        meterW = 5 * (bw + gs) + 8;
        bx = w - LCD_PAD - 5 * (bw + gs);
        for (i = 0; i < 5; i++) {
            LONG bh = (lh * (i + 1)) / 5;
            fill(rp, i < lit ? d->penHi : d->penOff,
                 bx + i * (bw + gs), y1 + lh - bh, bx + i * (bw + gs) + bw - 1, y1 + lh - 1);
        }
    }

    avail = w - x0 - LCD_PAD;

    /* line 1: bold station name */
    SetAPen(rp, d->penFg);
    SetSoftStyle(rp, FSF_BOLD, AskSoftStyle(rp));
    lcd_text(rp, d->line1, x0, y1, avail - meterW);
    SetSoftStyle(rp, FS_NORMAL, AskSoftStyle(rp));

    /* line 2: marquee */
    d->mqActive = FALSE;
    if (y2 + lh <= h) {
        LONG tw = TextLength(rp, (STRPTR)d->line2, str_len(d->line2));
        if (tw <= avail) {
            SetAPen(rp, d->penFg);
            lcd_text(rp, d->line2, x0, y2, avail);
            /* fits: no marquee, so the tick has nothing to animate */
            d->scroll = 0;
            d->marqW = 0;
            d->marqDirty = FALSE;
            if (d->marq.bm)
                off_free(&d->marq);         /* may hold an older text */
        } else {
            if (d->marqDirty || !d->marq.bm)
                lcd_render_marquee(obj, d, y2);
            if (d->marq.bm) {
                LONG s = d->scroll % d->marqW, first = d->marqW - s;
                d->mqActive = TRUE;
                d->mqX = x0;
                d->mqY = y2;
                d->mqAvail = avail;
                d->mqH = lh;
                if (first > avail)
                    first = avail;
                BltBitMap(d->marq.bm, s, 0, d->back.bm, x0, y2, first, lh, 0xC0, 0xFF, NULL);
                if (first < avail)
                    BltBitMap(d->marq.bm, 0, 0, d->back.bm, x0 + first, y2, avail - first, lh, 0xC0, 0xFF, NULL);
            }
        }
    }

    /* line 3: dim technical info */
    if (y3 + lh <= h) {
        SetAPen(rp, d->penDim);
        lcd_text(rp, d->line3, x0, y3, avail);
    }

    BltBitMapRastPort(d->back.bm, 0, 0, _rp(obj), _mleft(obj), _mtop(obj), w, h, 0xC0);
}

/* A scroll step: blit just the marquee strip straight to the window. */
static void lcd_draw_scroll(Object *obj, struct LcdData *d)
{
    LONG s = d->scroll % d->marqW, first = d->marqW - s;
    LONG x = _mleft(obj) + d->mqX, y = _mtop(obj) + d->mqY;
    if (first > d->mqAvail)
        first = d->mqAvail;
    BltBitMapRastPort(d->marq.bm, s, 0, _rp(obj), x, y, first, d->mqH, 0xC0);
    if (first < d->mqAvail)
        BltBitMapRastPort(d->marq.bm, 0, 0, _rp(obj), x + first, y, d->mqAvail - first, d->mqH, 0xC0);
}

static void lcd_set_str(char *dst, LONG size, const char *src, BOOL *changed)
{
    if (!src)
        src = "";
    if (strcmp(dst, src) != 0) {
        str_copy(dst, src, size);
        *changed = TRUE;
    }
}

DISPATCHER(LcdDispatcher)
{
    struct LcdData *d;
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *o = (Object *)DoSuperMethodA(cl, obj, msg);
        if (o) {
            d = INST_DATA(cl, o);
            memset(d, 0, sizeof(*d));
            d->level = -1;
            d->penBg = d->penScan = d->penFg = d->penDim = d->penHi = d->penOff = d->penErr = -1;
        }
        return (IPTR)o;
    }
    case OM_SET: {
        struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList, *t;
        BOOL changed = FALSE;
        d = INST_DATA(cl, obj);
        while ((t = NextTagItem(&tags))) {
            switch (t->ti_Tag) {
            case MUIA_Lcd_Line1: lcd_set_str(d->line1, sizeof(d->line1), (char *)t->ti_Data, &changed); break;
            case MUIA_Lcd_Line2: {
                BOOL c2 = FALSE;
                lcd_set_str(d->line2, sizeof(d->line2), (char *)t->ti_Data, &c2);
                if (c2) {
                    d->marqDirty = TRUE;
                    d->scroll = 0;
                    d->pause = MARQ_PAUSE;
                    changed = TRUE;
                }
                break;
            }
            case MUIA_Lcd_Line3: lcd_set_str(d->line3, sizeof(d->line3), (char *)t->ti_Data, &changed); break;
            case MUIA_Lcd_State:
                if (d->state != (LONG)t->ti_Data) { d->state = t->ti_Data; changed = TRUE; }
                break;
            case MUIA_Lcd_Level:
                if (d->level != (LONG)t->ti_Data) { d->level = t->ti_Data; changed = TRUE; }
                break;
            }
        }
        if (changed && d->shown) {
            d->scrollOnly = FALSE;
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        }
        return DoSuperMethodA(cl, obj, msg);
    }
    case MUIM_Setup:
        if (!DoSuperMethodA(cl, obj, msg))
            return FALSE;
        d = INST_DATA(cl, obj);
        d->penBg = pen_get(obj, 0x0A1A22);
        d->penScan = pen_get(obj, 0x08141B);
        d->penFg = pen_get(obj, 0x7CF4FF);
        d->penDim = pen_get(obj, 0x3E9CB0);
        d->penHi = pen_get(obj, 0xB8FFFF);
        d->penOff = pen_get(obj, 0x1A3A46);
        d->penErr = pen_get(obj, 0xFF6050);
        d->marqDirty = TRUE;
        return TRUE;
    case MUIM_Cleanup:
        d = INST_DATA(cl, obj);
        off_free(&d->back);
        off_free(&d->marq);
        pen_put(obj, &d->penBg);
        pen_put(obj, &d->penScan);
        pen_put(obj, &d->penFg);
        pen_put(obj, &d->penDim);
        pen_put(obj, &d->penHi);
        pen_put(obj, &d->penOff);
        pen_put(obj, &d->penErr);
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_AskMinMax: {
        struct MUI_MinMax *mm;
        LONG lh;
        DoSuperMethodA(cl, obj, msg);
        mm = ((struct MUIP_AskMinMax *)msg)->MinMaxInfo;
        lh = _font(obj)->tf_YSize;
        mm->MinWidth += 160;
        mm->DefWidth += 320;
        mm->MaxWidth += MUI_MAXMAX;
        mm->MinHeight += 3 * lh + 6 + 2 * LCD_PAD;
        mm->DefHeight += 3 * lh + 6 + 2 * LCD_PAD;
        mm->MaxHeight += 3 * lh + 6 + 2 * LCD_PAD;
        return 0;
    }
    case MUIM_Show:
        d = INST_DATA(cl, obj);
        d->shown = TRUE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_Hide:
        d = INST_DATA(cl, obj);
        d->shown = FALSE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_Draw:
        DoSuperMethodA(cl, obj, msg);
        d = INST_DATA(cl, obj);
        if (((struct MUIP_Draw *)msg)->flags & MADF_DRAWOBJECT)
            lcd_draw(obj, d);
        else if (((struct MUIP_Draw *)msg)->flags & MADF_DRAWUPDATE) {
            if (d->scrollOnly && d->mqActive && d->marq.bm && !d->marqDirty && d->marqW > 0)
                lcd_draw_scroll(obj, d);
            else
                lcd_draw(obj, d);
        }
        d->scrollOnly = FALSE;
        return 0;
    case MUIM_Lcd_Tick: {
        BOOL redraw = FALSE, scrolled = FALSE;
        d = INST_DATA(cl, obj);
        if (!d->shown)
            return 0;
        d->anim++;
        if (d->state == LCDS_BUSY && (d->anim % 6) == 0)
            redraw = TRUE;
        if (d->marqW > 0 && d->marq.bm && !d->marqDirty) {
            if (d->pause > 0)
                d->pause--;
            else {
                d->scroll += 1;
                if (d->scroll >= d->marqW) {
                    d->scroll = 0;
                    d->pause = MARQ_PAUSE;
                }
                scrolled = TRUE;
            }
        } else if (d->marqDirty)
            redraw = TRUE;
        if (redraw || scrolled) {
            d->scrollOnly = !redraw;
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        }
        return 0;
    }
    }
    return DoSuperMethodA(cl, obj, msg);
}

Object *LcdObjectNew(void)
{
    return NewObject(lcdClass->mcc_Class, NULL,
                     MUIA_Frame, MUIV_Frame_Text,
                     MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                     TAG_DONE);
}

/* ------------------------------------------------------------------ */
/* Spectrum class                                                     */
/* ------------------------------------------------------------------ */

#define FFT_N     1024
#define FFT_LOG2  10
#define BANDS     20
#define NGRAD     10
#define SEG_H     3
#define SEG_GAP   1

#define FFT_M     (FFT_N / 2)       /* real input: one N/2-point complex FFT */

static float fftCos[FFT_N / 2], fftSin[FFT_N / 2], window[FFT_N];
static UWORD bitrev[FFT_M];
static BOOL fftReady;

/* sin() without libm: range-reduced Taylor series, only used at init */
static double my_sin(double x)
{
    const double PI = 3.14159265358979323846;
    double x2, term, sum;
    int i;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    x2 = x * x;
    term = x;
    sum = x;
    for (i = 1; i < 12; i++) {
        term *= -x2 / ((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}

static void fft_init(void)
{
    const double PI = 3.14159265358979323846;
    LONG i;
    if (fftReady)
        return;
    for (i = 0; i < FFT_N / 2; i++) {
        double a = -2.0 * PI * i / FFT_N;
        fftCos[i] = (float)my_sin(a + PI / 2);
        fftSin[i] = (float)my_sin(a);
    }
    for (i = 0; i < FFT_M; i++) {
        LONG r = 0, k, v = i;
        for (k = 0; k < FFT_LOG2 - 1; k++) {
            r = (r << 1) | (v & 1);
            v >>= 1;
        }
        bitrev[i] = (UWORD)r;
    }
    for (i = 0; i < FFT_N; i++)
        window[i] = (float)(0.5 - 0.5 * my_sin(2.0 * PI * i / (FFT_N - 1) + PI / 2));
    fftReady = TRUE;
}

/* Power spectrum of FFT_N windowed real samples, bins 0..FFT_M-1 into pw.
 * The even/odd samples form one FFT_M-point complex sequence; a split step
 * recovers the real-input spectrum. Half the work of a full complex FFT.
 * zr/zi: FFT_M scratch each. Returns FALSE for digital silence. */
static BOOL fft_power(const WORD *in, float *zr, float *zi, float *pw)
{
    LONG size, i, j;
    WORD any = 0;
    for (i = 0; i < FFT_M; i++) {
        LONG r = bitrev[i];
        WORD a = in[2 * i], b = in[2 * i + 1];
        any |= a | b;
        zr[r] = (float)a * window[2 * i];
        zi[r] = (float)b * window[2 * i + 1];
    }
    if (!any)
        return FALSE;
    /* stage 1 (twiddle 1) */
    for (i = 0; i < FFT_M; i += 2) {
        float ar = zr[i], ai = zi[i], br = zr[i + 1], bi = zi[i + 1];
        zr[i] = ar + br; zi[i] = ai + bi;
        zr[i + 1] = ar - br; zi[i + 1] = ai - bi;
    }
    /* stage 2 (twiddles 1 and -i) */
    for (i = 0; i < FFT_M; i += 4) {
        float ar = zr[i], ai = zi[i], br = zr[i + 2], bi = zi[i + 2];
        float cr = zr[i + 1], ci = zi[i + 1], dr = zi[i + 3], di = -zr[i + 3];
        zr[i] = ar + br; zi[i] = ai + bi;
        zr[i + 2] = ar - br; zi[i + 2] = ai - bi;
        zr[i + 1] = cr + dr; zi[i + 1] = ci + di;
        zr[i + 3] = cr - dr; zi[i + 3] = ci - di;
    }
    for (size = 8; size <= FFT_M; size <<= 1) {
        LONG half = size >> 1, step = FFT_N / size, k;
        for (i = 0; i < FFT_M; i += size)
            for (j = i, k = 0; j < i + half; j++, k += step) {
                float c = fftCos[k], s = fftSin[k];
                float tr = zr[j + half] * c - zi[j + half] * s;
                float ti = zr[j + half] * s + zi[j + half] * c;
                zr[j + half] = zr[j] - tr;
                zi[j + half] = zi[j] - ti;
                zr[j] += tr;
                zi[j] += ti;
            }
    }
    /* split: X[k] = E[k] + W^k O[k], E/O from Z[k] and conj Z[M-k] */
    pw[0] = (zr[0] + zi[0]) * (zr[0] + zi[0]);
    for (i = 1; i < FFT_M; i++) {
        float ar = zr[i], ai = zi[i], br = zr[FFT_M - i], bi = -zi[FFT_M - i];
        float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
        float or_ = 0.5f * (ai - bi), oi = -0.5f * (ar - br);
        float c = fftCos[i], s = fftSin[i];
        float xr = er + (or_ * c - oi * s), xi = ei + (or_ * s + oi * c);
        pw[i] = xr * xr + xi * xi;
    }
    return TRUE;
}

static float fast_log2(float x)
{
    union { float f; ULONG i; } u;
    float e, m;
    if (x <= 1e-20f)
        return -66.0f;
    u.f = x;
    e = (float)((LONG)((u.i >> 23) & 255) - 128);
    u.i = (u.i & 0x007FFFFF) | 0x3F800000;
    m = u.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

struct SpecData {
    LONG (*source)(WORD *, LONG);
    LONG (*rate)(void);
    float bar[BANDS], peak[BANDS];
    LONG hold[BANDS];
    WORD samples[FFT_N];
    float zr[FFT_M], zi[FFT_M], pw[FFT_M];
    BOOL shown, idle;
    OffBuf back;
    BOOL drawn;                         /* drawnLit/drawnPk match the window */
    LONG lw, lh, segs, bw, gap, x0;     /* layout of the last full draw */
    LONG drawnLit[BANDS], drawnPk[BANDS];
    Col led[NGRAD], bg, off, cap;           /* cap: the peak segment */
};

static const ULONG gradient[NGRAD] = {
    0x1FC84A, 0x3CD846, 0x5CE43E, 0x84EC34, 0xB4F02C,
    0xE0EC24, 0xF8D020, 0xF8A020, 0xF86A20, 0xF83A28
};

static void spec_analyse(struct SpecData *d)
{
    LONG n = d->source ? d->source(d->samples, FFT_N) : 0, b;
    LONG rate = d->rate ? d->rate() : 44100;
    BOOL silent = n < FFT_N;

    if (rate <= 0)
        rate = 44100;
    /* stopped or digital silence: skip the FFT, the bars just fall */
    if (!silent && !fft_power(d->samples, d->zr, d->zi, d->pw))
        silent = TRUE;
    for (b = 0; b < BANDS; b++) {
        float level = 0.0f;
        if (!silent) {
            /* log-spaced bands, 50 Hz .. 16 kHz */
            float f0 = 50.0f, ratio = 320.0f; /* 16000 / 50 */
            float lo = f0, hi = f0;
            LONG k, b0, b1;
            float mx = 0.0f, db;
            for (k = 0; k < b; k++)
                lo *= 1.3340f;        /* 320^(1/20) */
            hi = lo * 1.3340f;
            (void)ratio;
            b0 = (LONG)(lo * FFT_N / rate);
            b1 = (LONG)(hi * FFT_N / rate);
            if (b0 < 1) b0 = 1;
            if (b1 <= b0) b1 = b0 + 1;
            if (b1 > FFT_M) b1 = FFT_M;
            for (k = b0; k < b1; k++)
                if (d->pw[k] > mx)
                    mx = d->pw[k];
            /* power -> dB, full-scale sine ~ (32768 N/4)^2; tilt highs up a little */
            db = 3.0103f * fast_log2(mx / ((32768.0f * FFT_N / 4.0f) * (32768.0f * FFT_N / 4.0f))) + (float)b * 0.6f;
            level = (db + 54.0f) / 50.0f;
            if (level < 0.0f) level = 0.0f;
            if (level > 1.0f) level = 1.0f;
        }
        if (level > d->bar[b])
            d->bar[b] = level * 0.6f + d->bar[b] * 0.4f;
        else
            d->bar[b] = d->bar[b] * 0.84f - 0.004f;
        if (d->bar[b] < 0.0f)
            d->bar[b] = 0.0f;
        if (d->bar[b] >= d->peak[b]) {
            d->peak[b] = d->bar[b];
            d->hold[b] = 14;
        } else if (d->hold[b] > 0)
            d->hold[b]--;
        else {
            d->peak[b] -= 0.025f;
            if (d->peak[b] < 0.0f)
                d->peak[b] = 0.0f;
        }
    }
}

/* native screens: a grey ramp instead of green..red (luminance would put
 * the reds below the yellows) */
#define GREY_LED(i) (0x70 + (i) * (0xE8 - 0x70) / (NGRAD - 1))

static void spec_layout(Object *obj, struct SpecData *d)
{
    LONG w = _mwidth(obj), h = _mheight(obj), total;
    d->lw = w;
    d->lh = h;
    d->gap = 2;
    d->segs = (h - 4) / (SEG_H + SEG_GAP);
    if (d->segs < 2)
        d->segs = 2;
    d->bw = (w - 4 - (BANDS - 1) * d->gap) / BANDS;
    if (d->bw < 2) {
        d->gap = 1;
        d->bw = (w - 4 - (BANDS - 1)) / BANDS;
        if (d->bw < 1)
            d->bw = 1;
    }
    total = BANDS * d->bw + (BANDS - 1) * d->gap;
    d->x0 = (w - total) / 2;
}

static const Col *spec_seg_col(struct SpecData *d, LONG lit, LONG pk, LONG s)
{
    if (s < lit)
        return &d->led[(s * NGRAD) / d->segs];
    if (s == pk && pk > 0)
        return &d->cap;
    return &d->off;
}

static void spec_levels(struct SpecData *d, LONG b, LONG *lit, LONG *pk)
{
    *lit = (LONG)(d->bar[b] * d->segs + 0.5f);
    *pk = (LONG)(d->peak[b] * d->segs);
}

/* Full redraw through the offscreen buffer (refreshes, resizes). */
static void spec_draw(Object *obj, struct SpecData *d)
{
    LONG w = _mwidth(obj), h = _mheight(obj), b, x;
    struct RastPort *rp;

    d->drawn = FALSE;
    if (!off_ensure(&d->back, obj, w, h))
        return;
    spec_layout(obj, d);
    rp = &d->back.rp;
    col_fill(rp, &d->bg, 0, 0, w - 1, h - 1);

    for (b = 0, x = d->x0; b < BANDS; b++, x += d->bw + d->gap) {
        LONG lit, pk, s;
        spec_levels(d, b, &lit, &pk);
        for (s = 0; s < d->segs; s++) {
            LONG y1 = h - 2 - s * (SEG_H + SEG_GAP), y0 = y1 - SEG_H + 1;
            col_fill(rp, spec_seg_col(d, lit, pk, s), x, y0, x + d->bw - 1, y1);
        }
        d->drawnLit[b] = lit;
        d->drawnPk[b] = pk;
    }
    BltBitMapRastPort(d->back.bm, 0, 0, _rp(obj), _mleft(obj), _mtop(obj), w, h, 0xC0);
    d->drawn = TRUE;
}

/* Per-frame update: repaint only the segments whose colour changed,
 * straight into the window (layer-clipped). Usually a handful per frame
 * instead of all BANDS * segs. */
static void spec_update(Object *obj, struct SpecData *d)
{
    struct RastPort *rp = _rp(obj);
    LONG b, x, l = _mleft(obj), t = _mtop(obj);

    if (!d->drawn || d->lw != _mwidth(obj) || d->lh != _mheight(obj)) {
        spec_draw(obj, d);
        return;
    }
    for (b = 0, x = d->x0; b < BANDS; b++, x += d->bw + d->gap) {
        LONG lit, pk, s, oLit = d->drawnLit[b], oPk = d->drawnPk[b], lo, hi;
        spec_levels(d, b, &lit, &pk);
        if (lit == oLit && pk == oPk)
            continue;
        /* segments that can differ: between the old and new bar tops, plus both peaks */
        lo = lit < oLit ? lit : oLit;
        hi = lit > oLit ? lit : oLit;
        if (pk < lo) lo = pk;
        if (oPk < lo) lo = oPk;
        if (pk + 1 > hi) hi = pk + 1;
        if (oPk + 1 > hi) hi = oPk + 1;
        if (lo < 0) lo = 0;
        if (hi > d->segs) hi = d->segs;
        for (s = lo; s < hi; s++) {
            const Col *c = spec_seg_col(d, lit, pk, s);
            LONG y1, y0;
            if (c == spec_seg_col(d, oLit, oPk, s))
                continue;
            y1 = d->lh - 2 - s * (SEG_H + SEG_GAP);
            y0 = y1 - SEG_H + 1;
            col_rect(rp, c, l + x, t + y0, l + x + d->bw - 1, t + y1);
        }
        d->drawnLit[b] = lit;
        d->drawnPk[b] = pk;
    }
}

DISPATCHER(SpecDispatcher)
{
    struct SpecData *d;
    LONG i;
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *o = (Object *)DoSuperMethodA(cl, obj, msg);
        if (o) {
            struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList;
            d = INST_DATA(cl, o);
            memset(d, 0, sizeof(*d));
            d->source = (LONG (*)(WORD *, LONG))GetTagData(MUIA_Spectrum_Source, 0, tags);
            d->rate = (LONG (*)(void))GetTagData(MUIA_Spectrum_Rate, 0, tags);
            for (i = 0; i < NGRAD; i++)
                d->led[i].pen = -1;
            d->bg.pen = d->off.pen = d->cap.pen = -1;
        }
        return (IPTR)o;
    }
    case MUIM_Setup: {
        BOOL rtg;
        if (!DoSuperMethodA(cl, obj, msg))
            return FALSE;
        d = INST_DATA(cl, obj);
        rtg = screen_rtg(obj);
        for (i = 0; i < NGRAD; i++)
            col_get(obj, &d->led[i], rtg, gradient[i], GREY_LED(i));
        col_get(obj, &d->bg, rtg, 0x05080C, 0x08);
        col_get(obj, &d->off, rtg, 0x112016, 0x1C);
        col_get(obj, &d->cap, rtg, 0xE8F4FF, 0xFF);
        return TRUE;
    }
    case MUIM_Cleanup:
        d = INST_DATA(cl, obj);
        off_free(&d->back);
        for (i = 0; i < NGRAD; i++)
            col_put(obj, &d->led[i]);
        col_put(obj, &d->bg);
        col_put(obj, &d->off);
        col_put(obj, &d->cap);
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_AskMinMax: {
        struct MUI_MinMax *mm;
        DoSuperMethodA(cl, obj, msg);
        mm = ((struct MUIP_AskMinMax *)msg)->MinMaxInfo;
        mm->MinWidth += BANDS * 3;
        mm->DefWidth += BANDS * 9;
        mm->MaxWidth += BANDS * 16;
        mm->MinHeight += 24;
        mm->DefHeight += 40;
        mm->MaxHeight += MUI_MAXMAX;
        return 0;
    }
    case MUIM_Show:
        d = INST_DATA(cl, obj);
        d->shown = TRUE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_Hide:
        d = INST_DATA(cl, obj);
        d->shown = FALSE;
        d->drawn = FALSE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_Draw:
        DoSuperMethodA(cl, obj, msg);
        if (((struct MUIP_Draw *)msg)->flags & MADF_DRAWOBJECT)
            spec_draw(obj, INST_DATA(cl, obj));
        else if (((struct MUIP_Draw *)msg)->flags & MADF_DRAWUPDATE)
            spec_update(obj, INST_DATA(cl, obj));
        return 0;
    case MUIM_Spectrum_Tick: {
        BOOL any = FALSE;
        d = INST_DATA(cl, obj);
        if (!d->shown)
            return 0;
        spec_analyse(d);
        for (i = 0; i < BANDS; i++)
            if (d->bar[i] > 0.0f || d->peak[i] > 0.0f)
                any = TRUE;
        /* once everything has fallen to zero, stop redrawing */
        if (any || !d->idle)
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        d->idle = !any;
        return 0;
    }
    }
    return DoSuperMethodA(cl, obj, msg);
}

Object *SpectrumObjectNew(LONG (*source)(WORD *, LONG), LONG (*rate)(void))
{
    return NewObject(specClass->mcc_Class, NULL,
                     MUIA_Frame, MUIV_Frame_Text,
                     MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                     MUIA_Spectrum_Source, (ULONG)source,
                     MUIA_Spectrum_Rate, (ULONG)rate,
                     TAG_DONE);
}

/* ------------------------------------------------------------------ */
/* Glyph button                                                       */
/* ------------------------------------------------------------------ */

struct GlyphData {
    LONG type;
    BOOL lit;
    char label[48];
    LONG penAccent;
};

static LONG glyph_scale(Object *obj)
{
    LONG s = (_font(obj)->tf_YSize + 3) / 11;
    return s < 1 ? 1 : s;
}

DISPATCHER(GlyphDispatcher)
{
    struct GlyphData *d;
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *o = (Object *)DoSuperMethodA(cl, obj, msg);
        if (o) {
            struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList;
            d = INST_DATA(cl, o);
            memset(d, 0, sizeof(*d));
            d->type = GetTagData(MUIA_Glyph_Type, GLYPH_PLAY, tags);
            d->lit = GetTagData(MUIA_Glyph_Lit, FALSE, tags);
            str_copy(d->label, (char *)GetTagData(MUIA_Glyph_Label, 0, tags), sizeof(d->label));
            d->penAccent = -1;
        }
        return (IPTR)o;
    }
    case OM_SET: {
        struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList, *t;
        BOOL changed = FALSE;
        d = INST_DATA(cl, obj);
        while ((t = NextTagItem(&tags))) {
            if (t->ti_Tag == MUIA_Glyph_Type && d->type != (LONG)t->ti_Data) {
                d->type = t->ti_Data;
                changed = TRUE;
            } else if (t->ti_Tag == MUIA_Glyph_Lit && d->lit != (BOOL)t->ti_Data) {
                d->lit = t->ti_Data;
                changed = TRUE;
            }
        }
        if (changed)
            MUI_Redraw(obj, MADF_DRAWOBJECT);
        return DoSuperMethodA(cl, obj, msg);
    }
    case MUIM_Setup:
        if (!DoSuperMethodA(cl, obj, msg))
            return FALSE;
        d = INST_DATA(cl, obj);
        d->penAccent = pen_get(obj, 0xF0B820);
        return TRUE;
    case MUIM_Cleanup:
        d = INST_DATA(cl, obj);
        pen_put(obj, &d->penAccent);
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_AskMinMax: {
        struct MUI_MinMax *mm;
        LONG s, tw = 0, w, h;
        DoSuperMethodA(cl, obj, msg);
        d = INST_DATA(cl, obj);
        mm = ((struct MUIP_AskMinMax *)msg)->MinMaxInfo;
        s = glyph_scale(obj);
        if (d->label[0]) {
            struct RastPort tmp;
            InitRastPort(&tmp);
            SetFont(&tmp, _font(obj));
            tw = TextLength(&tmp, (STRPTR)d->label, str_len(d->label)) + 6;
        }
        w = 11 * s + 10 + tw;
        h = 11 * s + 4;
        if (h < _font(obj)->tf_YSize + 4)
            h = _font(obj)->tf_YSize + 4;
        mm->MinWidth += w;
        mm->DefWidth += w + 8;
        mm->MaxWidth += w + 40;
        mm->MinHeight += h;
        mm->DefHeight += h;
        mm->MaxHeight += h + 6;
        return 0;
    }
    case MUIM_Draw: {
        struct RastPort *rp;
        LONG s, gw, tw = 0, x, y, pen;
        IPTR sel = 0, dis = 0;
        DoSuperMethodA(cl, obj, msg);
        if (!(((struct MUIP_Draw *)msg)->flags & (MADF_DRAWOBJECT | MADF_DRAWUPDATE)))
            return 0;
        d = INST_DATA(cl, obj);
        GetAttr(MUIA_Selected, obj, &sel);
        GetAttr(MUIA_Disabled, obj, &dis);
        rp = _rp(obj);
        s = glyph_scale(obj);
        gw = 11 * s;
        SetFont(rp, _font(obj));
        if (d->label[0])
            tw = TextLength(rp, (STRPTR)d->label, str_len(d->label)) + 6;
        x = _mleft(obj) + (_mwidth(obj) - gw - tw) / 2;
        y = _mtop(obj) + (_mheight(obj) - gw) / 2;
        if (sel) {
            x++;
            y++;
        }
        pen = d->lit && d->penAccent >= 0 ? d->penAccent : _pens(obj)[MPEN_TEXT];
        if (dis)
            pen = _pens(obj)[MPEN_SHADOW];
        draw_glyph(rp, d->type, x, y, s, pen);
        if (d->label[0]) {
            SetAPen(rp, _pens(obj)[dis ? MPEN_SHADOW : MPEN_TEXT]);
            SetDrMd(rp, JAM1);
            Move(rp, x + gw + 6, _mtop(obj) + (_mheight(obj) - _font(obj)->tf_YSize) / 2 + rp->TxBaseline +
                                     (sel ? 1 : 0));
            Text(rp, (STRPTR)d->label, str_len(d->label));
        }
        return 0;
    }
    }
    return DoSuperMethodA(cl, obj, msg);
}

Object *GlyphButtonNew(LONG type, const char *label, char key, const char *help)
{
    return NewObject(glyphClass->mcc_Class, NULL,
                     MUIA_Frame, MUIV_Frame_Button,
                     MUIA_Background, MUII_ButtonBack,
                     MUIA_InputMode, MUIV_InputMode_RelVerify,
                     MUIA_CycleChain, 1,
                     MUIA_Font, MUIV_Font_Button,
                     MUIA_Glyph_Type, type,
                     MUIA_Glyph_Label, (ULONG)label,
                     key ? MUIA_ControlChar : TAG_IGNORE, key,
                     help ? MUIA_ShortHelp : TAG_IGNORE, (ULONG)help,
                     TAG_DONE);
}

/* ------------------------------------------------------------------ */
/* Ticker                                                             */
/* ------------------------------------------------------------------ */

struct TickerData {
    void (*func)(void);
};

DISPATCHER(TickerDispatcher)
{
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *o = (Object *)DoSuperMethodA(cl, obj, msg);
        if (o) {
            struct TickerData *d = INST_DATA(cl, o);
            d->func = (void (*)(void))GetTagData(MUIA_Ticker_Func, 0, ((struct opSet *)msg)->ops_AttrList);
        }
        return (IPTR)o;
    }
    case MUIM_Ticker_Tick: {
        struct TickerData *d = INST_DATA(cl, obj);
        if (d->func)
            d->func();
        return 0;
    }
    }
    return DoSuperMethodA(cl, obj, msg);
}

Object *TickerObjectNew(void (*func)(void))
{
    return NewObject(tickerClass->mcc_Class, NULL, MUIA_Ticker_Func, (ULONG)func, TAG_DONE);
}

/* ------------------------------------------------------------------ */
/* VList: virtual station list                                        */
/* ------------------------------------------------------------------ */

static struct MUI_CustomClass *vlistClass;

static const char *const vcolTitles[VCOL_COUNT] = { "", "Station", "Country", "Genre / tags", "kbps", "Votes" };

struct VListData {
    Station **items;
    LONG count, top, active, sortCol;
    LONG (*rowFlags)(APTR);
    char emptyText[160];
    Object *scroller;
    struct MUI_EventHandlerNode ehn;
    BOOL ehnAdded, isActive, shown;
    ULONG lastSecs, lastMicros;
    LONG lastClickRow, lastTitle;
    LONG colX[VCOL_COUNT + 1];
    LONG rowH, headH, visRows;
    OffBuf back;
    LONG penStripe, penPlay, penStar, penHead;
};

static void vl_layout(Object *obj, struct VListData *d)
{
    LONG w = _mwidth(obj), cw = _font(obj)->tf_XSize, kbps, fixedR, rest, x;
    d->rowH = _font(obj)->tf_YSize + 3;
    d->headH = _font(obj)->tf_YSize + 5;
    d->visRows = (_mheight(obj) - d->headH) / d->rowH;
    if (d->visRows < 1)
        d->visRows = 1;
    x = 0;
    d->colX[VCOL_MARK] = 0;
    x += d->rowH * 2 + 2;
    d->colX[VCOL_NAME] = x;
    kbps = cw * 6 + 12;                  /* 12: room for the sort triangle beside the title */
    fixedR = kbps + cw * 10;             /* kbps + votes */
    rest = w - x - fixedR;
    if (rest < 30)
        rest = 30;
    d->colX[VCOL_COUNTRY] = x + rest * 42 / 100;
    d->colX[VCOL_TAGS] = x + rest * 60 / 100;
    d->colX[VCOL_KBPS] = x + rest;
    d->colX[VCOL_VOTES] = d->colX[VCOL_KBPS] + kbps;
    d->colX[VCOL_COUNT] = w;
}

static void vl_update_scroller(struct VListData *d)
{
    if (!d->scroller)
        return;
    nnset(d->scroller, MUIA_Prop_Entries, d->count);
    nnset(d->scroller, MUIA_Prop_Visible, d->visRows);
    nnset(d->scroller, MUIA_Prop_First, d->top);
}

static void vl_clamp_top(struct VListData *d)
{
    LONG maxTop = d->count - d->visRows;
    if (maxTop < 0)
        maxTop = 0;
    if (d->top > maxTop)
        d->top = maxTop;
    if (d->top < 0)
        d->top = 0;
}

static void vl_cell(struct RastPort *rp, const char *s, LONG x0, LONG x1, LONG y, BOOL right)
{
    struct TextExtent te;
    LONG len = str_len(s), fit, avail = x1 - x0 - 8, tw;
    if (avail <= 0 || len == 0)
        return;
    fit = TextFit(rp, (STRPTR)s, len, &te, NULL, 1, avail, 32767);
    if (fit <= 0)
        return;
    tw = TextLength(rp, (STRPTR)s, fit);
    text_at(rp, right ? x1 - 4 - tw : x0 + 4, y, s, fit);
}

static void vl_draw(Object *obj, struct VListData *d)
{
    LONG w = _mwidth(obj), h = _mheight(obj), r, c, y;
    UWORD *pens = _pens(obj);
    struct RastPort *rp;
    LONG gs = d->rowH >= 13 ? 1 : 1;

    vl_layout(obj, d);
    vl_clamp_top(d);
    if (!off_ensure(&d->back, obj, w, h))
        return;
    rp = &d->back.rp;
    SetFont(rp, _font(obj));
    SetDrMd(rp, JAM1);

    /* header */
    fill(rp, d->penHead >= 0 ? d->penHead : pens[MPEN_HALFSHINE], 0, 0, w - 1, d->headH - 2);
    fill(rp, pens[MPEN_SHINE], 0, 0, w - 1, 0);
    fill(rp, pens[MPEN_SHADOW], 0, d->headH - 1, w - 1, d->headH - 1);
    for (c = 0; c < VCOL_COUNT; c++) {
        LONG x0 = d->colX[c], x1 = d->colX[c + 1];
        if (c > 0) {
            fill(rp, pens[MPEN_SHADOW], x0 - 1, 2, x0 - 1, d->headH - 3);
            fill(rp, pens[MPEN_SHINE], x0, 2, x0, d->headH - 3);
        }
        SetAPen(rp, pens[MPEN_TEXT]);
        SetSoftStyle(rp, FSF_BOLD, AskSoftStyle(rp));
        vl_cell(rp, vcolTitles[c], x0, c == d->sortCol ? x1 - 10 : x1, 2, c >= VCOL_KBPS && c != d->sortCol);
        SetSoftStyle(rp, FS_NORMAL, AskSoftStyle(rp));
        if (c == d->sortCol && x1 - x0 > 16) {
            /* small down-pointing triangle: sorted by this column */
            LONG ax = x1 - 10, ay = d->headH / 2 - 2, i;
            for (i = 0; i < 4; i++)
                fill(rp, pens[MPEN_TEXT], ax + i, ay + i, ax + 6 - i, ay + i);
        }
    }

    /* rows */
    y = d->headH;
    for (r = 0; r < d->visRows && y + d->rowH <= h; r++, y += d->rowH) {
        LONG idx = d->top + r, y1 = y + d->rowH - 1, tpen, flags = 0;
        Station *s;
        char buf[220];
        if (idx >= d->count) {
            fill(rp, pens[MPEN_BACKGROUND], 0, y, w - 1, y1);
            continue;
        }
        s = d->items[idx];
        if (d->rowFlags)
            flags = d->rowFlags(s);
        if (idx == d->active) {
            fill(rp, pens[MPEN_FILL], 0, y, w - 1, y1);
            tpen = pens[MPEN_SHINE];
        } else {
            fill(rp, (idx & 1) && d->penStripe >= 0 ? d->penStripe : pens[MPEN_BACKGROUND], 0, y, w - 1, y1);
            tpen = pens[MPEN_TEXT];
        }
        /* marks: star for favourites, triangle for the station on air */
        {
            LONG gy = y + (d->rowH - 11 * gs) / 2;
            if (flags & VROW_FAV)
                draw_glyph(rp, GLYPH_STAR, 3, gy, gs, d->penStar >= 0 ? d->penStar : tpen);
            if (flags & VROW_PLAYING)
                draw_glyph(rp, GLYPH_PLAY, 3 + d->rowH, gy, gs,
                           idx == d->active ? tpen : (d->penPlay >= 0 ? d->penPlay : tpen));
        }
        SetAPen(rp, (flags & VROW_PLAYING) && idx != d->active && d->penPlay >= 0 ? d->penPlay : tpen);
        if (flags & VROW_PLAYING)
            SetSoftStyle(rp, FSF_BOLD, AskSoftStyle(rp));
        vl_cell(rp, ST_NAME(s), d->colX[VCOL_NAME], d->colX[VCOL_COUNTRY], y + 1, FALSE);
        SetSoftStyle(rp, FS_NORMAL, AskSoftStyle(rp));
        SetAPen(rp, tpen);
        vl_cell(rp, db_country_short(ST_COUNTRY(s)), d->colX[VCOL_COUNTRY], d->colX[VCOL_TAGS], y + 1, FALSE);
        db_format_tags(buf, sizeof(buf), ST_TAGS(s));
        vl_cell(rp, buf, d->colX[VCOL_TAGS], d->colX[VCOL_KBPS], y + 1, FALSE);
        if (s->bitrate > 0)
            sprintf(buf, "%ld", (long)s->bitrate);
        else
            str_copy(buf, "-", sizeof(buf));
        vl_cell(rp, buf, d->colX[VCOL_KBPS], d->colX[VCOL_VOTES], y + 1, TRUE);
        fmt_thousands(buf, s->votes);
        vl_cell(rp, buf, d->colX[VCOL_VOTES], d->colX[VCOL_COUNT], y + 1, TRUE);
    }

    if (y < h)
        fill(rp, pens[MPEN_BACKGROUND], 0, y, w - 1, h - 1);   /* below the last full row */

    if (d->count == 0 && d->emptyText[0]) {
        LONG tw = TextLength(rp, (STRPTR)d->emptyText, str_len(d->emptyText));
        SetAPen(rp, pens[MPEN_HALFSHADOW]);
        vl_cell(rp, d->emptyText, tw < w ? (w - tw) / 2 - 4 : 0, w, d->headH + d->rowH * 2, FALSE);
    }

    BltBitMapRastPort(d->back.bm, 0, 0, _rp(obj), _mleft(obj), _mtop(obj), w, h, 0xC0);
}

static void vl_set_active(Object *obj, struct VListData *d, LONG row, BOOL notify)
{
    if (row >= d->count)
        row = d->count - 1;
    if (row < -1)
        row = -1;
    if (row >= 0) {
        if (row < d->top)
            d->top = row;
        else if (row >= d->top + d->visRows)
            d->top = row - d->visRows + 1;
        vl_clamp_top(d);
        vl_update_scroller(d);
    }
    if (row != d->active) {
        d->active = row;
        if (notify)
            set(obj, MUIA_VList_Active, row);   /* re-enters OM_SET: triggers notifications */
    }
    MUI_Redraw(obj, MADF_DRAWUPDATE);
}

static void vl_scroll(Object *obj, struct VListData *d, LONG delta)
{
    LONG old = d->top;
    d->top += delta;
    vl_clamp_top(d);
    if (d->top != old) {
        vl_update_scroller(d);
        MUI_Redraw(obj, MADF_DRAWUPDATE);
    }
}

DISPATCHER(VListDispatcher)
{
    struct VListData *d;
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *o = (Object *)DoSuperMethodA(cl, obj, msg);
        if (o) {
            struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList;
            d = INST_DATA(cl, o);
            memset(d, 0, sizeof(*d));
            d->active = -1;
            d->sortCol = VCOL_VOTES;
            d->lastClickRow = -1;
            d->rowFlags = (LONG (*)(APTR))GetTagData(MUIA_UserData, 0, tags);
            str_copy(d->emptyText, (char *)GetTagData(MUIA_VList_EmptyText, 0, tags), sizeof(d->emptyText));
            d->penStripe = d->penPlay = d->penStar = d->penHead = -1;
        }
        return (IPTR)o;
    }
    case OM_GET: {
        struct opGet *g = (struct opGet *)msg;
        d = INST_DATA(cl, obj);
        switch (g->opg_AttrID) {
        case MUIA_VList_Active: *g->opg_Storage = d->active; return TRUE;
        case MUIA_VList_Top: *g->opg_Storage = d->top; return TRUE;
        case MUIA_VList_Count: *g->opg_Storage = d->count; return TRUE;
        case MUIA_VList_DoubleClick: *g->opg_Storage = TRUE; return TRUE;
        case MUIA_VList_TitleClick: *g->opg_Storage = d->lastTitle; return TRUE;
        }
        break;
    }
    case OM_SET: {
        struct TagItem *tags = ((struct opSet *)msg)->ops_AttrList, *t;
        BOOL redraw = FALSE;
        d = INST_DATA(cl, obj);
        while ((t = NextTagItem(&tags))) {
            switch (t->ti_Tag) {
            case MUIA_VList_Top:
                if (d->top != (LONG)t->ti_Data) {
                    d->top = t->ti_Data;
                    vl_clamp_top(d);
                    redraw = TRUE;
                }
                break;
            case MUIA_VList_Active:
                if (d->active != (LONG)t->ti_Data) {
                    d->active = t->ti_Data;
                    redraw = TRUE;
                }
                break;
            case MUIA_VList_SortColumn:
                if (d->sortCol != (LONG)t->ti_Data) {
                    d->sortCol = t->ti_Data;
                    redraw = TRUE;
                }
                break;
            case MUIA_VList_EmptyText:
                str_copy(d->emptyText, (char *)t->ti_Data, sizeof(d->emptyText));
                redraw = TRUE;
                break;
            case MUIA_UserData + 1: /* private: scroller hookup */
                d->scroller = (Object *)t->ti_Data;
                break;
            }
        }
        if (redraw && d->shown)
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        break; /* let the superclass see the tags too (notifications) */
    }
    case MUIM_VList_SetItems: {
        struct MUIP_VList_SetItems *m = (struct MUIP_VList_SetItems *)msg;
        d = INST_DATA(cl, obj);
        d->items = (Station **)m->items;
        d->count = m->items ? m->count : 0;
        d->top = 0;
        d->lastClickRow = -1;
        if (d->active != -1)
            set(obj, MUIA_VList_Active, -1);
        vl_update_scroller(d);
        if (d->shown)
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        return 0;
    }
    case MUIM_VList_Refresh:
        d = INST_DATA(cl, obj);
        if (d->shown)
            MUI_Redraw(obj, MADF_DRAWUPDATE);
        return 0;
    case MUIM_Setup: {
        ULONG rgb[3];
        if (!DoSuperMethodA(cl, obj, msg))
            return FALSE;
        d = INST_DATA(cl, obj);
        /* stripe: the background pen, a touch darker */
        GetRGB32(_screen(obj)->ViewPort.ColorMap, _pens(obj)[MPEN_BACKGROUND], 1, rgb);
        d->penStripe = pen_get(obj, (((rgb[0] >> 24) * 88 / 100) << 16) | (((rgb[1] >> 24) * 88 / 100) << 8) |
                                        ((rgb[2] >> 24) * 88 / 100));
        GetRGB32(_screen(obj)->ViewPort.ColorMap, _pens(obj)[MPEN_HALFSHINE], 1, rgb);
        d->penHead = pen_get(obj, ((rgb[0] >> 24) << 16) | ((rgb[1] >> 24) << 8) | (rgb[2] >> 24));
        d->penPlay = pen_get(obj, 0x0A6E8A);
        d->penStar = pen_get(obj, 0xE8A810);
        d->ehn.ehn_Priority = 0;
        d->ehn.ehn_Flags = 0;
        d->ehn.ehn_Object = obj;
        d->ehn.ehn_Class = cl;
        d->ehn.ehn_Events = IDCMP_MOUSEBUTTONS | IDCMP_RAWKEY;
        DoMethod(_win(obj), MUIM_Window_AddEventHandler, &d->ehn);
        d->ehnAdded = TRUE;
        return TRUE;
    }
    case MUIM_Cleanup:
        d = INST_DATA(cl, obj);
        if (d->ehnAdded) {
            DoMethod(_win(obj), MUIM_Window_RemEventHandler, &d->ehn);
            d->ehnAdded = FALSE;
        }
        off_free(&d->back);
        pen_put(obj, &d->penStripe);
        pen_put(obj, &d->penPlay);
        pen_put(obj, &d->penStar);
        pen_put(obj, &d->penHead);
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_AskMinMax: {
        struct MUI_MinMax *mm;
        LONG fh;
        DoSuperMethodA(cl, obj, msg);
        mm = ((struct MUIP_AskMinMax *)msg)->MinMaxInfo;
        fh = _font(obj)->tf_YSize;
        mm->MinWidth += 200;
        mm->DefWidth += 500;
        mm->MaxWidth += MUI_MAXMAX;
        mm->MinHeight += (fh + 5) + (fh + 3) * 3;
        mm->DefHeight += (fh + 5) + (fh + 3) * 12;
        mm->MaxHeight += MUI_MAXMAX;
        return 0;
    }
    case MUIM_Show:
        DoSuperMethodA(cl, obj, msg);
        d = INST_DATA(cl, obj);
        d->shown = TRUE;
        vl_layout(obj, d);
        vl_clamp_top(d);
        vl_update_scroller(d);
        return TRUE;
    case MUIM_Hide:
        d = INST_DATA(cl, obj);
        d->shown = FALSE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_Draw:
        DoSuperMethodA(cl, obj, msg);
        if (((struct MUIP_Draw *)msg)->flags & (MADF_DRAWOBJECT | MADF_DRAWUPDATE))
            vl_draw(obj, INST_DATA(cl, obj));
        return 0;
    case MUIM_GoActive:
        d = INST_DATA(cl, obj);
        d->isActive = TRUE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_GoInactive:
        d = INST_DATA(cl, obj);
        d->isActive = FALSE;
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_HandleEvent: {
        struct MUIP_HandleEvent *m = (struct MUIP_HandleEvent *)msg;
        struct IntuiMessage *im = m->imsg;
        d = INST_DATA(cl, obj);
        if (!d->shown)
            return 0;
        if (im) {
            LONG mx = im->MouseX - _mleft(obj), my = im->MouseY - _mtop(obj);
            BOOL inside = mx >= 0 && my >= 0 && mx < _mwidth(obj) && my < _mheight(obj);
            if (im->Class == IDCMP_RAWKEY && inside &&
                (im->Code == RAWKEY_WHEEL_UP || im->Code == RAWKEY_WHEEL_DOWN)) {
                vl_scroll(obj, d, im->Code == RAWKEY_WHEEL_UP ? -3 : 3);
                return MUI_EventHandlerRC_Eat;
            }
            if (im->Class == IDCMP_MOUSEBUTTONS && im->Code == SELECTDOWN && inside) {
                if (my < d->headH) {
                    LONG c;
                    for (c = VCOL_NAME; c < VCOL_COUNT; c++)
                        if (mx >= d->colX[c] && mx < d->colX[c + 1]) {
                            d->lastTitle = c;
                            set(obj, MUIA_VList_TitleClick, c);
                        }
                } else {
                    LONG row = d->top + (my - d->headH) / d->rowH;
                    if (row < d->count) {
                        BOOL dbl = row == d->lastClickRow &&
                                   DoubleClick(d->lastSecs, d->lastMicros, im->Seconds, im->Micros);
                        vl_set_active(obj, d, row, TRUE);
                        d->lastClickRow = dbl ? -1 : row;
                        d->lastSecs = im->Seconds;
                        d->lastMicros = im->Micros;
                        if (dbl)
                            set(obj, MUIA_VList_DoubleClick, TRUE);
                    }
                }
                set(_win(obj), MUIA_Window_ActiveObject, (ULONG)obj);
                return MUI_EventHandlerRC_Eat;
            }
        }
        if (d->isActive && m->muikey != MUIKEY_NONE) {
            LONG cur = d->active;
            switch (m->muikey) {
            case MUIKEY_UP: vl_set_active(obj, d, cur < 0 ? d->top : cur - 1, TRUE); return MUI_EventHandlerRC_Eat;
            case MUIKEY_DOWN: vl_set_active(obj, d, cur < 0 ? d->top : cur + 1, TRUE); return MUI_EventHandlerRC_Eat;
            case MUIKEY_PAGEUP: vl_set_active(obj, d, (cur < 0 ? d->top : cur) - d->visRows + 1, TRUE); return MUI_EventHandlerRC_Eat;
            case MUIKEY_PAGEDOWN: vl_set_active(obj, d, (cur < 0 ? d->top : cur) + d->visRows - 1, TRUE); return MUI_EventHandlerRC_Eat;
            case MUIKEY_TOP: vl_set_active(obj, d, 0, TRUE); return MUI_EventHandlerRC_Eat;
            case MUIKEY_BOTTOM: vl_set_active(obj, d, d->count - 1, TRUE); return MUI_EventHandlerRC_Eat;
            case MUIKEY_PRESS:
                if (d->active >= 0)
                    set(obj, MUIA_VList_DoubleClick, TRUE);
                return MUI_EventHandlerRC_Eat;
            }
        }
        return 0;
    }
    }
    return DoSuperMethodA(cl, obj, msg);
}

Object *VListNew(LONG (*rowFlags)(APTR station), const char *emptyText, Object **listOut)
{
    Object *list, *sb, *grp;
    list = NewObject(vlistClass->mcc_Class, NULL,
                     MUIA_Frame, MUIV_Frame_InputList,
                     MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                     MUIA_CycleChain, 1,
                     MUIA_UserData, (ULONG)rowFlags,
                     MUIA_VList_EmptyText, (ULONG)emptyText,
                     MUIA_ShortHelp, (ULONG)"Double-click a station (or press Return) to play it.\nClick a column title to sort.",
                     TAG_DONE);
    sb = MUI_NewObject((STRPTR)MUIC_Scrollbar, TAG_DONE);
    if (!list || !sb) {
        if (list) MUI_DisposeObject(list);
        if (sb) MUI_DisposeObject(sb);
        return NULL;
    }
    set(list, MUIA_UserData + 1, (ULONG)sb);
    grp = MUI_NewObject((STRPTR)MUIC_Group,
                        MUIA_Group_Horiz, TRUE,
                        MUIA_Group_Spacing, 0,
                        MUIA_Group_Child, (ULONG)list,
                        MUIA_Group_Child, (ULONG)sb,
                        TAG_DONE);
    if (!grp)
        return NULL;
    DoMethod(sb, MUIM_Notify, MUIA_Prop_First, MUIV_EveryTime, list, 3, MUIM_Set, MUIA_VList_Top, MUIV_TriggerValue);
    *listOut = list;
    return grp;
}

/* ------------------------------------------------------------------ */
/* Logo: the APOLLO RADIO banner across the top of the window         */
/* ------------------------------------------------------------------ */

/* The whole strip, centred image included: an MUI background would be a pen
 * and so not match the image on RTG. RTG screens get the 256 colour image
 * through WriteLUTPixelArray, native screens 16 grey pens. */
#define LOGO_GREYS 16
#define LOGO_MOD   ((LOGO_WIDTH + 15) & ~15)    /* WritePixelArray8 rows */

struct LogoData {
    UBYTE *pix;                         /* chunky: palette entries, or pens */
    BOOL rtg;
    Col bg;                             /* RTG: the strip */
    LONG bgPen;                         /* native: the strip, one of grey[] */
    LONG grey[LOGO_GREYS];
};

static ULONG logo_level(ULONG xrgb)
{
    ULONG lum = (((xrgb >> 16) & 255) * 299 + ((xrgb >> 8) & 255) * 587 + (xrgb & 255) * 114) / 1000;
    return lum * (LOGO_GREYS - 1) / 255;
}

static void logo_unpack(UBYTE *dst)
{
    const UBYTE *p = logo_rle, *end = logo_rle + sizeof(logo_rle);
    LONG y;
    for (y = 0; y < LOGO_HEIGHT; y++) {
        UBYTE *d = dst + y * LOGO_MOD, *e = d + LOGO_WIDTH;
        while (d < e && p < end) {
            BYTE n = (BYTE)*p++;
            if (n >= 0) {
                LONG k = n + 1;
                while (k-- && d < e && p < end)
                    *d++ = *p++;
            } else if (n != -128) {
                LONG k = 1 - n;
                UBYTE v = *p++;
                while (k-- && d < e)
                    *d++ = v;
            }
        }
    }
}

static BOOL logo_setup(Object *obj, struct LogoData *d)
{
    LONG i;
    UBYTE map[256];

    d->rtg = screen_rtg(obj);
    if (!(d->pix = AllocVec(LOGO_MOD * LOGO_HEIGHT, MEMF_ANY | MEMF_CLEAR)))
        return FALSE;
    logo_unpack(d->pix);
    if (d->rtg) {
        col_get(obj, &d->bg, TRUE, logo_palette[LOGO_BG], 0);
        return TRUE;
    }
    /* native: one grey pen per level the image uses */
    for (i = 0; i < 256; i++) {
        ULONG lv = logo_level(logo_palette[i]);
        if (d->grey[lv] < 0)
            d->grey[lv] = pen_get(obj, (lv * 255 / (LOGO_GREYS - 1)) * 0x010101UL);
        map[i] = d->grey[lv] >= 0 ? (UBYTE)d->grey[lv] : 0;
    }
    for (i = 0; i < LOGO_MOD * LOGO_HEIGHT; i++)
        d->pix[i] = map[d->pix[i]];
    d->bgPen = map[LOGO_BG];
    return TRUE;
}

static void logo_cleanup(Object *obj, struct LogoData *d)
{
    LONG i;
    for (i = 0; i < LOGO_GREYS; i++)
        pen_put(obj, &d->grey[i]);
    col_put(obj, &d->bg);
    if (d->pix)
        FreeVec(d->pix);
    d->pix = NULL;
}

static void logo_draw(Object *obj, struct LogoData *d)
{
    struct RastPort *rp = _rp(obj);
    LONG l = _mleft(obj), t = _mtop(obj), w = _mwidth(obj), x = l + (w - LOGO_WIDTH) / 2;

    if (!d->pix)
        return;
    if (d->rtg) {
        if (x > l)
            col_rect(rp, &d->bg, l, t, x - 1, t + LOGO_HEIGHT - 1);
        if (x + LOGO_WIDTH < l + w)
            col_rect(rp, &d->bg, x + LOGO_WIDTH, t, l + w - 1, t + LOGO_HEIGHT - 1);
        WriteLUTPixelArray(d->pix, 0, 0, LOGO_MOD, rp, (APTR)logo_palette,
                           x, t, LOGO_WIDTH, LOGO_HEIGHT, CTABFMT_XRGB8);
    } else {
        struct RastPort tmp = *rp;
        struct BitMap *bm = AllocBitMap(LOGO_MOD, 1, GetBitMapAttr(rp->BitMap, BMA_DEPTH), 0, rp->BitMap);
        SetAPen(rp, d->bgPen);
        if (x > l)
            RectFill(rp, l, t, x - 1, t + LOGO_HEIGHT - 1);
        if (x + LOGO_WIDTH < l + w)
            RectFill(rp, x + LOGO_WIDTH, t, l + w - 1, t + LOGO_HEIGHT - 1);
        if (bm) {
            tmp.Layer = NULL;
            tmp.BitMap = bm;
            WritePixelArray8(rp, x, t, x + LOGO_WIDTH - 1, t + LOGO_HEIGHT - 1, d->pix, &tmp);
            WaitBlit();
            FreeBitMap(bm);
        }
    }
}

DISPATCHER(LogoDispatcher)
{
    struct LogoData *d;
    LONG i;
    switch (msg->MethodID) {
    case OM_NEW: {
        Object *o = (Object *)DoSuperMethodA(cl, obj, msg);
        if (o) {
            d = INST_DATA(cl, o);
            memset(d, 0, sizeof(*d));
            for (i = 0; i < LOGO_GREYS; i++)
                d->grey[i] = -1;
            d->bg.pen = -1;
        }
        return (IPTR)o;
    }
    case MUIM_Setup:
        if (!DoSuperMethodA(cl, obj, msg))
            return FALSE;
        d = INST_DATA(cl, obj);
        if (!logo_setup(obj, d)) {
            logo_cleanup(obj, d);
            DoSuperMethod(cl, obj, MUIM_Cleanup);
            return FALSE;
        }
        return TRUE;
    case MUIM_Cleanup:
        logo_cleanup(obj, INST_DATA(cl, obj));
        return DoSuperMethodA(cl, obj, msg);
    case MUIM_AskMinMax: {
        struct MUI_MinMax *mm;
        DoSuperMethodA(cl, obj, msg);
        mm = ((struct MUIP_AskMinMax *)msg)->MinMaxInfo;
        mm->MinWidth += LOGO_WIDTH;
        mm->DefWidth += LOGO_WIDTH;
        mm->MaxWidth += MUI_MAXMAX;
        mm->MinHeight += LOGO_HEIGHT;
        mm->DefHeight += LOGO_HEIGHT;
        mm->MaxHeight += LOGO_HEIGHT;
        return 0;
    }
    case MUIM_Draw:
        DoSuperMethodA(cl, obj, msg);
        if (((struct MUIP_Draw *)msg)->flags & MADF_DRAWOBJECT)
            logo_draw(obj, INST_DATA(cl, obj));
        return 0;
    }
    return DoSuperMethodA(cl, obj, msg);
}

Object *LogoObjectNew(void)
{
    return NewObject(logoClass->mcc_Class, NULL,
                     MUIA_FillArea, FALSE,
                     MUIA_InnerLeft, 0, MUIA_InnerRight, 0, MUIA_InnerTop, 0, MUIA_InnerBottom, 0,
                     TAG_DONE);
}

/* ------------------------------------------------------------------ */

BOOL widgets_init(void)
{
    fft_init();
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 41);   /* none: native drawing */
    lcdClass = MUI_CreateCustomClass(NULL, (STRPTR)MUIC_Area, NULL, sizeof(struct LcdData), ENTRY(LcdDispatcher));
    specClass = MUI_CreateCustomClass(NULL, (STRPTR)MUIC_Area, NULL, sizeof(struct SpecData), ENTRY(SpecDispatcher));
    glyphClass = MUI_CreateCustomClass(NULL, (STRPTR)MUIC_Area, NULL, sizeof(struct GlyphData), ENTRY(GlyphDispatcher));
    tickerClass = MUI_CreateCustomClass(NULL, (STRPTR)MUIC_Notify, NULL, sizeof(struct TickerData), ENTRY(TickerDispatcher));
    vlistClass = MUI_CreateCustomClass(NULL, (STRPTR)MUIC_Area, NULL, sizeof(struct VListData), ENTRY(VListDispatcher));
    logoClass = MUI_CreateCustomClass(NULL, (STRPTR)MUIC_Area, NULL, sizeof(struct LogoData), ENTRY(LogoDispatcher));
    return lcdClass && specClass && glyphClass && tickerClass && vlistClass && logoClass;
}

void widgets_cleanup(void)
{
    if (logoClass) MUI_DeleteCustomClass(logoClass);
    logoClass = NULL;
    if (vlistClass) MUI_DeleteCustomClass(vlistClass);
    vlistClass = NULL;
    if (tickerClass) MUI_DeleteCustomClass(tickerClass);
    if (glyphClass) MUI_DeleteCustomClass(glyphClass);
    if (specClass) MUI_DeleteCustomClass(specClass);
    if (lcdClass) MUI_DeleteCustomClass(lcdClass);
    tickerClass = glyphClass = specClass = lcdClass = NULL;
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    CyberGfxBase = NULL;
}
