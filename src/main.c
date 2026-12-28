/*
 * ApolloRadio - internet radio for the Apollo 68080, MUI front end.
 *
 * Amiga port of the RadioStreamer Android app: the Radio Browser
 * directory with search, favourites and recently played stations, played
 * through the SAGA Arne audio chip (V4) or Paula in 8-bit (V2).
 */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/rexxsyslib.h>
#include <rexx/storage.h>
#include <rexx/errors.h>
#include <proto/utility.h>
#include <proto/muimaster.h>
#include <proto/icon.h>
#include <clib/alib_protos.h>
#include <libraries/mui.h>
#include <libraries/gadtools.h>
#include <workbench/workbench.h>
#include <inline/macros.h>
#include <SDI_hook.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "util.h"
#include "stationdb.h"
#include "player.h"
#include "arne.h"
#include "dl.h"
#include "widgets.h"

#define APP_NAME    "ApolloRadio"
#define APP_VERSION "1.2"
#define APP_DATE    "28.12.2026"

static const char version[] = "$VER: " APP_NAME " " APP_VERSION " (" APP_DATE ")";

/* Main task (GUI) stack, whatever the launcher gave: libnix's swapstack.o swaps
 * to __stack bytes at startup when the current stack is smaller (a Shell start
 * gets the Shell's stack, often 4 KB; the icon gives 32 KB). Nothing else
 * references swapstack.o, so pull it in explicitly. The player and download
 * processes have their own NP_StackSize. */
unsigned long __stack = 65536;
extern void __StackSwap(void);
static void (*const pullStackSwap)(void) __attribute__((used)) = __StackSwap;

#define CACHE_PATH     "PROGDIR:ApolloRadio.stations"
#define SETTINGS_DIR   "ENVARC:ApolloRadio"
#define FAV_PATH       SETTINGS_DIR "/Favourites"
#define RECENT_PATH    SETTINGS_DIR "/Recent"
#define SETTINGS_PATH  SETTINGS_DIR "/Settings"
#define MAX_RECENTS    30

struct Library *MUIMasterBase = NULL;
struct Library *IconBase = NULL;
static struct Library *OpenURLBase = NULL;

#define URL_OpenA(url, tags) \
    LP2(0x1e, BOOL, URL_OpenA, STRPTR, url, a0, struct TagItem *, tags, a1, , OpenURLBase)

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d) ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

enum {
    ID_PLAY = 1, ID_STOP, ID_FAV, ID_HOME, ID_SEARCH, ID_SEARCH_NOW, ID_SEARCH_CLEAR,
    ID_SORT, ID_PAGE, ID_ACTIVE, ID_DCLICK, ID_CLEAR_RECENT, ID_REFRESH,
    ID_ABOUT, ID_ABOUTMUI, ID_MUIPREFS, ID_VOLUME, ID_QUIT, ID_TITLE, ID_LOWPASS, ID_FRONT
};

enum { PAGE_ALL, PAGE_FAV, PAGE_RECENT, PAGE_COUNT };

#define TICK_MS 40

/* ------------------------------------------------------------------ */
/* Application state                                                  */
/* ------------------------------------------------------------------ */

static struct {
    Object *app, *win, *lcd, *spec, *ticker;
    Object *btnPlay, *btnStop, *btnFav, *btnHome, *sldVol;
    Object *strSearch, *btnClearSearch, *cycSort, *reg;
    Object *lv[PAGE_COUNT], *list[PAGE_COUNT];
    Station **pageItems[PAGE_COUNT];
    LONG pageCount[PAGE_COUNT];
    Object *btnClearRecent, *txtInfo, *txtStatus, *gauge, *btnRefresh;
    struct MUI_InputHandlerNode ihn;
    BOOL ihnAdded;
    struct DiskObject *icon;

    StationDB *db, *favs, *recents, *current;
    Station **sorted[SORT_COUNT];   /* lazily built, all stations per sort mode */
    Station **results;              /* "All" page contents */
    LONG nResults;
    Station **favRes, **recRes;
    LONG nFavRes, nRecRes;
    char lastQuery[128];
    LONG lastSort;
    BOOL lastValid;

    char query[128];
    LONG sortMode, page;
    BOOL dirty[PAGE_COUNT];
    BOOL searchPending;
    ULONG searchAt, ticks;

    PlayerInfo pinfo;
    ULONG playerChanges, serial;
    BOOL playing;                   /* player busy with our station */
    LONG expectedStations;
    BOOL dlActive;

    char lcd1[160], lcd2[400], lcd3[200];
    char status[200], info[600], winTitle[200], scrTitle[300];
    BOOL noAnim;                    /* test switch APOLLORADIO_NOANIM: no spectrum, no marquee */
    char testMode[80];              /* active test switches, shown on the LCD ("" = none) */
} G;

static ULONG now_ms(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return ((ULONG)ds.ds_Days * 86400UL + (ULONG)ds.ds_Minute * 60UL) * 1000UL +
           (ULONG)ds.ds_Tick * (1000UL / TICKS_PER_SECOND);
}

static LONG xget(Object *obj, ULONG attr)
{
    IPTR v = 0;
    GetAttr(attr, obj, &v);
    return (LONG)v;
}

/* ------------------------------------------------------------------ */
/* Settings                                                           */
/* ------------------------------------------------------------------ */

static void ensure_settings_dir(void)
{
    BPTR l = Lock((STRPTR)SETTINGS_DIR, ACCESS_READ);
    if (l)
        UnLock(l);
    else {
        l = CreateDir((STRPTR)SETTINGS_DIR);
        if (l)
            UnLock(l);
    }
}

/* Paula anti-alias low-pass (V2 only); saved with the settings. */
static LONG lowpassSetting = 0;
static Object *miLowpass;

static void load_settings(LONG *vol, LONG *sort, LONG *page)
{
    char buf[256];
    BPTR fh = Open((STRPTR)SETTINGS_PATH, MODE_OLDFILE);
    *vol = 70;
    *sort = SORT_VOTES;
    *page = PAGE_ALL;
    if (!fh)
        return;
    while (FGets(fh, (STRPTR)buf, sizeof(buf))) {
        char *eq = strchr(buf, '=');
        if (!eq)
            continue;
        *eq++ = 0;
        str_trim(eq);
        if (!strcmp(buf, "volume")) *vol = atol(eq);
        else if (!strcmp(buf, "sort")) *sort = atol(eq);
        else if (!strcmp(buf, "page")) *page = atol(eq);
        else if (!strcmp(buf, "lowpass")) lowpassSetting = atol(eq) != 0;
    }
    Close(fh);
    if (*vol < 0 || *vol > 100) *vol = 70;
    if (*sort < 0 || *sort >= SORT_COUNT) *sort = SORT_VOTES;
    if (*page < 0 || *page >= PAGE_COUNT) *page = PAGE_ALL;
}

static void save_settings(void)
{
    char buf[128];
    BPTR fh;
    ensure_settings_dir();
    fh = Open((STRPTR)SETTINGS_PATH, MODE_NEWFILE);
    if (!fh)
        return;
    sprintf(buf, "volume=%ld\nsort=%ld\npage=%ld\nlowpass=%ld\n",
            (long)xget(G.sldVol, MUIA_Numeric_Value), (long)G.sortMode, (long)G.page, (long)lowpassSetting);
    Write(fh, buf, str_len(buf));
    Close(fh);
}

static void save_library(void)
{
    ensure_settings_dir();
    db_save_text(G.favs, FAV_PATH);
    db_save_text(G.recents, RECENT_PATH);
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static BOOL is_fav(const Station *s)
{
    return s && db_find_uuid(G.favs, ST_UUID(s)) >= 0;
}

static BOOL is_current(const Station *s)
{
    return s && G.current && G.current->count &&
           strcmp(ST_UUID(s), ST_UUID(G.current->items[0])) == 0;
}

static Station *current_station(void)
{
    return G.current && G.current->count ? G.current->items[0] : NULL;
}

static Station *active_station(void)
{
    LONG i = xget(G.list[G.page], MUIA_VList_Active);
    if (i < 0 || i >= G.pageCount[G.page] || !G.pageItems[G.page])
        return NULL;
    return G.pageItems[G.page][i];
}

static void redraw_lists(void)
{
    LONG i;
    for (i = 0; i < PAGE_COUNT; i++)
        DoMethod(G.list[i], MUIM_VList_Refresh);
}

static LONG row_flags(APTR st)
{
    Station *s = st;
    LONG f = 0;
    if (is_fav(s))
        f |= VROW_FAV;
    if (G.playing && G.pinfo.state != PS_ERROR && is_current(s))
        f |= VROW_PLAYING;
    return f;
}

static const LONG sortToCol[SORT_COUNT] = { VCOL_VOTES, VCOL_NAME, VCOL_COUNTRY, VCOL_KBPS };

/* ------------------------------------------------------------------ */
/* Status line, info line, LCD                                        */
/* ------------------------------------------------------------------ */

static void update_status(void)
{
    char a[24], b[24];
    DlStatus ds;
    dl_get_status(&ds);
    if (ds.state == DL_RUNNING) {
        LONG pct;
        fmt_thousands(a, ds.stations);
        sprintf(G.status, "Downloading station directory from %s: %s stations, %ld.%ld MB",
                ds.server, a, (long)(ds.bytes / 1048576), (long)((ds.bytes % 1048576) * 10 / 1048576));
        pct = G.expectedStations > 0 ? (ds.stations * 100) / G.expectedStations : 0;
        if (pct > 99)
            pct = 99;
        set(G.gauge, MUIA_Gauge_Current, pct);
    } else {
        switch (G.page) {
        case PAGE_ALL:
            fmt_thousands(a, G.db ? G.db->count : 0);
            fmt_thousands(b, G.nResults);
            if (G.db)
                sprintf(G.status, "%s stations, %s shown  -  directory by radio-browser.info", a, b);
            else
                sprintf(G.status, "No station directory yet - choose \"Update\" to download it");
            break;
        case PAGE_FAV:
            sprintf(G.status, "%ld favourites, %ld shown", (long)G.favs->count, (long)G.nFavRes);
            break;
        default:
            sprintf(G.status, "%ld recently played stations", (long)G.recents->count);
            break;
        }
        set(G.gauge, MUIA_Gauge_Current, 0);
    }
    set(G.txtStatus, MUIA_Text_Contents, (ULONG)G.status);
    set(G.btnRefresh, MUIA_Disabled, ds.state == DL_RUNNING);
}

static void update_info(void)
{
    Station *s = active_station();
    char tags[200];
    if (!s)
        s = current_station();
    if (!s) {
        set(G.txtInfo, MUIA_Text_Contents, (ULONG)"\33cDouble-click a station to tune in");
    } else {
        db_format_tags(tags, sizeof(tags), ST_TAGS(s));
        sprintf(G.info, "\33b%.80s\33n   %.40s%s%.40s   %.20s %ld kbps   %.120s",
                ST_NAME(s), db_country_short(ST_COUNTRY(s)), ST_LANG(s)[0] ? " / " : "", ST_LANG(s),
                ST_CODEC(s), (long)s->bitrate, tags);
        set(G.txtInfo, MUIA_Text_Contents, (ULONG)G.info);
    }
    s = active_station();
    if (!s)
        s = current_station();
    set(G.btnFav, MUIA_Glyph_Type, is_fav(s) ? GLYPH_STAR : GLYPH_STAR_EMPTY);
    set(G.btnFav, MUIA_Glyph_Lit, is_fav(s));
}

static void update_lcd(void)
{
    Station *cur = current_station();
    PlayerInfo *pi = &G.pinfo;
    LONG lcdState = LCDS_STOP, level = -1;
    char a[24];

    if (!cur) {
        str_copy(G.lcd1, APP_NAME " " APP_VERSION, sizeof(G.lcd1));
        fmt_thousands(a, G.db ? G.db->count : 0);
        if (G.dlActive)
            sprintf(G.lcd2, "Fetching the station directory from radio-browser.info - favourites and recent stations work meanwhile");
        else
            sprintf(G.lcd2, "Welcome aboard! %s stations at your fingertips - search, then double-click a station to tune in", a);
        str_copy(G.lcd3, arne_is_paula() ? "Apollo 68080  *  Paula 8-bit  *  MP3 + AAC  *  AmiSSL"
                                           : "Apollo 68080  *  SAGA Arne 16-bit  *  MP3 + AAC  *  AmiSSL", sizeof(G.lcd3));
    } else {
        str_copy(G.lcd1, ST_NAME(cur), sizeof(G.lcd1));
        switch (G.playing ? pi->state : PS_IDLE) {
        case PS_CONNECTING:
            str_copy(G.lcd2, "Connecting...", sizeof(G.lcd2));
            lcdState = LCDS_BUSY;
            break;
        case PS_BUFFERING:
            sprintf(G.lcd2, "Buffering... %ld%%", (long)pi->bufferPct);
            lcdState = LCDS_BUSY;
            break;
        case PS_RECONNECTING:
            sprintf(G.lcd2, "%s", pi->message[0] ? pi->message : "Reconnecting...");
            lcdState = LCDS_BUSY;
            break;
        case PS_PLAYING:
            if (pi->title[0])
                str_copy(G.lcd2, pi->title, sizeof(G.lcd2));
            else if (pi->icyName[0] && str_icmp(pi->icyName, ST_NAME(cur)) != 0)
                str_copy(G.lcd2, pi->icyName, sizeof(G.lcd2));
            else
                sprintf(G.lcd2, "Live from %s", ST_COUNTRY(cur)[0] ? db_country_short(ST_COUNTRY(cur)) : "the internet");
            lcdState = LCDS_PLAY;
            level = pi->bufferPct;
            break;
        case PS_ERROR:
            str_copy(G.lcd2, pi->message[0] ? pi->message : "Could not play this station", sizeof(G.lcd2));
            lcdState = LCDS_ERROR;
            break;
        default:
            str_copy(G.lcd2, "Stopped - press Play to listen", sizeof(G.lcd2));
            break;
        }
        if (G.playing && pi->state == PS_PLAYING && pi->frequency) {
            sprintf(G.lcd3, "%s%s  *  %ld kbps  *  %ld.%ld kHz  *  %s  *  buffer %ld%%", G.testMode,
                    pi->format, (long)pi->bitrate,
                    (long)(pi->frequency / 1000), (long)((pi->frequency % 1000) / 100),
                    pi->channels >= 2 ? "Stereo" : "Mono", (long)pi->bufferPct);
        } else {
            char tags[120];
            db_format_tags(tags, sizeof(tags), ST_TAGS(cur));
            sprintf(G.lcd3, "%.40s  *  %.10s %ld kbps  *  %.90s", ST_COUNTRY(cur)[0] ? db_country_short(ST_COUNTRY(cur)) : "Unknown",
                    ST_CODEC(cur), (long)cur->bitrate, tags);
        }
    }

    SetAttrs(G.lcd, MUIA_Lcd_Line1, (ULONG)G.lcd1, MUIA_Lcd_Line2, (ULONG)G.lcd2,
             MUIA_Lcd_Line3, (ULONG)G.lcd3, MUIA_Lcd_State, lcdState, MUIA_Lcd_Level, level, TAG_DONE);

    /* Window and screen titles follow the music. They are set only when the
     * text changes: setting them redraws the window's title bar, and this
     * runs on every change of the buffer level. */
    {
        char wt[sizeof(G.winTitle)], st[sizeof(G.scrTitle)];
        if (cur && G.playing && pi->state == PS_PLAYING) {
            sprintf(wt, APP_NAME " - %.150s", ST_NAME(cur));
            if (pi->title[0])
                sprintf(st, APP_NAME ": %.120s - %.150s", ST_NAME(cur), pi->title);
            else
                sprintf(st, APP_NAME ": %.150s", ST_NAME(cur));
        } else {
            str_copy(wt, APP_NAME, sizeof(wt));
            str_copy(st, APP_NAME " " APP_VERSION " - internet radio for the Apollo 68080", sizeof(st));
        }
        if (strcmp(wt, G.winTitle) != 0) {
            str_copy(G.winTitle, wt, sizeof(G.winTitle));
            set(G.win, MUIA_Window_Title, (ULONG)G.winTitle);
            /* MUI 3.8 leaves its own title bar gadgets painted over by the new title */
            {
                struct Window *w = NULL;
                get(G.win, MUIA_Window_Window, &w);
                if (w)
                    RefreshWindowFrame(w);
            }
        }
        if (strcmp(st, G.scrTitle) != 0) {
            str_copy(G.scrTitle, st, sizeof(G.scrTitle));
            set(G.win, MUIA_Window_ScreenTitle, (ULONG)G.scrTitle);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Filtering                                                          */
/* ------------------------------------------------------------------ */

static void set_list(LONG page, Station **arr, LONG n)
{
    G.pageItems[page] = arr;
    G.pageCount[page] = arr ? n : 0;
    set(G.list[page], MUIA_VList_SortColumn, page == PAGE_RECENT ? -1 : sortToCol[G.sortMode]);
    DoMethod(G.list[page], MUIM_VList_SetItems, arr, G.pageCount[page]);
}

static Station **sorted_all(LONG mode)
{
    if (!G.db)
        return NULL;
    if (mode == SORT_VOTES)
        return G.db->items;           /* the directory arrives sorted by votes */
    if (!G.sorted[mode]) {
        G.sorted[mode] = AllocVec(G.db->count * sizeof(Station *) + 4, MEMF_ANY);
        if (!G.sorted[mode])
            return G.db->items;
        set(G.app, MUIA_Application_Sleep, TRUE);
        CopyMem(G.db->items, G.sorted[mode], G.db->count * sizeof(Station *));
        db_sort(G.sorted[mode], G.db->count, mode);
        set(G.app, MUIA_Application_Sleep, FALSE);
    }
    return G.sorted[mode];
}

static void free_sorted(void)
{
    LONG i;
    for (i = 0; i < SORT_COUNT; i++)
        if (G.sorted[i]) {
            FreeVec(G.sorted[i]);
            G.sorted[i] = NULL;
        }
}

static Station **grow_array(Station **arr, LONG n)
{
    if (arr)
        FreeVec(arr);
    return AllocVec((n + 1) * sizeof(Station *), MEMF_ANY);
}

static void refilter(LONG page)
{
    switch (page) {
    case PAGE_ALL:
        if (!G.db || !G.results) {
            G.nResults = 0;
            set_list(PAGE_ALL, NULL, 0);
            break;
        }
        /* typing more characters only narrows the previous result */
        if (G.lastValid && G.lastSort == G.sortMode && G.query[0] && G.lastQuery[0] &&
            strncmp(G.query, G.lastQuery, str_len(G.lastQuery)) == 0) {
            G.nResults = db_filter(G.results, G.nResults, G.query, G.results);
        } else {
            Station **base = sorted_all(G.sortMode);
            G.nResults = db_filter(base, G.db->count, G.query, G.results);
        }
        str_copy(G.lastQuery, G.query, sizeof(G.lastQuery));
        G.lastSort = G.sortMode;
        G.lastValid = TRUE;
        set_list(PAGE_ALL, G.results, G.nResults);
        break;
    case PAGE_FAV:
        G.favRes = grow_array(G.favRes, G.favs->count);
        G.nFavRes = G.favRes ? db_filter(G.favs->items, G.favs->count, G.query, G.favRes) : 0;
        if (G.sortMode != SORT_VOTES)
            db_sort(G.favRes, G.nFavRes, G.sortMode);
        set_list(PAGE_FAV, G.favRes, G.nFavRes);
        break;
    case PAGE_RECENT:
        G.recRes = grow_array(G.recRes, G.recents->count);
        G.nRecRes = G.recRes ? db_filter(G.recents->items, G.recents->count, G.query, G.recRes) : 0;
        set_list(PAGE_RECENT, G.recRes, G.nRecRes);
        set(G.btnClearRecent, MUIA_Disabled, G.recents->count == 0);
        break;
    }
    G.dirty[page] = FALSE;
    update_status();
    update_info();
}

static void mark_all_dirty(void)
{
    LONG i;
    for (i = 0; i < PAGE_COUNT; i++)
        G.dirty[i] = TRUE;
}

static void apply_search(void)
{
    STRPTR q = (STRPTR)xget(G.strSearch, MUIA_String_Contents);
    G.searchPending = FALSE;
    if (strcmp(G.query, q ? (char *)q : "") == 0)
        return;
    str_copy(G.query, q ? (char *)q : "", sizeof(G.query));
    str_trim(G.query);
    mark_all_dirty();
    refilter(G.page);
}

static void install_db(StationDB *db)
{
    set_list(PAGE_ALL, NULL, 0);
    free_sorted();
    if (G.results)
        FreeVec(G.results);
    G.results = NULL;
    G.nResults = 0;
    if (G.db)
        db_free(G.db);
    G.db = db;
    G.lastValid = FALSE;
    if (db) {
        G.results = AllocVec((db->count + 1) * sizeof(Station *), MEMF_ANY);
        G.expectedStations = db->count;
    }
    G.dirty[PAGE_ALL] = TRUE;
    if (G.page == PAGE_ALL)
        refilter(PAGE_ALL);
}

/* ------------------------------------------------------------------ */
/* Actions                                                            */
/* ------------------------------------------------------------------ */

static void play_station(const Station *s)
{
    StationDB *cur;
    LONG idx;
    if (!s)
        return;
    cur = db_new();
    if (!cur || !db_add_copy(cur, s)) {
        if (cur)
            db_free(cur);
        return;
    }
    s = cur->items[0];
    if (G.current)
        db_free(G.current);
    G.current = cur;

    G.serial++;
    memset(&G.pinfo, 0, sizeof(G.pinfo));
    G.pinfo.state = PS_CONNECTING;
    G.playing = TRUE;
    player_play(ST_URL(s), G.serial);
    if (!player_file_mode())             /* file mode: no network at all */
        api_register_click(ST_UUID(s));

    /* recently played: most recent first, at most MAX_RECENTS */
    idx = db_find_uuid(G.recents, ST_UUID(s));
    if (idx < 0) {
        if (db_add_copy(G.recents, s))
            idx = G.recents->count - 1;
    }
    if (idx >= 0)
        db_move_to_front(G.recents, idx);
    while (G.recents->count > MAX_RECENTS)
        db_remove_at(G.recents, G.recents->count - 1);
    save_library();
    G.dirty[PAGE_RECENT] = TRUE;
    if (G.page == PAGE_RECENT)
        refilter(PAGE_RECENT);

    redraw_lists();
    update_lcd();
    update_info();
}

static void toggle_fav(void)
{
    Station *s = active_station();
    LONG idx;
    if (!s)
        s = current_station();
    if (!s)
        return;
    idx = db_find_uuid(G.favs, ST_UUID(s));
    if (idx >= 0)
        db_remove_at(G.favs, idx);
    else
        db_add_copy(G.favs, s);
    save_library();
    G.dirty[PAGE_FAV] = TRUE;
    if (G.page == PAGE_FAV)
        refilter(PAGE_FAV);
    redraw_lists();
    update_info();
}

static void open_homepage(void)
{
    Station *s = active_station();
    if (!s)
        s = current_station();
    if (!s || !ST_HOME(s)[0])
        return;
    if (!OpenURLBase)
        OpenURLBase = OpenLibrary((STRPTR)"openurl.library", 1);
    if (OpenURLBase)
        URL_OpenA((STRPTR)ST_HOME(s), NULL);
    else
        MUI_Request(G.app, G.win, 0, (STRPTR)APP_NAME, (STRPTR)"*_OK",
                    (STRPTR)"Opening web pages needs openurl.library.\n\nThe station's homepage is:\n%s",
                    (ULONG)ST_HOME(s));
}

static void start_download(void)
{
    if (player_file_mode())             /* APOLLORADIO_FILE: no network at all */
        return;
    if (dl_start(CACHE_PATH)) {
        G.dlActive = TRUE;
        if (G.expectedStations <= 0)
            G.expectedStations = 42000;
    }
    update_status();
    if (!current_station())
        update_lcd();
}

static void show_about(void)
{
    char a[24];
    fmt_thousands(a, G.db ? G.db->count : 0);
    MUI_Request(G.app, G.win, 0, (STRPTR)"About " APP_NAME, (STRPTR)"*_Groovy!",
                (STRPTR)"\33c\33b" APP_NAME " " APP_VERSION "\33n (" APP_DATE ")\n\n"
                "Internet radio for the Apollo 68080\n\n"
                "Station directory: radio-browser.info (%s MP3 and AAC stations)\n"
                "MP3 decoding: MPEGDEC by Stephane Tavenard, built in\n"
                "AAC decoding: FAAD2, built in.\n"
                "Code from FAAD2 is copyright (c) Nero AG, www.nero.com\n"
                "Audio: %s\n"
                "HTTPS: AmiSSL    GUI: MUI\n\n"
                "Amiga port of the RadioStreamer Android app.\n"
                "Free software under the GNU GPL 3 or later.",
                (ULONG)a, (ULONG)(arne_is_paula() ? "Paula, 8-bit stereo DMA" : "SAGA Arne, 16-bit stereo DMA"));
}

/* ------------------------------------------------------------------ */
/* Polling (from the ticker)                                          */
/* ------------------------------------------------------------------ */

static void poll_player(void)
{
    PlayerInfo pi;
    ULONG c = player_get_info(&pi);
    BOOL wasPlaying = G.playing;
    if (c == G.playerChanges)
        return;
    G.playerChanges = c;
    if (pi.serial != G.serial && G.serial != 0)
        return; /* still reporting on the previous station */
    G.pinfo = pi;
    /* an error stays on the display until the next action */
    G.playing = pi.state != PS_IDLE;
    update_lcd();
    if (wasPlaying != G.playing)
        redraw_lists();
}

static void poll_download(void)
{
    DlStatus ds;
    dl_get_status(&ds);
    if (ds.state == DL_RUNNING) {
        G.dlActive = TRUE;
        update_status();
        return;
    }
    if (!G.dlActive)
        return;
    G.dlActive = FALSE;
    if (ds.state == DL_DONE) {
        StationDB *db = dl_take_result();
        if (db)
            install_db(db);
        update_status();
    } else if (ds.state == DL_FAILED) {
        dl_take_result();
        update_status();
        MUI_Request(G.app, G.win, 0, (STRPTR)APP_NAME, (STRPTR)"*_OK",
                    (STRPTR)"Could not download the station directory:\n\n%s", (ULONG)ds.error);
    }
    if (!current_station())
        update_lcd();
}

static void on_tick(void)
{
    G.ticks++;
    if (!G.noAnim) {                    /* APOLLORADIO_NOANIM: no constant redraws */
        DoMethod(G.spec, MUIM_Spectrum_Tick);
        DoMethod(G.lcd, MUIM_Lcd_Tick);
    }
    if ((G.ticks & 3) == 0) {
        poll_player();
        if ((G.ticks & 7) == 0)
            poll_download();
    }
    if (G.searchPending && now_ms() - G.searchAt >= 300)
        apply_search();
}

/* ------------------------------------------------------------------ */
/* ARexx                                                              */
/* ------------------------------------------------------------------ */

HOOKPROTONH(rx_play_func, LONG, Object *app, IPTR *args)
{
    const char *name = (const char *)args[0];
    (void)app;
    if (name && *name) {
        Station *const *src = NULL;
        LONG n = 0, i;
        if (G.favs->count) {
            for (i = 0; i < G.favs->count; i++)
                if (str_istr(ST_NAME(G.favs->items[i]), name)) {
                    play_station(G.favs->items[i]);
                    return 0;
                }
        }
        if (G.db) {
            src = G.db->items;
            n = G.db->count;
        }
        if (!str_nicmp(name, "http://", 7) || !str_nicmp(name, "https://", 8)) {
            for (i = 0; i < n; i++)            /* PLAY <stream URL>: that exact station */
                if (!strcmp(ST_URL(src[i]), name)) {
                    play_station(src[i]);
                    return 0;
                }
            return 5;
        }
        for (i = 0; i < n; i++)
            if (str_istr(ST_NAME(src[i]), name)) {
                play_station(src[i]);
                return 0;
            }
        return 5;
    }
    if (current_station()) {
        play_station(current_station());
        return 0;
    }
    return 5;
}
static struct Hook rxPlayHook = { { NULL, NULL }, (ULONG (*)())(APTR)rx_play_func, NULL, NULL };

HOOKPROTONH(rx_volume_func, LONG, Object *app, IPTR *args)
{
    (void)app;
    if (args[0])
        set(G.sldVol, MUIA_Numeric_Value, *(LONG *)args[0]);
    return 0;
}
static struct Hook rxVolumeHook = { { NULL, NULL }, (ULONG (*)())(APTR)rx_volume_func, NULL, NULL };

HOOKPROTONH(rx_info_func, LONG, Object *app, IPTR *args)
{
    static char buf[512];
    Station *cur = current_station();
    (void)args;
    if (!cur)
        buf[0] = 0;
    else if (G.playing && G.pinfo.title[0])
        sprintf(buf, "%.200s - %.250s", ST_NAME(cur), G.pinfo.title);
    else
        str_copy(buf, ST_NAME(cur), sizeof(buf));
    set(app, MUIA_Application_RexxString, (ULONG)buf);
    return 0;
}
static struct Hook rxInfoHook = { { NULL, NULL }, (ULONG (*)())(APTR)rx_info_func, NULL, NULL };

HOOKPROTONH(rx_search_func, LONG, Object *app, IPTR *args)
{
    static char echo[160];
    set(G.strSearch, MUIA_String_Contents, args[0] ? args[0] : (IPTR)"");
    apply_search();
    /* RESULT = number of matching stations on the current page */
    sprintf(echo, "%ld", (long)(G.page == PAGE_ALL ? G.nResults : G.page == PAGE_FAV ? G.nFavRes : G.nRecRes));
    set(app, MUIA_Application_RexxString, (ULONG)echo);
    return 0;
}
static struct Hook rxSearchHook = { { NULL, NULL }, (ULONG (*)())(APTR)rx_search_func, NULL, NULL };

static struct MUI_Command rexxCommands[] = {
    { "SEARCH",     "TEXT/F",       1, &rxSearchHook, { 0 } },
    { "PLAY",       "STATION/F",    1, &rxPlayHook,   { 0 } },
    { "STOP",       MC_TEMPLATE_ID, ID_STOP, NULL,    { 0 } },
    { "FAVOURITE",  MC_TEMPLATE_ID, ID_FAV, NULL,     { 0 } },
    { "VOLUME",     "LEVEL/N/A",    1, &rxVolumeHook, { 0 } },
    { "NOWPLAYING", NULL,           0, &rxInfoHook,   { 0 } },
    { "UPDATE",     MC_TEMPLATE_ID, ID_REFRESH, NULL, { 0 } },
    { "FRONT",      MC_TEMPLATE_ID, ID_FRONT, NULL,   { 0 } },
    { NULL,         NULL,           0, NULL,          { 0 } }
};

/* ------------------------------------------------------------------ */
/* GUI construction                                                   */
/* ------------------------------------------------------------------ */

static struct NewMenu menuDef[] = {
    { NM_TITLE, (STRPTR)"Project",               NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"About ApolloRadio...",  (STRPTR)"?", 0, 0, (APTR)ID_ABOUT },
    { NM_ITEM,  (STRPTR)"About MUI...",          NULL, 0, 0, (APTR)ID_ABOUTMUI },
    { NM_ITEM,  NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Update station list",   (STRPTR)"U", 0, 0, (APTR)ID_REFRESH },
    { NM_ITEM,  NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Quit",                  (STRPTR)"Q", 0, 0, (APTR)ID_QUIT },
    { NM_TITLE, (STRPTR)"Station",               NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Play",                  (STRPTR)"P", 0, 0, (APTR)ID_PLAY },
    { NM_ITEM,  (STRPTR)"Stop",                  (STRPTR)"S", 0, 0, (APTR)ID_STOP },
    { NM_ITEM,  (STRPTR)"Toggle favourite",      (STRPTR)"F", 0, 0, (APTR)ID_FAV },
    { NM_ITEM,  (STRPTR)"Open station's homepage", (STRPTR)"H", 0, 0, (APTR)ID_HOME },
    { NM_ITEM,  NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Find...",               (STRPTR)"L", 0, 0, (APTR)ID_SEARCH_CLEAR },
    { NM_ITEM,  (STRPTR)"Clear recent list",     NULL, 0, 0, (APTR)ID_CLEAR_RECENT },
    { NM_TITLE, (STRPTR)"Settings",              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Paula low-pass filter", NULL, CHECKIT | MENUTOGGLE, 0, (APTR)ID_LOWPASS },
    { NM_ITEM,  NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"MUI...",                NULL, 0, 0, (APTR)ID_MUIPREFS },
    { NM_END,   NULL,                            NULL, 0, 0, NULL }
};

static const char *pageTitles[] = { "All Stations", "Favourites", "Recently Played", NULL };
static const char *sortNames[] = { "Popularity", "Name", "Country", "Bitrate", NULL };

static const char *const emptyTexts[PAGE_COUNT] = {
    "No stations match your search",
    "No favourites yet - select a station and press Favourite",
    "Stations you play will show up here"
};

static Object *make_list(LONG page)
{
    G.lv[page] = VListNew(row_flags, emptyTexts[page], &G.list[page]);
    return G.lv[page];
}

static Object *make_label(const char *text)
{
    return MUI_NewObject((STRPTR)MUIC_Text,
                         MUIA_Text_Contents, (ULONG)text,
                         MUIA_Text_PreParse, (ULONG)"\33r",
                         MUIA_Weight, 0,
                         MUIA_InnerLeft, 0, MUIA_InnerRight, 0,
                         MUIA_FramePhantomHoriz, TRUE,
                         MUIA_Frame, MUIV_Frame_String,
                         TAG_DONE);
}

static BOOL build_gui(LONG vol, LONG sort, LONG page)
{
    Object *menu, *banner, *displayGroup, *transport, *searchRow, *recentPage, *statusRow;

    G.lcd = LcdObjectNew();
    G.spec = SpectrumObjectNew(player_get_vis, arne_vis_rate);
    G.btnPlay = GlyphButtonNew(GLYPH_PLAY, "Play", 'p', "Play the selected station (P)");
    G.btnStop = GlyphButtonNew(GLYPH_STOP, "Stop", 's', "Stop playback (S)");
    G.btnFav = GlyphButtonNew(GLYPH_STAR_EMPTY, "Favourite", 'f', "Add or remove the station from your favourites (F)");
    G.btnHome = GlyphButtonNew(GLYPH_HOME, "Station site", 'h',
                                 "Open the station's own web site, as listed in the radio-browser.info directory (H, needs openurl.library)");
    G.btnClearSearch = GlyphButtonNew(GLYPH_CLEAR, NULL, 0, "Clear the search");
    G.btnRefresh = GlyphButtonNew(GLYPH_REFRESH, "Update", 0, "Download the station directory again");
    G.ticker = TickerObjectNew(on_tick);
    if (!G.lcd || !G.spec || !G.btnPlay || !G.btnStop || !G.btnFav || !G.btnHome ||
        !G.btnClearSearch || !G.btnRefresh || !G.ticker)
        return FALSE;

    G.sldVol = MUI_NewObject((STRPTR)MUIC_Slider,
                             MUIA_Numeric_Min, 0,
                             MUIA_Numeric_Max, 100,
                             MUIA_Numeric_Value, vol,
                             MUIA_Numeric_Format, (ULONG)"Volume %ld%%",
                             MUIA_CycleChain, 1,
                             MUIA_ShortHelp, (ULONG)"Volume",
                             TAG_DONE);

    G.strSearch = MUI_NewObject((STRPTR)MUIC_String,
                                MUIA_Frame, MUIV_Frame_String,
                                MUIA_String_MaxLen, 120,
                                MUIA_CycleChain, 1,
                                MUIA_ShortHelp, (ULONG)"Search by name, country, language or genre.\nEvery word must match.",
                                TAG_DONE);
    G.cycSort = MUI_NewObject((STRPTR)MUIC_Cycle,
                              MUIA_Cycle_Entries, (ULONG)sortNames,
                              MUIA_Cycle_Active, sort,
                              MUIA_CycleChain, 1,
                              MUIA_ShortHelp, (ULONG)"Sort order of the lists",
                              TAG_DONE);

    G.txtInfo = MUI_NewObject((STRPTR)MUIC_Text,
                              MUIA_Frame, MUIV_Frame_Text,
                              MUIA_Background, MUII_TextBack,
                              MUIA_Text_SetMin, FALSE,
                              TAG_DONE);
    G.txtStatus = MUI_NewObject((STRPTR)MUIC_Text,
                                MUIA_Frame, MUIV_Frame_Text,
                                MUIA_Background, MUII_TextBack,
                                MUIA_Text_SetMin, FALSE,
                                MUIA_Weight, 400,
                                TAG_DONE);
    G.gauge = MUI_NewObject((STRPTR)MUIC_Gauge,
                            MUIA_Frame, MUIV_Frame_Gauge,
                            MUIA_Gauge_Horiz, TRUE,
                            MUIA_Gauge_Max, 100,
                            MUIA_Gauge_InfoText, (ULONG)"",
                            MUIA_Weight, 60,
                            MUIA_FixHeightTxt, (ULONG)"X",
                            TAG_DONE);
    G.btnClearRecent = MUI_NewObject((STRPTR)MUIC_Text,
                                     MUIA_Frame, MUIV_Frame_Button,
                                     MUIA_Background, MUII_ButtonBack,
                                     MUIA_InputMode, MUIV_InputMode_RelVerify,
                                     MUIA_Font, MUIV_Font_Button,
                                     MUIA_Text_Contents, (ULONG)"\33cClear list",
                                     MUIA_Text_SetMax, TRUE,
                                     MUIA_CycleChain, 1,
                                     TAG_DONE);

    displayGroup = MUI_NewObject((STRPTR)MUIC_Group,
                                 MUIA_Group_Horiz, TRUE,
                                 MUIA_Group_Spacing, 4,
                                 MUIA_Group_Child, (ULONG)G.lcd,
                                 MUIA_Group_Child, (ULONG)G.spec,
                                 TAG_DONE);
    if (G.lcd)
        set(G.lcd, MUIA_Weight, 260);

    transport = MUI_NewObject((STRPTR)MUIC_Group,
                              MUIA_Group_Horiz, TRUE,
                              MUIA_Group_Child, (ULONG)G.btnPlay,
                              MUIA_Group_Child, (ULONG)G.btnStop,
                              MUIA_Group_Child, (ULONG)G.btnFav,
                              MUIA_Group_Child, (ULONG)G.btnHome,
                              MUIA_Group_Child, (ULONG)MUI_NewObject((STRPTR)MUIC_Rectangle, MUIA_Weight, 5, TAG_DONE),
                              MUIA_Group_Child, (ULONG)G.sldVol,
                              TAG_DONE);

    searchRow = MUI_NewObject((STRPTR)MUIC_Group,
                              MUIA_Group_Horiz, TRUE,
                              MUIA_Group_Child, (ULONG)make_label("Search"),
                              MUIA_Group_Child, (ULONG)G.strSearch,
                              MUIA_Group_Child, (ULONG)G.btnClearSearch,
                              MUIA_Group_Child, (ULONG)make_label("Sort"),
                              MUIA_Group_Child, (ULONG)G.cycSort,
                              TAG_DONE);
    set(G.cycSort, MUIA_Weight, 30);

    recentPage = MUI_NewObject((STRPTR)MUIC_Group,
                               MUIA_Group_Child, (ULONG)make_list(PAGE_RECENT),
                               MUIA_Group_Child, (ULONG)MUI_NewObject((STRPTR)MUIC_Group,
                                   MUIA_Group_Horiz, TRUE,
                                   MUIA_Group_Child, (ULONG)MUI_NewObject((STRPTR)MUIC_Rectangle, TAG_DONE),
                                   MUIA_Group_Child, (ULONG)G.btnClearRecent,
                                   TAG_DONE),
                               TAG_DONE);

    G.reg = MUI_NewObject((STRPTR)MUIC_Register,
                          MUIA_Register_Titles, (ULONG)pageTitles,
                          MUIA_Register_Frame, TRUE,
                          MUIA_Group_Child, (ULONG)make_list(PAGE_ALL),
                          MUIA_Group_Child, (ULONG)make_list(PAGE_FAV),
                          MUIA_Group_Child, (ULONG)recentPage,
                          MUIA_CycleChain, 1,
                          TAG_DONE);

    statusRow = MUI_NewObject((STRPTR)MUIC_Group,
                              MUIA_Group_Horiz, TRUE,
                              MUIA_Group_Child, (ULONG)G.txtStatus,
                              MUIA_Group_Child, (ULONG)G.gauge,
                              MUIA_Group_Child, (ULONG)G.btnRefresh,
                              TAG_DONE);

    banner = LogoObjectNew();
    menu = MUI_MakeObject(MUIO_MenustripNM, (ULONG)menuDef, 0);
    if (menu && (miLowpass = (Object *)DoMethod(menu, MUIM_FindUData, ID_LOWPASS))) {
        set(miLowpass, MUIA_Menuitem_Checked, lowpassSetting);
        set(miLowpass, MUIA_Menuitem_Enabled, arne_is_paula());   /* Arne needs no filter */
    }

    /* the titles update_lcd() gives a stopped player, so that its first call sets nothing */
    str_copy(G.winTitle, APP_NAME, sizeof(G.winTitle));
    str_copy(G.scrTitle, APP_NAME " " APP_VERSION " - internet radio for the Apollo 68080", sizeof(G.scrTitle));
    G.win = MUI_NewObject((STRPTR)MUIC_Window,
                          MUIA_Window_Title, (ULONG)G.winTitle,
                          MUIA_Window_ScreenTitle, (ULONG)G.scrTitle,
                          MUIA_Window_ID, MAKE_ID('M', 'A', 'I', 'N'),
                          MUIA_Window_Width, MUIV_Window_Width_Screen(55),
                          MUIA_Window_Height, MUIV_Window_Height_Screen(70),
                          MUIA_Window_Menustrip, (ULONG)menu,
                          MUIA_Window_AppWindow, FALSE,
                          MUIA_Window_RootObject, (ULONG)MUI_NewObject((STRPTR)MUIC_Group,
                              banner ? MUIA_Group_Child : TAG_IGNORE, (ULONG)banner,
                              MUIA_Group_Child, (ULONG)MUI_NewObject((STRPTR)MUIC_Group,
                                  MUIA_Frame, MUIV_Frame_Group,
                                  MUIA_Background, MUII_GroupBack,
                                  MUIA_FrameTitle, (ULONG)"Now Playing",
                                  MUIA_Group_Child, (ULONG)displayGroup,
                                  MUIA_Group_Child, (ULONG)transport,
                                  TAG_DONE),
                              MUIA_Group_Child, (ULONG)searchRow,
                              MUIA_Group_Child, (ULONG)G.reg,
                              MUIA_Group_Child, (ULONG)G.txtInfo,
                              MUIA_Group_Child, (ULONG)statusRow,
                              TAG_DONE),
                          TAG_DONE);
    if (!G.win)
        return FALSE;

    G.icon = IconBase ? GetDiskObject((STRPTR)"PROGDIR:ApolloRadio") : NULL;

    G.app = MUI_NewObject((STRPTR)MUIC_Application,
                          MUIA_Application_Title, (ULONG)APP_NAME,
                          MUIA_Application_Version, (ULONG)version,
                          MUIA_Application_Copyright, (ULONG)"Freeware",
                          MUIA_Application_Author, (ULONG)"ApolloRadio team",
                          MUIA_Application_Description, (ULONG)"Internet radio for the Apollo 68080",
                          MUIA_Application_Base, (ULONG)"APOLLORADIO",
                          MUIA_Application_SingleTask, TRUE,
                          MUIA_Application_Commands, (ULONG)rexxCommands,
                          G.icon ? MUIA_Application_DiskObject : TAG_IGNORE, (ULONG)G.icon,
                          MUIA_Application_Window, (ULONG)G.win,
                          TAG_DONE);
    if (!G.app) {
        /* objects not yet owned by an application must be freed by hand */
        MUI_DisposeObject(G.win);
        G.win = NULL;
        return FALSE;
    }

    set(G.reg, MUIA_Group_ActivePage, page);
    return TRUE;
}

static void setup_notifications(void)
{
    LONG i;
    Object *app = G.app;

    DoMethod(G.win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, app, 2,
             MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);
    /* started a second time: bring this one to the front instead */
    DoMethod(app, MUIM_Notify, MUIA_Application_DoubleStart, TRUE, app, 3,
             MUIM_Set, MUIA_Application_Iconified, FALSE);
    DoMethod(app, MUIM_Notify, MUIA_Application_DoubleStart, TRUE, G.win, 1, MUIM_Window_ToFront);
    DoMethod(G.btnPlay, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_PLAY);
    DoMethod(G.btnStop, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_STOP);
    DoMethod(G.btnFav, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_FAV);
    DoMethod(G.btnHome, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_HOME);
    DoMethod(G.btnRefresh, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_REFRESH);
    DoMethod(G.btnClearRecent, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_CLEAR_RECENT);
    DoMethod(G.btnClearSearch, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_SEARCH_CLEAR);
    DoMethod(G.sldVol, MUIM_Notify, MUIA_Numeric_Value, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_VOLUME);
    DoMethod(G.strSearch, MUIM_Notify, MUIA_String_Contents, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_SEARCH);
    DoMethod(G.strSearch, MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_SEARCH_NOW);
    DoMethod(G.cycSort, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_SORT);
    DoMethod(G.reg, MUIM_Notify, MUIA_Group_ActivePage, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_PAGE);
    for (i = 0; i < PAGE_COUNT; i++) {
        DoMethod(G.list[i], MUIM_Notify, MUIA_VList_DoubleClick, TRUE, app, 2, MUIM_Application_ReturnID, ID_DCLICK);
        DoMethod(G.list[i], MUIM_Notify, MUIA_VList_Active, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_ACTIVE);
        DoMethod(G.list[i], MUIM_Notify, MUIA_VList_TitleClick, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_TITLE);
    }
    set(G.win, MUIA_Window_ActiveObject, (ULONG)G.strSearch);
    set(G.win, MUIA_Window_DefaultObject, (ULONG)G.list[G.page]);
}

static BOOL handle_id(ULONG id)
{
    switch (id) {
    case ID_QUIT:
    case MUIV_Application_ReturnID_Quit:
        return FALSE;
    case ID_PLAY: {
        Station *s = active_station();
        play_station(s ? s : current_station());
        break;
    }
    case ID_DCLICK:
        play_station(active_station());
        break;
    case ID_STOP:
        player_stop();
        break;
    case ID_FAV:
        toggle_fav();
        break;
    case ID_HOME:
        open_homepage();
        break;
    case ID_SEARCH:
        G.searchPending = TRUE;
        G.searchAt = now_ms();
        break;
    case ID_SEARCH_NOW:
        apply_search();
        break;
    case ID_SEARCH_CLEAR:
        set(G.strSearch, MUIA_String_Contents, (ULONG)"");
        set(G.win, MUIA_Window_ActiveObject, (ULONG)G.strSearch);
        apply_search();
        break;
    case ID_SORT:
        G.sortMode = xget(G.cycSort, MUIA_Cycle_Active);
        mark_all_dirty();
        refilter(G.page);
        break;
    case ID_PAGE:
        G.page = xget(G.reg, MUIA_Group_ActivePage);
        set(G.win, MUIA_Window_DefaultObject, (ULONG)G.list[G.page]);
        if (G.dirty[G.page])
            refilter(G.page);
        else {
            update_status();
            update_info();
        }
        break;
    case ID_ACTIVE:
        update_info();
        break;
    case ID_TITLE: {
        LONG col = xget(G.list[G.page], MUIA_VList_TitleClick), m;
        for (m = 0; m < SORT_COUNT; m++)
            if (sortToCol[m] == col && m != G.sortMode)
                set(G.cycSort, MUIA_Cycle_Active, m);   /* notifies ID_SORT */
        break;
    }
    case ID_CLEAR_RECENT:
        G.recents->count = 0;
        save_library();
        refilter(PAGE_RECENT);
        break;
    case ID_REFRESH:
        start_download();
        break;
    case ID_VOLUME:
        player_set_volume(xget(G.sldVol, MUIA_Numeric_Value));
        break;
    case ID_ABOUT:
        show_about();
        break;
    case ID_ABOUTMUI:
        DoMethod(G.app, MUIM_Application_AboutMUI, G.win);
        break;
    case ID_MUIPREFS:
        DoMethod(G.app, MUIM_Application_OpenConfigWindow, 0);
        break;
    case ID_FRONT:   /* a second copy was started (see wake_running_copy) */
        set(G.app, MUIA_Application_Iconified, FALSE);
        DoMethod(G.win, MUIM_Window_ToFront);
        set(G.win, MUIA_Window_Activate, TRUE);
        break;
    case ID_LOWPASS:
        lowpassSetting = miLowpass && xget(miLowpass, MUIA_Menuitem_Checked);
        arne_set_lowpass(lowpassSetting);
        save_settings();
        break;
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Startup / shutdown                                                 */
/* ------------------------------------------------------------------ */

static void fatal(const char *msg)
{
    if (MUIMasterBase)
        MUI_RequestA(NULL, NULL, 0, (STRPTR)APP_NAME, (STRPTR)"*_Quit", (STRPTR)msg, NULL);
    else
        Printf((STRPTR)"%s: %s\n", (ULONG)APP_NAME, (ULONG)msg);
}

/* Sends FRONT to a running ApolloRadio. TRUE if one was found. */
static BOOL wake_running_copy(void)
{
    struct Library *RexxSysBase;
    struct MsgPort *reply, *port;
    struct RexxMsg *rm;
    BOOL found;

    Forbid();
    found = FindPort((STRPTR)"APOLLORADIO") != NULL;
    Permit();
    if (!found)
        return FALSE;
    if (!(RexxSysBase = OpenLibrary((STRPTR)"rexxsyslib.library", 36)))
        return TRUE;
    if ((reply = CreateMsgPort())) {
        if ((rm = CreateRexxMsg(reply, NULL, NULL))) {
            rm->rm_Action = RXCOMM;
            rm->rm_Args[0] = (STRPTR)CreateArgstring((STRPTR)"FRONT", 5);
            if (rm->rm_Args[0]) {
                Forbid();
                port = FindPort((STRPTR)"APOLLORADIO");
                if (port)
                    PutMsg(port, &rm->rm_Node);
                Permit();
                if (port)
                    WaitPort(reply), GetMsg(reply);
                DeleteArgstring((UBYTE *)rm->rm_Args[0]);
            }
            DeleteRexxMsg(rm);
        }
        DeleteMsgPort(reply);
    }
    CloseLibrary(RexxSysBase);
    return TRUE;
}

int main(void)
{
    LONG vol, sort, page, i;
    ULONG sigs = 0;
    BOOL running = TRUE, playerUp = FALSE, widgetsUp = FALSE;
    int rc = 20;

    memset(&G, 0, sizeof(G));

    MUIMasterBase = OpenLibrary((STRPTR)MUIMASTER_NAME, 19);
    if (!MUIMasterBase) {
        fatal("Needs MUI 3.8 or newer (muimaster.library)");
        return 20;
    }
    IconBase = OpenLibrary((STRPTR)"icon.library", 37);

    /* Already running? Then only bring that copy to the front, through its
     * ARexx port, and quit before anything else is set up. (Letting MUI's
     * single-task check refuse a second application object makes ApolloOS
     * free memory twice.) */
    if (wake_running_copy()) {
        if (IconBase) CloseLibrary(IconBase);
        CloseLibrary(MUIMasterBase);
        return 0;
    }

    if (!player_start()) {
        fatal(player_last_init_error()[0] ? player_last_init_error() : "Could not start the player");
        goto out;
    }
    playerUp = TRUE;

    {   /* test switches (freeze bisect), named on the LCD while playing */
        char v[8];
        G.noAnim = GetVar((STRPTR)"APOLLORADIO_NOANIM", (STRPTR)v, sizeof(v), 0) > 0;
        G.testMode[0] = 0;
        if (player_file_mode())
            strcat(G.testMode, "TEST: FILE  ");
        if (arne_is_null())
            strcat(G.testMode, "TEST: NULL AUDIO  ");
        if (G.noAnim)
            strcat(G.testMode, "TEST: NOANIM  ");
        if (G.testMode[0])
            strcat(G.testMode, "*  ");
    }

    if (!widgets_init()) {
        fatal("Could not create the custom MUI classes");
        goto out;
    }
    widgetsUp = TRUE;

    load_settings(&vol, &sort, &page);
    G.sortMode = sort;
    G.page = page;
    G.favs = db_load_text(FAV_PATH);
    G.recents = db_load_text(RECENT_PATH);
    if (!G.favs || !G.recents) {
        fatal("Out of memory");
        goto out;
    }

    if (!build_gui(vol, sort, page)) {
        BOOL running;
        Forbid();
        running = FindPort((STRPTR)"APOLLORADIO") != NULL;
        Permit();
        if (!running) /* else MUI has already woken up the first copy */
            fatal("Could not create the user interface");
        goto out;
    }
    setup_notifications();
    player_set_volume(vol);
    arne_set_lowpass(lowpassSetting);

    /* resume where we left off: last played station is ready to go */
    if (G.recents->count > 0) {
        G.current = db_new();
        if (G.current)
            db_add_copy(G.current, G.recents->items[0]);
    }

    set(G.win, MUIA_Window_Open, TRUE);
    if (!xget(G.win, MUIA_Window_Open)) {
        fatal("Could not open the window");
        goto out;
    }

    G.ihn.ihn_Object = G.ticker;
    G.ihn.ihn_Flags = MUIIHNF_TIMER;
    G.ihn.ihn_Millis = TICK_MS;
    G.ihn.ihn_Method = MUIM_Ticker_Tick;
    DoMethod(G.app, MUIM_Application_AddInputHandler, &G.ihn);
    G.ihnAdded = TRUE;

    update_lcd();
    set(G.app, MUIA_Application_Sleep, TRUE);
    {
        StationDB *db = db_load_cache(CACHE_PATH);
        set(G.app, MUIA_Application_Sleep, FALSE);
        if (db)
            install_db(db);
    }
    for (i = 0; i < PAGE_COUNT; i++)
        if (i != PAGE_ALL || !G.db)
            refilter(i);       /* "All" was filled by install_db() */
    if (!G.db)
        start_download();
    update_lcd();
    update_status();
    update_info();

    while (running) {
        ULONG id = DoMethod(G.app, MUIM_Application_NewInput, &sigs);
        if (id && !handle_id(id))
            break;
        if (sigs) {
            sigs = Wait(sigs | SIGBREAKF_CTRL_C);
            if (sigs & SIGBREAKF_CTRL_C)
                running = FALSE;
        }
    }
    rc = 0;
    save_settings();
    save_library();

out:
    if (G.ihnAdded)
        DoMethod(G.app, MUIM_Application_RemInputHandler, &G.ihn);
    if (playerUp) {
        player_stop();
        player_shutdown();
    }
    dl_abort_and_wait();
    api_wait_idle();
    if (G.app) {
        set(G.win, MUIA_Window_Open, FALSE);
        MUI_DisposeObject(G.app);
    }
    /* the ticker is not an application member (only windows may be) */
    if (G.ticker)
        MUI_DisposeObject(G.ticker);
    if (widgetsUp)
        widgets_cleanup();
    if (G.icon)
        FreeDiskObject(G.icon);
    free_sorted();
    if (G.results) FreeVec(G.results);
    if (G.favRes) FreeVec(G.favRes);
    if (G.recRes) FreeVec(G.recRes);
    if (G.db) db_free(G.db);
    if (G.favs) db_free(G.favs);
    if (G.recents) db_free(G.recents);
    if (G.current) db_free(G.current);
    if (OpenURLBase) CloseLibrary(OpenURLBase);
    if (IconBase) CloseLibrary(IconBase);
    CloseLibrary(MUIMasterBase);
    return rc;
}
