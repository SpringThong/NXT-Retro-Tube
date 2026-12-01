/* NXT Retro Tube — screens, input and app lifecycle.
 * SPDX-License-Identifier: GPL-3.0-only */
#include "app.h"
#include "parson.h"
#include "draw.h"
#ifndef NXT_TUBE_PW
#include <SDL2/SDL_image.h>
#endif
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <dirent.h>
#include <signal.h>
#include <unistd.h>
#include <stdarg.h>
#include <time.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <ctype.h>

AppPaths paths;
static FILE *g_logf;
void Log_open(const char *path) { g_logf = fopen(path, "w"); }
void Log_msg(const char *fmt, ...) {
    va_list ap; char line[600];
    va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    fprintf(stderr, "[%02d:%02d:%02d] %s\n", tm.tm_hour, tm.tm_min, tm.tm_sec, line);
    if (g_logf) { fprintf(g_logf, "[%02d:%02d:%02d] %s\n", tm.tm_hour, tm.tm_min, tm.tm_sec, line); fflush(g_logf); }
}

/* ---------- input ---------- */
typedef enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_A, K_B, K_X, K_Y, K_L1, K_R1, K_L2, K_R2, K_START, K_SELECT, K_MENU, K_VOLUP, K_VOLDN, K_HOME, K_POWER, K_COUNT } Key;
/* order of Settings.keymap */
static const Key KM_KEYS[KM_COUNT] = {K_A, K_B, K_X, K_Y, K_L1, K_R1, K_L2, K_R2, K_START, K_SELECT};
static const char *KM_LABEL[KM_COUNT] = {"A", "B", "X", "Y", "L1", "R1", "L2", "R2", "START", "SELECT"};
static const char *KM_ROLE[KM_COUNT] = {"Chọn · phát/dừng", "Về · xóa chữ", "Xem sau · chất lượng", "Tìm kiếm · toàn màn hình",
    "Mục trước · video trước", "Mục sau · video sau", "Chuyển trang · tua lùi 60 giây", "Chuyển trang · tua tới 60 giây", "Làm mới · tốc độ · tìm", "Tùy chọn · Telex"};
static bool held[K_COUNT];
static Uint32 repeat_at[K_COUNT];

/* ---------- state ---------- */
typedef enum { SC_HOME, SC_SEARCH, SC_WATCH, SC_FULL, SC_LIBRARY, SC_SETTINGS, SC_KIDS } Screen;
typedef enum { PANEL_NONE, PANEL_QUALITY, PANEL_SPEED, PANEL_OPTIONS, PANEL_DOWNLOAD, PANEL_PLAYLIST, PANEL_CHAPTERS, PANEL_FILTER } Panel;
/* Home tabs ("chips"): a catalog the user can reorder / hide (Cài đặt › Tùy biến), plus up to 4 tabs
 * of their own keywords. A.tab is the position in the visible row; chip_ids[] maps it to the catalog. */
enum { CH_FORYOU, CH_SUBS, CH_CONT, CH_MUSIC, CH_RETRO, CH_CHILL, CH_CARTOON, CH_LIVE, CH_FOOTBALL, CH_NEW, CH_CUSTOM0, CH_N = CH_CUSTOM0 + 4 };
static const char *CHIPDEF_LABEL[CH_CUSTOM0] = {"Dành cho bạn", "Đăng ký", "Xem tiếp", "Âm nhạc", "Game retro", "Chill & Lofi", "Hoạt hình", "Trực tiếp", "Bóng đá", "Mới tải lên"};
static const char *CHIPDEF_QUERY[CH_CUSTOM0] = {"video thịnh hành việt nam", "video mới nhất hôm nay", "", "nhạc việt mới nhất", "retro game handheld", "lofi chill", "phim hoạt hình", "radio 24/7 live", "bóng đá highlights", "việt nam"};
#define KCHIPS 9
static int nchips = CH_CUSTOM0, chip_ids[CH_N];
#define CHIPS nchips
/* kids mode home: tab 0 and the last tab follow the approved channels when there are some */
static const char *KIDS_LABEL[KCHIPS] = {"Cho bé", "Bài hát cho bé", "Hoạt hình", "Nhạc thiếu nhi", "Học tiếng Anh", "Truyện cổ tích", "Khoa học vui", "Vận động cho bé", "Kênh đã duyệt"};
static const char *KIDS_QUERY[KCHIPS] = {"phim hoạt hình cho bé", "bài hát thiếu nhi hay nhất", "phim hoạt hình thiếu nhi", "nhạc thiếu nhi vui nhộn", "học tiếng anh cho bé", "truyện cổ tích việt nam", "khoa học vui cho bé", "bé tập thể dục vận động", "phim hoạt hình cho bé"};
static int chip_id(int pos) { return pos >= 0 && pos < nchips ? chip_ids[pos] : 0; }
static const char *chipdef_label(int id) { return id >= CH_CUSTOM0 ? S.custom_chip[id - CH_CUSTOM0] : CHIPDEF_LABEL[id]; }
static const char *chip_label(int pos) { return K.enabled ? KIDS_LABEL[pos % KCHIPS] : chipdef_label(chip_id(pos)); }
static bool chip_newest(int t) { return !K.enabled && chip_id(t) == CH_NEW; }
/* the visible row, from the saved order ("0,1,2,…"), hidden set and custom keywords */
static int chip_full_order(int *order) {
    bool seen[CH_N] = {0}; int n = 0;
    for (const char *p = S.chip_order; *p; ) {
        int id = atoi(p);
        if (id >= 0 && id < CH_N && !seen[id]) { seen[id] = true; order[n++] = id; }
        while (*p && *p != ',') p++;
        if (*p == ',') p++;
    }
    for (int id = 0; id < CH_N; id++) if (!seen[id]) order[n++] = id;
    return n;
}
static void chip_save_order(const int *order) {
    char *p = S.chip_order; size_t left = sizeof(S.chip_order);
    for (int i = 0; i < CH_N && left > 4; i++) { int w = snprintf(p, left, i ? ",%d" : "%d", order[i]); p += w; left -= w; }
}
static void chips_build(void) {
    if (K.enabled) { nchips = KCHIPS; for (int i = 0; i < KCHIPS; i++) chip_ids[i] = i; return; }
    int order[CH_N], n = chip_full_order(order);
    nchips = 0;
    for (int i = 0; i < n; i++) {
        int id = order[i];
        if (S.chip_hidden & (1u << id)) continue;
        if (id >= CH_CUSTOM0 && !S.custom_chip[id - CH_CUSTOM0][0]) continue;
        chip_ids[nchips++] = id;
    }
    if (!nchips) chip_ids[nchips++] = CH_FORYOU;
}
static const char *QUALITY_ID[] = {"auto", "1080", "720p60", "720", "480", "360", "audio"};
static const char *QUALITY_LABEL[] = {"Tự động", "1080p HD", "720p60 HD", "720p HD", "480p", "360p", "Chỉ âm thanh"};
static const char *QUALITY_NOTE[] = {"HD 720p · 60 khung/giây nếu video có", "Nặng máy · màn 1024×768 không nét hơn 720p", "Mượt hơn cho game, thể thao", "30 khung/giây · nhẹ máy nhất", "Tiết kiệm dữ liệu", "Khi Wi-Fi yếu", "Tắt hình, tiết kiệm pin"};
#define NQ 7
static const float SPEEDS[] = {0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f};
static const char *SPEED_LABEL[] = {"0,5×", "0,75×", "1×", "1,25×", "1,5×", "2×"};
#define NS 6
static const char *KEYS_ABC[40] = {"1","2","3","4","5","6","7","8","9","0","q","w","e","r","t","y","u","i","o","p","a","s","d","f","g","h","j","k","l","del","z","x","c","v","b","n","m","sym","space","go"};
/* the symbols page ("#+=" key) */
static const char *KEYS_SYM[40] = {"1","2","3","4","5","6","7","8","9","0","!","@","#","$","%","^","&","*","(",")","-","_","=","+","/","\\",":",";","'","del","\"",",",".","?","~","[","]","abc","space","go"};
static bool kb_sym;
#define KEYS (kb_sym ? KEYS_SYM : KEYS_ABC)
#define MAXQ 6
#define PAGE_ONE 24

typedef struct {
    VideoList list;
    int jobs[MAXQ]; int njobs;
    char q[MAXQ][128]; int nq;
    int page;              /* pages requested so far */
    bool replacing;        /* first page of a refresh: clear the old list on first result */
    bool tried, exhausted; int added;
    bool fallback;         /* the account feed ran out: carry on with the app's own suggestions */
    char err[160];
} Feed;

enum { SET_LANG, SET_THEME, SET_QUALITY, SET_AUTOPLAY, SET_PREFETCH, SET_SAVER, SET_SUBS, SET_SUBLANG, SET_SUBSIZE, SET_SPONSOR, SET_BOOST, SET_BALANCE, SET_VOICE, SET_EQ, SET_ACCHIST, SET_TELEX, SET_AVSYNC, SET_AUDIO, SET_BOTTOM, SET_FPS60, SET_SLEEP_ACT, SET_OTA_AUTO, SET_YTDLP_AUTO, SET_HWDEC, SET_NEWBADGE, SET_AUTODL, SET_HOME,
       SET_CUSTOM, SET_ACCOUNT, SET_LOUNGE, SET_IMPORT, SET_EXPORT, SET_KEYS, SET_KIDS, SET_UPDATE, SET_YTDLP, SET_YTDLP_BACK, SET_HISTEST,
       SET_CACHE, SET_HISTORY, SET_SEARCHES, SET_VERSION, SET_ABOUT, SET_ICON, SET_COUNT };
#ifdef NXT_TUBE_ROM_NXREDUX
#define SET_ROWS SET_COUNT          /* Tools-menu icon: NX Redux launcher only */
#else
#define SET_ROWS SET_ICON
#endif
#define HELP_N 8   /* sections of the controls guide */
/* Cài đặt: groups of rows (2.3.13) */
enum { G_ACCOUNT, G_PLAY, G_AUDIO, G_SUBS, G_UI, G_STORAGE, G_SYSTEM, G_KIDS, G_ABOUT, G_HELP, G_N };
static const char *GROUP_LABEL[G_N] = {"Tài khoản & kênh", "Phát video", "Âm thanh", "Phụ đề", "Giao diện", "Tải về & bộ nhớ", "Pin, phím & hệ thống", "Chế độ trẻ em", "Cập nhật & giới thiệu", "Hướng dẫn phím"};
static const char *GROUP_ICON[G_N] = {"users", "play", "headphones", "captions", "sliders-horizontal", "download", "gauge", "house", "thumbs-up", "list-video"};
static const int GROUP_ROWS[G_N][8] = {
    {SET_ACCOUNT, SET_ACCHIST, SET_HISTEST, SET_LOUNGE, SET_IMPORT, SET_NEWBADGE, SET_AUTODL, -1},
    {SET_QUALITY, SET_AUTOPLAY, SET_PREFETCH, SET_FPS60, SET_HWDEC, SET_SPONSOR, SET_SLEEP_ACT, -1},
    {SET_AUDIO, SET_BOTTOM, SET_EQ, SET_BOOST, SET_BALANCE, SET_VOICE, SET_AVSYNC, -1},
    {SET_SUBS, SET_SUBLANG, SET_SUBSIZE, -1},
    {SET_LANG, SET_THEME, SET_CUSTOM, SET_HOME, SET_TELEX, -1},
    {SET_EXPORT, SET_CACHE, SET_HISTORY, SET_SEARCHES, -1},
    {SET_SAVER, SET_KEYS, SET_ICON, -1},
    {SET_KIDS, -1},
    {SET_UPDATE, SET_OTA_AUTO, SET_YTDLP, SET_YTDLP_AUTO, SET_YTDLP_BACK, SET_VERSION, SET_ABOUT, -1},
    {-1},   /* G_HELP: a page of its own */
};
/* the hardware video decoder exists only on the A133 TrimUI firmwares (Brick / Brick Pro) */
#if defined(NXT_TUBE_HWDEC) && (defined(NXT_TUBE_ROM_NXREDUX) || defined(NXT_TUBE_ROM_NEXTUI) || (defined(NXT_TUBE_ROM_STOCK) && !defined(NXT_TUBE_DEV_TG5050)))
#define HWDEC_ROW 1
#else
#define HWDEC_ROW 0
#endif
static int group_rows(int g, int *ids) {
    int n = 0;
    for (int i = 0; i < 8 && GROUP_ROWS[g][i] >= 0; i++) { if (GROUP_ROWS[g][i] >= SET_ROWS || (GROUP_ROWS[g][i] == SET_HWDEC && !HWDEC_ROW)) continue; ids[n++] = GROUP_ROWS[g][i]; }
    return n;
}
static bool row_cyclic(int id) { return id <= SET_HOME; }

static struct {
    SDL_Window *win; SDL_Renderer *ren; SDL_Joystick *joy;
    bool quit, hidden;
    Screen screen;
    /* home */
    int tab, sel, focus, navSel; float scroll;
    Feed feed[CH_N];
    /* search */
    int subOverride;          /* this video only: 0 settings, 1 translate, 2 original, 3 off */
    Uint32 osdAskAt, osdGateUntil, homeUpAt; bool osdAsk, osdAskOpen; bool restart; int otaToldState;
    int sleepMode; Uint32 sleepAt; bool sleepFading;   /* sleep timer */   /* firmware OSD (TrimUI Task Manager) */
    char raw[96], query[300]; bool telexOff, rawLiteral; int keySel; bool results; int resultSel; float rscroll;
    int searchFocus, recentSel;
    VideoList found; int searchJob; bool channelView, foundAppend, foundEnd; char searchErr[160]; char resultTitle[160];
    char lastQuery[300], channelId[48];
    /* 2.7 channel page: 0 = its videos, 1 = its playlists, 2 = inside one playlist */
    int stripSel; float stripScroll;
    SDL_FRect zoomView; bool zoomMode; int zoomIx; float panX, panY; Uint32 zoomShownAt;   /* full screen zoom (2.8) */
    Screen backScreen;   /* the browsing screen last shown before the watch page */
    bool plOrdered, plReversed;
    int chanMode, chanPlSel; bool plSaveWhenLoaded, chanFromHome; char chanTitle[160], plId[64], plTitle[200];
    /* library */
    int libTab, libSel; float lscroll;
    /* settings */
    bool loginPanel; int loginState, loginSecs; char loginCode[32], loginUrl[160], loginMsg[200];
    bool custPage; int custSel; float custScroll; int textFor;   /* textFor: keyboard types 1 the app title, 2..5 a keyword tab */
    bool helpPage; int helpSec; float helpScroll, helpWant; int helpMax;   /* Cài đặt › Hướng dẫn phím */
    int setGroup, groupSel;   /* settings: -1 = the list of groups, else inside that group */
    int setSel; float setScroll; bool keyPage; int keySelRow; int capture; Uint32 captureUntil; int confirmRow; Uint32 confirmUntil;
    char iconStatus[160]; int iconState;
    /* playback */
    VideoItem cur; bool hasCur;
    StreamInfo stream; bool streamReady; int resolveJob; char watchErr[160];
    bool extrasPending; Uint32 extrasSince;
    bool hwCrashToast;
    bool force720;                             /* this video moved from 1080p60 to 720p60 because the device could not keep up */    /* like state / SponsorBlock / subtitles: after the video opened */
    VideoList queue; int qpos;
    bool panelDirect;   /* the open panel came from a button beside the player, not from the SELECT menu */
    int btnSel;   /* watch page, focus 2: 0 follow, 1 later, 2 download, 3 quality, 4 speed */
    int watchFocus, nextSel, nextFirst, moreJob, moreStart; char moreQuery[300]; bool moreDone; int moreEmpty; Uint32 moreFailedAt;
    int quality, speedIx;
    bool localPlayback;
    Uint32 lastHistory;
    bool endedHandled;
    /* 2.3.10 player extras */
    int repeat;                 /* 0 off, 1 this video, 2 the list, 3 shuffle */
    double abA, abB;            /* A–B loop (-1 = unset) */
    bool keyLock; int lockTaps; Uint32 lockTapAt;
    int prevQuality;            /* quality before "music mode" */
    unsigned sponsorDone; Uint32 sponsorToastAt;
    int panelFirst;             /* first visible row of a long panel */
    int fDate, fDur, fSort; bool fLive;   /* search filters */
    int ncJob, ncIdx, ncRound;
    char subLocalId[40]; Uint32 subLocalAt;   /* channel just (un)subscribed here: the account's answer lags a few minutes */
    /* 2.4.1 */
    bool loungePanel; char loungeCode[32], loungeMsg[200]; int loungeState; double loungeSeek; Uint32 loungeReportAt; int loungeLastState;
    char accWatchId[16]; Uint32 accPingAt; bool accStarted; int accLastState; double accLastPos, accLastDur;
    VideoList likedList; int likedJob; Uint32 likedAt; bool likedDirty;   /* Library › Đã thích (the Google account's Liked videos) */
    int radioJob; bool radioThenNext; bool fMusic; Uint32 ncNext; int ncNew; int autodlToday, autodlDay;
    /* overlays */
    bool osd; Uint32 osdUntil; Panel panel; int panelSel; bool stats;
    char toast[200]; Uint32 toastUntil; char flash[48]; Uint32 flashUntil;
    bool dialog; int dialogSel;
    bool about;            /* author / donate card */
    Uint32 resolveSince;
    bool seekPending; double seekTarget; int seekTotal; Uint32 seekAt;
    bool screenOff, quick; int quickSel;
    Uint32 volUntil; int lastVol, volExpect; Uint32 volCheckUntil; bool volExternal;
    /* prefetch */
    char hoverId[16]; Uint32 hoverSince; bool prefetched; int hoverJob, warmJob; Uint32 warmAfter;
    /* audio route */
    int usbCard; Uint32 nextUsbPoll; bool bottomSwitched;
    /* kids mode */
    int pinFor; char pin[5]; int pinPos; char pinFirst[5]; Uint32 pinErrUntil; bool pinThenEnable;
    bool settingsUnlocked;
    int kidsLock; bool kidsBreak; Uint32 breakUntil; Uint32 kidsTickAt;
    int kidsPage, kidsSel, kidsListSel; float kidsScroll; bool kidsConfirm; Uint32 kidsConfirmUntil;
    bool wordEntry;
    VideoList kidsPick;
} A;
static void pin_open(int purpose);
enum { PIN_NONE, PIN_NEW1, PIN_NEW2, PIN_SETTINGS, PIN_QUIT, PIN_EXTEND, PIN_HOURS };
static void fmt_minutes(int secs, char *out, size_t n);
/* the parent has opened Settings with the PIN: no lock screen over it */
static bool parent_mode(void) { return (A.screen == SC_SETTINGS || A.screen == SC_KIDS) && A.settingsUnlocked; }

static void chan_savePlaylist(void);
static void zoom_reset(void);
static void playback_key(Key k);
static void chan_playlistLoaded(void);
static void more_results(void);
static void toast(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(A.toast, sizeof(A.toast), T(fmt), ap); va_end(ap);
    A.toastUntil = SDL_GetTicks() + 2600;
}
static void flash(const char *s) { snprintf(A.flash, sizeof(A.flash), "%s", s); A.flashUntil = SDL_GetTicks() + 800; }

static void fmt_time(double sec, char *out, size_t n) {
    long s = sec < 0 ? 0 : (long)sec;
    if (s >= 3600) snprintf(out, n, "%ld:%02ld:%02ld", s / 3600, (s % 3600) / 60, s % 60);
    else snprintf(out, n, "%ld:%02ld", s / 60, s % 60);
}
static void fmt_views(long long v, bool live, char *out, size_t n) {
    bool en = S.lang == 1;
    const char *tail = live ? T("đang xem") : T("lượt xem");
    if (v <= 0) { snprintf(out, n, "%s", live ? T("Trực tiếp") : ""); return; }
    if (v >= 1000000000LL) snprintf(out, n, "%.1f %s %s", v / 1e9, en ? "B" : "T", tail);
    else if (v >= 1000000) snprintf(out, n, "%.1f %s %s", v / 1e6, en ? "M" : "Tr", tail);
    else if (v >= 1000) snprintf(out, n, "%lld %s %s", v / 1000, en ? "K" : "N", tail);
    else snprintf(out, n, "%lld %s", v, tail);
    if (!en) for (char *p = out; *p; p++) if (*p == '.') *p = ',';
}
static SDL_Color avatar_color(const char *s) {
    static const SDL_Color pal[] = {{0x7A,0x4B,0x8F,255},{0x1E,0x5F,0x74,255},{0x2F,0x3A,0x56,255},{0x5B,0x1E,0x6E,255},{0x8A,0x55,0x30,255},{0xA8,0x43,0x2A,255},{0x2E,0x5A,0xA8,255},{0x2F,0x5E,0x46,255}};
    unsigned h = 5381; for (; s && *s; s++) h = h * 33 + (unsigned char)*s;
    return pal[h % 8];
}
static void initials(const char *name, char *out) {
    int k = 0; bool start = true;
    for (const unsigned char *p = (const unsigned char *)name; *p && k < 2; ) {
        int len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : 4;
        if (*p == ' ') { start = true; p++; continue; }
        if (start && (isalnum(*p) || *p >= 0x80)) { memcpy(out, p, len); out += len; k++; start = false; }
        else start = false;
        p += len;
    }
    *out = 0;
}
/* name of the physical button bound to a logical key, for on-screen hints */
static const char *phys_name(int id) {
    static const char *names[] = {"B", "A", "Y", "X", "L1", "R1", "SELECT", "START", "MENU", "L3", "R3", "L4", "R4", "-", "+", "MENU"};
    if (id == 100) return "L2";
    if (id == 101) return "R2";
    if (id >= 0 && id < 16) return names[id];
    return "?";
}
static const char *KN(Key k) { for (int i = 0; i < KM_COUNT; i++) if (KM_KEYS[i] == k) return phys_name(S.keymap[i]); return "?"; }

/* ---------- playback control ---------- */
static bool starts_avc(const char *c) { return !strncmp(c, "avc1", 4) || !strcmp(c, "h264"); }
int g_screen_w = 1024;
static bool sps_scan;          /* SDL has no panel driver: draw on the CPU, scanout.c shows the frames */
static bool saver_active(void);
static const char *search_q(const char *q);
static int pick_video(void) {
    StreamInfo *s = &A.stream;
    if (!s->nvideo) return -1;
    const char *q = QUALITY_ID[A.quality];
    int want = !strcmp(q, "1080") ? 1080 : !strcmp(q, "480") ? 480 : !strcmp(q, "360") ? 360 : 720;
    /* 60 fps when asked (or Auto/1080); a 60 fps video has no 30 fps HD copy, so take it anyway */
    bool allow60 = !strcmp(q, "720p60") || !strcmp(q, "auto") || !strcmp(q, "1080");
#ifdef NXT_TUBE_ROM_DARKOS
    /* 640x480 screen and Cortex-A35 cores: Auto = 480p at 30 fps (same picture, far less work) */
    if (!strcmp(q, "auto")) { want = 480; allow60 = false; }
#endif
    /* CPU drawing (Smart Pro S stock): at most 720p, 30 fps when there is a choice */
    if (sps_scan) { if (want > 720) want = 720; allow60 = !strcmp(q, "720p60"); }
    if (A.force720 && want > 720) { want = 720; allow60 = true; }      /* 1080p 50/60 kept overloading: 720p60 for this video (2.8.3) */
    if (saver_active()) { if (want > 480) want = 480; allow60 = false; }   /* low battery: cool and long-lasting */
    int best = -1, best_key = -1;
    for (int i = 0; i < s->nvideo; i++) {
        StreamFormat *f = &s->video[i];
        if (f->height > want) continue;
        bool hi = f->fps > 30;
        int key = f->height * 4 + (allow60 ? (hi ? 2 : 1) : (hi ? 1 : 2)) + (starts_avc(f->codec) ? 0 : -3);
        if (key > best_key) { best_key = key; best = i; }
    }
    if (best < 0) best = s->nvideo - 1;
    return best;
}
/* live: the HLS quality that matches the chosen quality (same rules as pick_video) */
static int pick_live(void) {
    StreamInfo *s = &A.stream;
    if (!s->nhls) return -1;
    const char *q = QUALITY_ID[A.quality];
    int want = !strcmp(q, "1080") ? 1080 : !strcmp(q, "480") ? 480 : !strcmp(q, "360") ? 360 : 720;
    bool allow60 = !strcmp(q, "720p60") || !strcmp(q, "auto") || !strcmp(q, "1080");
#ifdef NXT_TUBE_ROM_DARKOS
    if (!strcmp(q, "auto")) { want = 480; allow60 = false; }
#endif
    if (sps_scan) { if (want > 720) want = 720; allow60 = !strcmp(q, "720p60"); }
    int best = -1, best_key = -1, low = 0;
    for (int i = 0; i < s->nhls; i++) {
        if (s->hlsv[i].height < s->hlsv[low].height) low = i;
        if (s->hlsv[i].height > want) continue;
        bool hi = s->hlsv[i].fps > 30;
        int key = s->hlsv[i].height * 4 + (allow60 ? (hi ? 2 : 1) : (hi ? 1 : 2));
        if (key > best_key) { best_key = key; best = i; }
    }
    return best >= 0 ? best : low;
}
static bool quality_available(int qi) {
    const char *q = QUALITY_ID[qi];
    if (!strcmp(q, "auto") || !strcmp(q, "audio")) return true;
    if (A.localPlayback) return false;
    for (int i = 0; A.stream.info.live && i < A.stream.nhls; i++) {
        int h = A.stream.hlsv[i].height; bool hi = A.stream.hlsv[i].fps > 30;
        if (!strcmp(q, "1080") && h == 1080) return true;
        if (!strcmp(q, "720p60") && h == 720 && hi) return true;
        if (!strcmp(q, "720") && h == 720) return true;
        if (!strcmp(q, "480") && h == 480) return true;
        if (!strcmp(q, "360") && h == 360) return true;
    }
    for (int i = 0; i < A.stream.nvideo; i++) {
        StreamFormat *f = &A.stream.video[i];
        if (!strcmp(q, "1080") && f->height == 1080) return true;
        if (!strcmp(q, "720p60") && f->height == 720 && f->fps > 30) return true;
        if (!strcmp(q, "720") && f->height == 720 && f->fps <= 30) return true;
        if (!strcmp(q, "480") && f->height == 480) return true;
        if (!strcmp(q, "360") && f->height == 360) return true;
    }
    return false;
}
static void save_history(void) {
    if (!A.hasCur) return;
    PlayerStatus st; Player_status(&st);
    if (st.state == PS_IDLE || st.state == PS_ERROR || st.live) return;
    Store_addHistory(&A.cur, st.position, st.duration > 0 ? st.duration : A.cur.duration);
}
static void subs_restart(void);
static void start_player(double start, bool keep_position) {
    PlayerSource src; memset(&src, 0, sizeof(src));
    bool audio_only = !strcmp(QUALITY_ID[A.quality], "audio") || A.hidden || A.screenOff;
    if (A.localPlayback) {
        src.local_video = Store_downloadPath(A.cur.id, false);
        static char la[1200]; snprintf(la, sizeof(la), "%s", Store_downloadPath(A.cur.id, true)); src.local_audio = la;
        src.audio_only = audio_only;
    } else {
        StreamInfo *s = &A.stream;
        Preview_set(A.cur.id, s->sb);   /* frames load only while you seek */
        src.headers = s->headers; src.user_agent = s->user_agent;
        src.live = s->info.live;
        int vi = pick_video();
        int lv = s->info.live ? pick_live() : -1;
        const char *master = s->hls_master ? s->hls_master : s->hls;
        if (lv >= 0) {
            bool split = s->hlsv[lv].split;
            if (audio_only) {   /* sound only: the sound playlist, or the smallest quality; video not decoded (cool, little data) */
                for (int i = 0; i < s->nhls; i++) if (s->hlsv[i].split == split && (s->hlsv[i].bw < s->hlsv[lv].bw || (s->hlsv[i].bw == s->hlsv[lv].bw && s->hlsv[i].height < s->hlsv[lv].height))) lv = i;
                src.audio_only = true;
            }
            src.video_height = s->hlsv[lv].height; src.video_fps = s->hlsv[lv].fps;
            src.want_height = s->hlsv[lv].height; src.want_fps = s->hlsv[lv].fps; src.want_bw = s->hlsv[lv].bw;
            if (audio_only && split && s->hlsv[lv].audio) src.muxed_url = s->hlsv[lv].audio;
            else if (!split) src.muxed_url = s->hlsv[lv].url;    /* picture + sound in one playlist: open just that one */
            else src.muxed_url = master;                         /* sound kept apart: the master, keeping only this quality */
            src.fallback_url = src.muxed_url != master ? master : NULL;
            if (!src.muxed_url) src.muxed_url = s->hlsv[lv].url;
            Log_msg("live: %dp%s%s%s", s->hlsv[lv].height, s->hlsv[lv].fps > 30 ? "60" : "", split ? " (sound apart)" : "",
                    src.muxed_url == master ? " via master" : audio_only ? " sound only" : "");
        }
        else if (s->info.live && master) { src.muxed_url = master; src.video_height = 720; src.want_height = 720; src.want_fps = 60; }
        else if (vi >= 0 && s->audio.url) {
            StreamFormat *f = &s->video[vi];
            src.video_url = f->url; src.video_size = f->size; src.video_height = f->height; src.video_fps = f->fps; src.video_codec = f->codec; src.video_kbps = f->tbr;
            src.audio_url = s->audio.url; src.audio_size = s->audio.size;
            src.audio_only = audio_only;
        } else if (s->muxed.url) { src.muxed_url = s->muxed.url; src.video_height = s->muxed.height; }
        else if (s->audio.url) { src.audio_url = s->audio.url; src.audio_size = s->audio.size; src.audio_only = true; }
        else { snprintf(A.watchErr, sizeof(A.watchErr), "%s", T("Video không có luồng phát được")); return; }
    }
    src.start = start;
    src.duration_hint = A.cur.duration;
    A.endedHandled = false;
    if (keep_position) Player_switchVideo(&src); else { Player_open(&src); if (!A.extrasPending) subs_restart(); }
    Player_setSpeed(SPEEDS[A.speedIx]);
}
/* where to start: your own spot on this handheld, else where your Google account stopped (phone, web, TV) */
static double resume_at(const VideoItem *v) {
    if (A.loungeSeek > 0) { double t = A.loungeSeek; A.loungeSeek = 0; return t; }   /* the phone said where */
    double p = Store_resumePosition(v->id);
    if (p > 0 || v->live) return p;
    int dur = v->duration;
    if (dur <= 0 && !strcmp(A.cur.id, v->id)) dur = A.cur.duration;
    p = Account_resumeSeconds(v->id, dur);
    if (p <= 0 && v->watched > 0.02f && v->watched < 0.97f && dur > 60) p = v->watched * dur - 3;
    if (p < 15) p = 0;
    if (p > 0) toast("Xem tiếp từ %d:%02d (đã xem trên thiết bị khác)", (int)p / 60, (int)p % 60);
    return p;
}
static void open_video(const VideoItem *v, const VideoList *from, int index) {
    if (!Kids_allowed(v)) { toast("Chế độ trẻ em: video này không được xem"); return; }
    if (K.enabled && Kids_lockReason()) { A.kidsLock = Kids_lockReason(); return; }
    A.seekPending = false; zoom_reset(); A.force720 = false;
    save_history();
    Player_close(); Subs_close(); A.subOverride = 0;
    StreamInfo_free(&A.stream); A.streamReady = false;
    if (A.resolveJob) { Yt_forget(A.resolveJob); A.resolveJob = 0; }
    A.cur = *v; A.hasCur = true; A.watchErr[0] = 0;
    A.abA = A.abB = -1; A.sponsorDone = 0; A.keyLock = false;
    /* like state, SponsorBlock and subtitles wait until the picture is up (2.8.2): their HTTPS
     * handshakes (and a yt-dlp start for subtitles) no longer slow the video being opened */
    A.extrasPending = !v->live; A.extrasSince = SDL_GetTicks();
    Preview_set(NULL, NULL);
    if (from && from != &A.queue) {
        VideoList_copy(&A.queue, from);
        if (A.moreJob) { Yt_forget(A.moreJob); A.moreJob = 0; }
        A.moreQuery[0] = 0; A.moreStart = 0; A.moreDone = false; A.moreEmpty = 0; A.nextFirst = 0;
    }
    A.qpos = index;
    A.watchFocus = 0; A.nextSel = 0; A.panel = PANEL_NONE; A.osd = true; A.osdUntil = SDL_GetTicks() + 3000;
    A.localPlayback = Store_hasDownload(v->id) && !v->live;
    A.lastHistory = SDL_GetTicks();
    if (A.localPlayback) { A.streamReady = true; start_player(resume_at(v), false); return; }
    if (Yt_cachedStream(v->id, &A.stream)) { A.streamReady = true; A.cur = A.stream.info.id[0] ? A.stream.info : *v; start_player(resume_at(v), false); return; }
    A.resolveJob = Yt_resolve(v->id, true); A.resolveSince = SDL_GetTicks();
}
static void play_index(int i) {
    if (i < 0 || i >= A.queue.count) return;
    VideoItem v = A.queue.items[i];
    open_video(&v, &A.queue, i);
}
/* YouTube Music "radio" from the song playing: more songs added after it (then_next: play on) */
static void start_radio(bool then_next) {
    if (!A.hasCur || A.cur.live || A.radioJob) return;
    char q[40]; snprintf(q, sizeof(q), "@radio:%s", A.cur.id);
    A.radioJob = Yt_searchPage(q, 0, 40, false, true); A.radioThenNext = then_next;
    if (!then_next) toast("Đang tạo Mix nhạc từ bài này…");
}
static void radio_poll(void) {
    if (!A.radioJob) return;
    JobState js = Yt_state(A.radioJob);
    if (js != JOB_DONE && js != JOB_FAILED) return;
    VideoList l = {0}; int added = 0;
    if (js == JOB_DONE && Yt_takeList(A.radioJob, &l)) {
        /* keep what is before (and the song itself), then the mix */
        VideoList q = {0};
        for (int i = 0; i <= A.qpos && i < A.queue.count; i++) VideoList_add(&q, &A.queue.items[i]);
        if (A.qpos < 0 || A.qpos >= A.queue.count) { VideoList_add(&q, &A.cur); A.qpos = 0; }
        for (int i = 0; i < l.count; i++) {
            bool dup = false; for (int k = 0; k < q.count; k++) if (!strcmp(q.items[k].id, l.items[i].id)) dup = true;
            if (!dup) { VideoList_add(&q, &l.items[i]); added++; }
        }
        VideoList_clear(&A.queue); A.queue = q; A.moreDone = true;
    }
    VideoList_clear(&l); Yt_forget(A.radioJob); A.radioJob = 0;
    if (!added) { if (!A.radioThenNext) toast("Không tạo được Mix cho bài này"); return; }
    if (A.radioThenNext) play_index(A.qpos + 1);
    else toast("Mix nhạc: thêm %d bài phát tiếp sau bài này", added);
}

/* ---------- display lifecycle ---------- */
#ifdef NXT_TUBE_DEV_TG5050
/* Smart Pro S (A523, stock firmware). The firmware's own SDL (/usr/trimui/lib) could not load
 * the GLES library for a plain GL window ("Could not initialize OpenGL / GLES library"), so the
 * display is opened step by step and the first way that works is kept:
 *   1. GPU as on the Brick           2. GPU with the Mali driver named explicitly
 *   3. GPU through SDL's KMS/DRM     4. CPU drawing (only at the last launch stage)
 * launch.sh runs up to three stages: 0 firmware SDL, 1 system SDL (/usr/lib), 2 firmware SDL
 * plus the CPU fallback; the app exits with code 3 to ask for the next stage. */
static void sps_sdl_log(void *u, int cat, SDL_LogPriority pr, const char *msg) { (void)u; (void)pr; Log_msg("SDL[%d]: %s", cat, msg); }
static int sps_stage(void) { const char *e = getenv("NXT_TUBE_DISPLAY_STAGE"); return e ? atoi(e) : 2; }
static bool sps_try(const char *what, Uint32 flags, Uint32 rflags) {
    int ww = 1280, wh = 720;
    SDL_DisplayMode dm;
    if (!SDL_GetDesktopDisplayMode(0, &dm) && dm.w > 0 && dm.h > 0) { ww = dm.w > dm.h ? dm.w : dm.h; wh = dm.w > dm.h ? dm.h : dm.w; }
    { const char *wsz = getenv("NXT_TUBE_WINDOW"); int x, y; if (wsz && sscanf(wsz, "%dx%d", &x, &y) == 2 && x > 0 && y > 0) { ww = x; wh = y; } }   /* QA */
    A.win = SDL_CreateWindow(APP_NAME, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, ww, wh, flags);
    if (!A.win) { Log_msg("display [%s] %s: window %dx%d: %s", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?", what, ww, wh, SDL_GetError()); return false; }
    A.ren = SDL_CreateRenderer(A.win, -1, rflags | SDL_RENDERER_PRESENTVSYNC);
    if (!A.ren) A.ren = SDL_CreateRenderer(A.win, -1, rflags);
    if (!A.ren) { Log_msg("display [%s] %s: renderer: %s", SDL_GetCurrentVideoDriver(), what, SDL_GetError()); SDL_DestroyWindow(A.win); A.win = NULL; return false; }
    SDL_RendererInfo info; SDL_GetRendererInfo(A.ren, &info);
    Log_msg("display [%s] %s: %dx%d, renderer %s", SDL_GetCurrentVideoDriver(), what, ww, wh, info.name);
    return true;
}
static bool sps_reinit(const char *driver) {
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    if (driver) setenv("SDL_VIDEODRIVER", driver, 1); else unsetenv("SDL_VIDEODRIVER");
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) { Log_msg("display: video driver %s: %s", driver ? driver : "(default)", SDL_GetError()); return false; }
    return true;
}
/* DRM master: only one program may drive the panel. The TrimUI menu (MainUI) may still hold
 * it while it shows its loading spinner; then SDL refuses KMSDRM and falls back to the
 * invisible "offscreen" driver. So: wait for the panel to be free (up to 6 s), note who holds
 * it, and if it never frees up exit with code 4 so launch.sh can park the holder. */
#include <sys/ioctl.h>
#include <dirent.h>
#define NXT_DRM_SET_MASTER _IO('d', 0x1e)
#define NXT_DRM_DROP_MASTER _IO('d', 0x1f)
static void sps_drm_holders(char *out, size_t n, bool save) {
    out[0] = 0;
    char file[1200] = ""; FILE *hf = NULL;
    const char *rt = getenv("NXT_TUBE_RUNTIME_DIR");
    if (save && rt) { snprintf(file, sizeof(file), "%s/drm-holders", rt); hf = fopen(file, "w"); }
    DIR *d = opendir("/proc"); struct dirent *e;
    while (d && (e = readdir(d))) {
        char *end; long pid = strtol(e->d_name, &end, 10);
        if (*end || pid <= 1 || pid == getpid()) continue;
        char fdd[64]; snprintf(fdd, sizeof(fdd), "/proc/%ld/fd", pid);
        DIR *f = opendir(fdd); struct dirent *g; bool has = false;
        while (f && !has && (g = readdir(f))) {
            char lp[96], tgt[128]; snprintf(lp, sizeof(lp), "%s/%s", fdd, g->d_name);
            ssize_t l = readlink(lp, tgt, sizeof(tgt) - 1); if (l <= 0) continue; tgt[l] = 0;
            if (!strncmp(tgt, "/dev/dri/card", 13)) has = true;
        }
        if (f) closedir(f);
        if (!has) continue;
        char cp[64], comm[40] = "?"; snprintf(cp, sizeof(cp), "/proc/%ld/comm", pid);
        FILE *c = fopen(cp, "r"); if (c) { if (fgets(comm, sizeof(comm), c)) comm[strcspn(comm, "\n")] = 0; fclose(c); }
        size_t ol = strlen(out); snprintf(out + ol, n - ol, "%s%s(%ld)", ol ? ", " : "", comm, pid);
        if (hf) fprintf(hf, "%ld %s\n", pid, comm);
    }
    if (d) closedir(d);
    if (hf) fclose(hf);
}
static int sps_drm_wait(void) {      /* 1 free, 0 held by another program, -1 no DRM device */
    char dev[64] = "";
    DIR *d = opendir("/dev/dri"); struct dirent *e;
    while (d && (e = readdir(d))) if (!strncmp(e->d_name, "card", 4) && !dev[0]) snprintf(dev, sizeof(dev), "/dev/dri/%s", e->d_name);
    if (d) closedir(d);
    if (!dev[0]) { Log_msg("display: no /dev/dri/card*"); return -1; }
    char who[400];
    int tries = getenv("NXT_TUBE_DRM_PARKED") ? 15 : 60;    /* already parked: the menu is gone, do not wait long */
    for (int t = 0; t < tries; t++) {
        int fd = open(dev, O_RDWR | O_CLOEXEC);
        if (fd < 0) { Log_msg("display: %s: %s", dev, strerror(errno)); return -1; }
        int r = ioctl(fd, NXT_DRM_SET_MASTER, 0);
        if (!r) ioctl(fd, NXT_DRM_DROP_MASTER, 0);
        close(fd);
        if (!r) { if (t) Log_msg("display: %s free after %.1f s", dev, t / 10.0); return 1; }
        if (t % 10 == 0) { sps_drm_holders(who, sizeof(who), false); Log_msg("display: %s is held by another program (%s), waiting", dev, who[0] ? who : "?"); }
        SDL_Delay(100);
    }
    sps_drm_holders(who, sizeof(who), true);
    if (!who[0]) { Log_msg("display: %s refuses master but no other program has it open: going on", dev); return 1; }
    Log_msg("display: %s still held after %.1f s by %s", dev, tries / 10.0, who);
    return 0;
}
static bool sps_open_display(void) {
    SDL_version v; SDL_GetVersion(&v);
    char drivers[200] = ""; for (int i = 0; i < SDL_GetNumVideoDrivers(); i++) { size_t l = strlen(drivers); snprintf(drivers + l, sizeof(drivers) - l, "%s%s", l ? "," : "", SDL_GetVideoDriver(i)); }
    Log_msg("display: stage %d, SDL %d.%d.%d, driver %s, available %s, LD_LIBRARY_PATH=%s", sps_stage(), v.major, v.minor, v.patch,
            SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?", drivers, getenv("LD_LIBRARY_PATH") ? getenv("LD_LIBRARY_PATH") : "");
    const char *drv = getenv("SDL_VIDEODRIVER");
    if (sps_scan) {
        int w = 1280, h = 720;
        if (!Scanout_open(&w, &h)) return false;
        A.win = SDL_CreateWindow(APP_NAME, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, SDL_WINDOW_HIDDEN);   /* never shown: SDL keeps its events / input */
        A.ren = SDL_CreateSoftwareRenderer(Scanout_surface());
        if (!A.ren) { Log_msg("display: CPU renderer: %s", SDL_GetError()); Scanout_close(); return false; }
        Log_msg("display: CPU drawing straight to the panel, %dx%d", w, h);
        return true;
    }
    if (drv && (!strcmp(drv, "dummy") || !strcmp(drv, "offscreen")) && !getenv("NXT_TUBE_DISPLAY_TEST")) return sps_try("QA", 0, SDL_RENDERER_SOFTWARE);   /* QA */
    Uint32 gl = SDL_WINDOW_SHOWN | SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (sps_try("GPU", gl, SDL_RENDERER_ACCELERATED)) return true;
    static const char *const MALI[][2] = {{"libEGL.so.1", "libGLESv2.so.2"}, {"/usr/lib/libmali.so", "/usr/lib/libmali.so"}, {"/usr/lib/libEGL.so", "/usr/lib/libGLESv2.so"}};
    for (int i = 0; i < 3; i++) {
        if (access(MALI[i][0], R_OK) && MALI[i][0][0] == '/') continue;
        setenv("SDL_VIDEO_EGL_DRIVER", MALI[i][0], 1); setenv("SDL_VIDEO_GL_DRIVER", MALI[i][1], 1);   /* read by SDL_GL_LoadLibrary */
        char what[120]; snprintf(what, sizeof(what), "GPU (%s)", MALI[i][1]);
        if (sps_try(what, gl, SDL_RENDERER_ACCELERATED)) return true;
    }
    unsetenv("SDL_VIDEO_EGL_DRIVER"); unsetenv("SDL_VIDEO_GL_DRIVER");
    /* every other video driver this SDL offers (KMSDRM, mali, fbdev...) */
    char first[32]; snprintf(first, sizeof(first), "%s", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "");
    int nd = SDL_GetNumVideoDrivers(); char names[12][32]; int nn = 0;
    for (int i = 0; i < nd && nn < 12; i++) snprintf(names[nn++], sizeof(names[0]), "%s", SDL_GetVideoDriver(i));
    for (int i = 0; i < nn; i++) {
        const char *d = names[i];
        if (!strcasecmp(d, first) || !strcasecmp(d, "dummy") || !strcasecmp(d, "offscreen") || !strcasecmp(d, "evdev")) continue;
        if (!sps_reinit(d)) continue;
        char what[64]; snprintf(what, sizeof(what), "GPU (%s)", d);
        if (sps_try(what, gl, SDL_RENDERER_ACCELERATED)) return true;
    }
    if (strcmp(SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "", first)) sps_reinit(first[0] ? first : NULL);
    if (sps_stage() < 2) { Log_msg("display: no GPU path in this stage, asking launch.sh for the next one"); return false; }
    {   const char *cur = SDL_GetCurrentVideoDriver(), *vd = getenv("SDL_VIDEODRIVER");
        if (cur && (!strcasecmp(cur, "offscreen") || !strcasecmp(cur, "dummy")) && !(vd && getenv("NXT_TUBE_DISPLAY_TEST"))) { Log_msg("display: no visible driver for CPU drawing"); return false; } }
    /* last resort: the CPU draws (warmer, but the app always opens) */
    if (sps_try("CPU", SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN_DESKTOP, SDL_RENDERER_SOFTWARE)) return true;
    if (sps_try("CPU window", SDL_WINDOW_SHOWN, SDL_RENDERER_SOFTWARE)) return true;
    return false;
}
#endif
static bool create_display(void) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "1");
#if defined(NXT_TUBE_ROM_STOCK) || defined(NXT_TUBE_PW)
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
#else
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
#endif
#ifdef NXT_TUBE_DEV_TG5050
    if (!sps_open_display()) return false;
#else
    const char *drv = getenv("SDL_VIDEODRIVER");
    Uint32 wflags = SDL_WINDOW_SHOWN;
    if (!drv || (strcmp(drv, "dummy") && strcmp(drv, "offscreen"))) wflags |= SDL_WINDOW_OPENGL;
    int ww = SCREEN_W, wh = SCREEN_H;
    { const char *wsz = getenv("NXT_TUBE_WINDOW"); int x, y; if (wsz && sscanf(wsz, "%dx%d", &x, &y) == 2 && x > 0 && y > 0) { ww = x; wh = y; } }   /* QA */
    A.win = SDL_CreateWindow(APP_NAME, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, ww, wh, wflags);
    if (!A.win) { Log_msg("window: %s", SDL_GetError()); return false; }
    A.ren = SDL_CreateRenderer(A.win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!A.ren) A.ren = SDL_CreateRenderer(A.win, -1, 0);
    if (!A.ren) { Log_msg("renderer: %s", SDL_GetError()); return false; }
    SDL_RendererInfo info; SDL_GetRendererInfo(A.ren, &info);
    Log_msg("renderer %s, %d texture formats", info.name, info.num_texture_formats);
#endif
    /* a wider screen gets a wider layout (same height): 16:9 -> 1365 x 768 */
    {   int ow = 0, oh = 0;
        if (!SDL_GetRendererOutputSize(A.ren, &ow, &oh) && ow > 0 && oh > 0 && ow * 100 > oh * 140) {
            g_screen_w = (SCREEN_H * ow + oh / 2) / oh; if (g_screen_w > 1366) g_screen_w = 1366;
        } else g_screen_w = 1024;
        Log_msg("layout %dx%d for a %dx%d screen", SCREEN_W, SCREEN_H, ow, oh);
    }
    SDL_RenderSetLogicalSize(A.ren, SCREEN_W, SCREEN_H);
    SDL_SetRenderDrawBlendMode(A.ren, SDL_BLENDMODE_BLEND);
    SDL_ShowCursor(SDL_DISABLE);
    return true;
}
static void open_joystick(void) {
#ifdef NXT_TUBE_PW
    /* buttons come from evdev by key code (see input_evdev.c) */
    if (!Pad_open()) Log_msg("pad: no input device yet (will rescan)");
    return;
#endif
    SDL_InitSubSystem(SDL_INIT_JOYSTICK);
    if (SDL_NumJoysticks() > 0) A.joy = SDL_JoystickOpen(0);
    Log_msg("joysticks: %d", SDL_NumJoysticks());
}
static void destroy_display(void) {
    Thumbs_releaseTextures(); D_dropTextures(); Player_releaseTexture();
    if (A.ren) SDL_DestroyRenderer(A.ren);
    if (A.win) SDL_DestroyWindow(A.win);
    A.ren = NULL; A.win = NULL;
#ifdef NXT_TUBE_DEV_TG5050
    Scanout_close();               /* give the panel back (the menu redraws it) */
#endif
    if (A.joy) SDL_JoystickClose(A.joy);
    A.joy = NULL;
#ifdef NXT_TUBE_PW
    Pad_close();
#endif
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}
static void go_background(void) {
    Log_msg("background listening");
    A.hidden = true; A.panel = PANEL_NONE; A.dialog = false;
    destroy_display();
    if (A.hasCur && A.streamReady) start_player(0, true);   /* drop the video track, keep the sound */
    D_setRenderer(NULL); Thumbs_setRenderer(NULL);
    Session_visible(false);
    Sys_stockVisible(false);   /* firmware keys back while we are in the background */
#ifdef NXT_TUBE_PW
    Sys_pwVisible(false);
#endif
}
static bool come_back(void) {
    Log_msg("back to foreground");
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) { Log_msg("video init: %s", SDL_GetError()); return false; }
    if (!create_display()) return false;
    open_joystick();
    D_setRenderer(A.ren); Thumbs_setRenderer(A.ren);
    memset(held, 0, sizeof(held));
    A.hidden = false;
    if (A.hasCur && A.streamReady) { start_player(0, true); A.screen = SC_WATCH; }
    Session_visible(true);
    Sys_stockVisible(true);
#ifdef NXT_TUBE_PW
    Sys_pwVisible(true);
#endif
    return true;
}

/* ---------- feeds (infinite) ---------- */
static void feed_queries(int tab, Feed *f) {
    f->nq = 0;
    if (K.enabled) {
        /* kids: the approved channels' own videos, or child-friendly searches (Restricted Mode on) */
        if ((tab == 0 || tab == KCHIPS - 1 || K.approved_only) && K.napproved)
            for (int i = 0; i < K.napproved && f->nq < MAXQ; i++) snprintf(f->q[f->nq++], 128, "@ch:%s", K.approved[i].id);
        if (!f->nq) snprintf(f->q[f->nq++], 128, "%s", KIDS_QUERY[tab]);
        return;
    }
    int id = chip_id(tab);
    /* signed in: YouTube's own home for you, your subscriptions, and what you watched anywhere */
    if (f->fallback && id == CH_SUBS) {
        /* after "Đăng ký" from the account ran out: the newest uploads of those channels (by name), plus the ones followed here */
        const VideoList *ch = Store_channels();
        for (int i = 0; i < ch->count && f->nq < 3; i++) if (ch->items[i].channel_id[0]) snprintf(f->q[f->nq++], 128, "@ch:%s", ch->items[i].channel_id);
        for (int i = 0; i < f->list.count && f->nq < MAXQ; i++) {
            const char *c = f->list.items[i].channel; if (!c[0]) continue;
            bool dup = false; for (int k = 0; k < f->nq; k++) if (!strcasecmp(f->q[k], c)) dup = true;
            if (!dup) snprintf(f->q[f->nq++], 128, "%s", c);
        }
        if (f->nq) return;
    }
    if (Account_signedIn() && !f->fallback && ((id == CH_FORYOU && S.home_mode == 0) || id == CH_SUBS || id == CH_CONT)) {
        snprintf(f->q[f->nq++], 128, "@yt:%s", id == CH_SUBS ? "FEsubscriptions" : id == CH_CONT ? "FEhistory" : "FEwhat_to_watch"); return;
    }
    if (id == CH_CONT) { snprintf(f->q[f->nq++], 128, "@local:continue"); return; }
    if (id >= CH_CUSTOM0) { snprintf(f->q[f->nq++], 128, "%s", S.custom_chip[id - CH_CUSTOM0]); return; }
    if (id == CH_SUBS) {   /* not signed in: the newest videos of the channels you follow here */
        const VideoList *ch = Store_channels();
        for (int i = 0; i < ch->count && f->nq < MAXQ; i++) if (ch->items[i].channel_id[0]) snprintf(f->q[f->nq++], 128, "@ch:%s", ch->items[i].channel_id);
        if (f->nq) return;
    }
    if (id == CH_FORYOU && S.home_mode == 0) {
        /* recommendations from what you searched and watched */
        const VideoList *rec = Store_recentSearches();
        for (int i = 0; i < rec->count && f->nq < 4; i++) snprintf(f->q[f->nq++], 128, "%s", rec->items[i].title);
        char ch[2][128]; int n = Store_recentChannels(ch, 2);
        for (int i = 0; i < n && f->nq < MAXQ; i++) {
            bool dup = false; for (int k = 0; k < f->nq; k++) if (!strcasecmp(f->q[k], ch[i])) dup = true;
            if (!dup) snprintf(f->q[f->nq++], 128, "%s", ch[i]);
        }
    }
    if (!f->nq) snprintf(f->q[f->nq++], 128, "%s", CHIPDEF_QUERY[id < CH_CUSTOM0 ? id : 0]);
}
static bool feed_busy(Feed *f) { for (int i = 0; i < f->njobs; i++) if (f->jobs[i]) return true; return false; }
static void request_page(int tab, bool priority) {
    Feed *f = &A.feed[tab];
    if (feed_busy(f) || f->exhausted) return;
    if (f->page == 0) feed_queries(tab, f);
    if (f->nq == 1 && !strcmp(f->q[0], "@local:continue")) {
        /* not signed in: videos started here and not finished */
        const VideoList *h = Store_history();
        VideoList_clear(&f->list); f->replacing = false;
        for (int i = 0; i < h->count; i++) { double p = Store_historyProgress(i); if (p > 0.02 && p < 0.95) { VideoItem it = h->items[i]; it.watched = (float)p; VideoList_add(&f->list, &it); } }
        f->exhausted = true; f->page = 1;
        if (!f->list.count) snprintf(f->err, sizeof(f->err), "%s", T("Chưa có video xem dở · đăng nhập Google để thấy cả video xem dở trên điện thoại / máy tính"));
        return;
    }
    int per = f->nq > 1 ? 8 : PAGE_ONE;
    f->njobs = 0; f->added = 0; f->err[0] = 0;
    for (int i = 0; i < f->nq; i++)
        f->jobs[f->njobs++] = !strncmp(f->q[i], "@ch:", 4) ? Yt_channelPage(f->q[i] + 4, f->page * per, per)
                                                          : Yt_searchPage(f->q[i], f->page * per, per, chip_newest(tab), priority);
    f->page++;
}
static void feed_key(int tab, char *key, size_t n) {
    int cid = chip_id(tab);
    if (K.enabled) { snprintf(key, n, "ktb%d", tab); return; }
    if (cid >= CH_CUSTOM0) {
        unsigned h = 2166136261u; for (const char *c = S.custom_chip[cid - CH_CUSTOM0]; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
        snprintf(key, n, "cu%08x", h); return;
    }
    snprintf(key, n, "ch%d%s%s", cid, cid == CH_FORYOU && S.home_mode == 0 ? "r" : "", cid <= CH_CONT && Account_signedIn() ? "a" : "");
}
static void load_feed(int tab, bool force) {
    Feed *f = &A.feed[tab];
    if (feed_busy(f)) return;
    int cid = chip_id(tab);
    if (!K.enabled && cid == CH_CONT) {
        if (!Account_signedIn()) { f->page = 0; f->exhausted = false; f->tried = true; request_page(tab, true); return; }
        force = true;   /* watch history moves every time you watch something, here or elsewhere */
    }
    char key[48]; feed_key(tab, key, sizeof(key));
    long long age = 0;
    if (!f->list.count) { Store_loadFeed(key, &f->list, &age); Kids_filter(&f->list); }
    if (force || !f->list.count || age > 1800 || !f->tried) {
        f->tried = true; f->page = 0; f->exhausted = false; f->fallback = false; f->replacing = f->list.count > 0;
        request_page(tab, tab == A.tab);
    }
}
static void reset_feeds(void) {
    for (int t = 0; t < CH_N; t++) { Feed *f = &A.feed[t]; for (int i = 0; i < f->njobs; i++) if (f->jobs[i]) Yt_forget(f->jobs[i]); VideoList_clear(&f->list); memset(f, 0, sizeof(*f)); }
    chips_build();
    if (A.tab >= nchips) A.tab = 0;
    A.sel = 0; A.scroll = 0;
}
static void more_results(void);
static void poll_jobs(void) {
    for (int t = 0; t < CHIPS; t++) {
        Feed *f = &A.feed[t];
        bool any = false;
        for (int i = 0; i < f->njobs; i++) {
            if (!f->jobs[i]) continue;
            JobState s = Yt_state(f->jobs[i]);
            if (s == JOB_DONE) {
                VideoList l = {0};
                if (Yt_takeList(f->jobs[i], &l) && l.count) {
                    if (f->replacing) { VideoList_clear(&f->list); f->replacing = false; if (t == A.tab) { A.sel = 0; A.scroll = 0; } }
                    int before = f->list.count;
                    for (int k = 0; k < l.count; k++) if (Kids_allowed(&l.items[k])) VideoList_add(&f->list, &l.items[k]);
                    f->added += K.enabled ? l.count : f->list.count - before;   /* filtered pages still mean "more exist" */
                }
                VideoList_clear(&l); f->jobs[i] = 0; any = true;
            } else if (s == JOB_FAILED) {
                snprintf(f->err, sizeof(f->err), "%s", Yt_error(f->jobs[i])); Yt_forget(f->jobs[i]); f->jobs[i] = 0; any = true;
            }
        }
        if (any && !feed_busy(f)) {
            if (f->page == 1 && f->list.count && !f->replacing) { char key[48]; feed_key(t, key, sizeof(key)); Store_saveFeed(key, &f->list); }
            if (f->page > 1 && f->added == 0 && !f->err[0]) f->exhausted = true;
            /* "Dành cho bạn" / "Đăng ký" from the account came to an end: keep the list going (endless, like the app) */
            if (!K.enabled && !f->fallback && f->nq == 1 && (!strcmp(f->q[0], "@yt:FEwhat_to_watch") || !strcmp(f->q[0], "@yt:FEsubscriptions")) &&
                f->list.count && (f->exhausted || (f->err[0] && f->page > 1))) {
                Log_msg("feed %s ended at %d videos: continuing with suggestions", f->q[0], f->list.count);
                f->fallback = true; f->exhausted = false; f->err[0] = 0; f->page = 0;
            }
            f->replacing = false;
        }
    }
    if (A.searchJob) {
        JobState s = Yt_state(A.searchJob);
        if (s == JOB_DONE) {
            VideoList l = {0}; Yt_takeList(A.searchJob, &l);
            if (!A.foundAppend) { VideoList_clear(&A.found); A.resultSel = 0; }
            int before = A.found.count;
            for (int k = 0; k < l.count; k++) if (Kids_allowed(&l.items[k])) VideoList_add(&A.found, &l.items[k]);
            if (A.foundAppend && A.found.count == before) A.foundEnd = true;
            int got = l.count;
            VideoList_clear(&l); A.searchJob = 0;
            if (!A.found.count) snprintf(A.searchErr, sizeof(A.searchErr), "%s", T(A.channelView && A.chanMode == 1 ? "Kênh này chưa có danh sách phát" : "Không tìm thấy video nào"));
            if (A.channelView && A.chanMode == 2) {   /* a playlist is read to its end (in pages of 50), then put in watching order */
                if (got < 50 || A.found.count >= 300) A.foundEnd = true;
                if (!A.foundEnd) more_results(); else chan_playlistLoaded();
            }
            if (A.channelView && A.chanMode == 1 && !A.foundAppend && A.chanPlSel > 0 && A.chanPlSel < A.found.count) { A.resultSel = A.chanPlSel; A.chanPlSel = 0; }
        } else if (s == JOB_FAILED) {
            snprintf(A.searchErr, sizeof(A.searchErr), "%s", Yt_error(A.searchJob)); Yt_forget(A.searchJob); A.searchJob = 0; if (A.foundAppend) A.foundEnd = true;
            if (A.channelView && A.chanMode == 2 && A.found.count) chan_playlistLoaded();
        }
    }
    if (A.resolveJob) {
        JobState s = Yt_state(A.resolveJob);
        if (s == JOB_DONE) {
            StreamInfo si; memset(&si, 0, sizeof(si));
            if (Yt_takeStream(A.resolveJob, &si)) {
                StreamInfo_free(&A.stream); A.stream = si; A.streamReady = true;
                VideoItem keep = A.cur; A.cur = si.info;
                if (!A.cur.title[0]) A.cur = keep;
                if (!A.cur.channel_id[0]) snprintf(A.cur.channel_id, sizeof(A.cur.channel_id), "%s", keep.channel_id);
                if (!quality_available(A.quality) && strcmp(QUALITY_ID[A.quality], "audio")) A.quality = 0;
                start_player(resume_at(&A.cur), false);
            }
            A.resolveJob = 0;
        } else if (s == JOB_FAILED) { snprintf(A.watchErr, sizeof(A.watchErr), "%s", Yt_error(A.resolveJob)); Yt_forget(A.resolveJob); A.resolveJob = 0; }
    }
}

/* ---------- navigation ---------- */
static const VideoList *library_list(void) {
    if (A.libTab == 4 + PL_count()) return &A.likedList;
    if (A.libTab >= 4) return PL_list(A.libTab - 4);
    return A.libTab == 0 ? Store_history() : A.libTab == 1 ? Store_later() : A.libTab == 2 ? Store_channels() : Store_downloads();
}
static int current_section(void) {
    switch (A.screen) {
        case SC_HOME: return 0;
        case SC_SEARCH: return A.channelView ? 2 : 1;
        case SC_LIBRARY: return A.libTab == 2 ? 2 : 3;
        case SC_SETTINGS: case SC_KIDS: return 4;
        default: return 0;
    }
}
static void open_search(void) { if (A.screen != SC_KIDS) A.wordEntry = false; A.screen = SC_SEARCH; A.results = false; A.channelView = false; A.searchFocus = 0; if (A.keySel < 0 || A.keySel >= 40) A.keySel = 10; }
static void icon_state(void);
static void go_section(int s) {
    A.panel = PANEL_NONE;
    switch ((s + 5) % 5) {
        case 0: A.screen = SC_HOME; A.focus = 0; break;
        case 1: open_search(); break;
        case 2: A.screen = SC_LIBRARY; A.libTab = 2; A.libSel = 0; A.lscroll = 0; break;
        case 3: A.screen = SC_LIBRARY; if (A.libTab == 2) A.libTab = 0; A.libSel = 0; A.lscroll = 0; break;
        case 4:
            if (K.enabled && !A.settingsUnlocked) { pin_open(PIN_SETTINGS); break; }
            A.screen = SC_SETTINGS; A.keyPage = false; A.custPage = false; A.helpPage = false; A.capture = -1; icon_state(); break;
    }
    (void)0;
    if ((s + 5) % 5 != 4) A.settingsUnlocked = false;
}
static void grid_move(Key k, int *sel, int count, int *focus_out_up, int *focus_out_down) {
    if (count <= 0) { if (k == K_UP && focus_out_up) *focus_out_up = 1; if (k == K_DOWN && focus_out_down) *focus_out_down = 1; return; }
    const int gc = GCOLS;
    if (k == K_LEFT && *sel % gc > 0) (*sel)--;
    else if (k == K_RIGHT && *sel % gc < gc - 1 && *sel + 1 < count) (*sel)++;
    else if (k == K_UP) { if (*sel >= gc) *sel -= gc; else if (focus_out_up) *focus_out_up = 1; }
    else if (k == K_DOWN) { if (*sel + gc < count) *sel += gc; else if (*sel / gc < (count - 1) / gc) *sel = count - 1; else if (focus_out_down) *focus_out_down = 1; }
}
static bool is_playing(void) {
    PlayerStatus st; Player_status(&st);
    return A.hasCur && (st.state == PS_PLAYING || st.state == PS_BUFFERING || st.state == PS_LOADING || (A.resolveJob && st.state == PS_IDLE));
}
/* ---------- sleep timer ---------- */
static const int SLEEP_MIN[] = {0, 15, 30, 45, 60, 90, -1};   /* -1: at the end of this video */
#define SLEEP_N 7
static bool sleep_quits(void) { return !S.sleep_pause && !(K.enabled && !parent_mode()); }   /* kids mode: never leaves the app without the PIN */
static void sleep_label(char *out, size_t n) {
    if (!A.sleepMode) { snprintf(out, n, "%s", T("Tắt")); return; }
    if (SLEEP_MIN[A.sleepMode] < 0) { snprintf(out, n, "%s", T("Hết video này")); return; }
    Uint32 now = SDL_GetTicks(); int left = (Sint32)(A.sleepAt - now) > 0 ? (int)((A.sleepAt - now + 999) / 1000) : 0;
    snprintf(out, n, T("còn %d:%02d"), left / 60, left % 60);
}
static void sleep_set(int mode) {
    A.sleepMode = mode; A.sleepFading = false; Player_setFade(1);
    Uint32 unit = getenv("NXT_TUBE_SLEEP_SECONDS") ? 1000u : 60000u;   /* QA: minutes become seconds */
    A.sleepAt = SLEEP_MIN[mode] > 0 ? SDL_GetTicks() + SLEEP_MIN[mode] * unit : 0;
    if (!mode) toast("Đã tắt hẹn giờ");
    else if (SLEEP_MIN[mode] < 0) toast(sleep_quits() ? "Hết video này sẽ thoát app" : "Hết video này sẽ dừng phát");
    else toast(sleep_quits() ? "Thoát app sau %d phút" : "Dừng phát sau %d phút", SLEEP_MIN[mode]);
    Log_msg("sleep timer: %s", mode ? (SLEEP_MIN[mode] < 0 ? "end of video" : "set") : "off");
}
static void sleep_fire(void) {
    bool quit = sleep_quits();
    Log_msg("sleep timer: time is up, %s", quit ? "quitting" : "pausing");
    A.sleepMode = 0; A.sleepAt = 0; A.sleepFading = false;
    if (quit) { save_history(); Store_save(); A.quit = true; return; }
    Player_setPaused(true); Player_setFade(1);
    toast("Hẹn giờ: đã dừng phát");
}
static void sleep_tick(Uint32 now) {
    if (!A.sleepMode || !A.sleepAt) return;
    Sint32 left = (Sint32)(A.sleepAt - now);
    if (left <= 0) { sleep_fire(); return; }
    /* the last 30 s: the sound fades out instead of stopping dead */
    if (left < 30000) { A.sleepFading = true; Player_setFade(left / 30000.0f); }
    else if (A.sleepFading) { A.sleepFading = false; Player_setFade(1); }
}
static void request_quit(void) {
    if (K.enabled) { pin_open(PIN_QUIT); return; }   /* kids mode: leaving the app needs the parent */
    A.quit = true;
}
static void leave_home(void) {
    if (is_playing()) { A.dialog = true; A.dialogSel = 0; }
    else request_quit();
}
void Telex_convert(const char *raw, char *out, size_t cap);
static void update_query(void) {
    if (A.telexOff || A.rawLiteral) snprintf(A.query, sizeof(A.query), "%s", A.raw);
    else Telex_convert(A.raw, A.query, sizeof(A.query));
}
static void run_search(const char *q) {
    char buf[300]; snprintf(buf, sizeof(buf), "%s", q);
    char *s = buf; while (*s == ' ') s++;
    if (!*s) { toast("Gõ từ khóa trước khi tìm"); return; }
    if (Kids_queryBlocked(s)) { toast("Chế độ trẻ em: từ khóa này bị chặn"); return; }
    Store_addSearch(s); Store_save();
    VideoList_clear(&A.found); A.searchErr[0] = 0; A.foundAppend = false; A.foundEnd = false;
    if (A.searchJob) Yt_forget(A.searchJob);
    A.searchJob = Yt_searchPage(search_q(s), 0, PAGE_ONE, false, true);
    snprintf(A.lastQuery, sizeof(A.lastQuery), "%s", s);
    snprintf(A.resultTitle, sizeof(A.resultTitle), T("Kết quả cho “%s”"), s); A.channelView = false;
    A.screen = SC_SEARCH; A.results = true; A.resultSel = 0; A.rscroll = 0;
}
static void chan_arg(char *out, size_t n) {
    if (A.chanMode == 2) snprintf(out, n, "PL:%s", A.plId);
    else snprintf(out, n, "%s%s", A.channelId, A.chanMode == 1 ? "/playlists" : "");
}
/* the channel page shows another of its lists (videos / playlists / one playlist) */
static void chan_load(void) {
    char arg[160]; chan_arg(arg, sizeof(arg));
    VideoList_clear(&A.found); A.searchErr[0] = 0; A.foundAppend = false; A.foundEnd = false;
    if (A.searchJob) Yt_forget(A.searchJob);
    A.searchJob = Yt_channelPage(arg, 0, A.chanMode ? 50 : PAGE_ONE);
    if (A.chanMode == 2) snprintf(A.resultTitle, sizeof(A.resultTitle), "%s", A.plTitle);
    else snprintf(A.resultTitle, sizeof(A.resultTitle), T("Kênh %s"), A.chanTitle);
    A.resultSel = 0; A.rscroll = 0; A.plOrdered = false; A.plReversed = false;
}
/* keep a channel's playlist in the Library as one of the user's own playlists */
static void chan_savePlaylist(void) {
    if (!A.found.count) return;
    char name[48]; snprintf(name, sizeof(name), "%s", A.plTitle);
    size_t n = strlen(name); while (n > 0 && ((unsigned char)name[n] & 0xC0) == 0x80) n--;   /* not in the middle of a letter */
    if (n < strlen(A.plTitle)) name[n] = 0;
    for (int i = 0; i < PL_count(); i++) if (!strcmp(PL_name(i), name)) { toast("Bộ này đã có trong Thư viện"); return; }
    int i = PL_create(name);
    if (i < 0) { toast("Thư viện đã đủ danh sách phát · xóa bớt một danh sách rồi lưu lại"); return; }
    int added = 0;
    for (int k = 0; k < A.found.count; k++) if (!A.found.items[k].pl_id[0] && PL_toggle(i, &A.found.items[k])) added++;
    toast("Đã lưu vào Thư viện: %d video", added);
}
static void chan_reverse(void) {
    for (int i = 0, j = A.found.count - 1; i < j; i++, j--) { VideoItem t = A.found.items[i]; A.found.items[i] = A.found.items[j]; A.found.items[j] = t; }
    A.plReversed = !A.plReversed; A.resultSel = 0; A.rscroll = 0;
}
/* the episode number a title starts with or names ("Phần 12 | …", "Tập 3", "#7"): -1 if none */
static int title_number(const char *t) {
    for (const char *p = t; *p; p++) if (*p >= '0' && *p <= '9') { long n = strtol(p, NULL, 10); return n >= 0 && n < 100000 ? (int)n : -1; }
    return -1;
}
/* all the episodes are here. Many channels list the newest first (26, 25, … 1): turn those round, so
 * episode 1 is on top and "next" really is the next episode. Y turns it back. */
static void chan_playlistLoaded(void) {
    if (!A.plOrdered) {
        A.plOrdered = true;
        int up = 0, down = 0, prev = -1, numbered = 0;
        for (int i = 0; i < A.found.count; i++) {
            int n = title_number(A.found.items[i].title); if (n < 0) continue;
            numbered++;
            if (prev >= 0) { if (n > prev) up++; else if (n < prev) down++; }
            prev = n;
        }
        if (A.found.count >= 3 && numbered * 10 >= A.found.count * 7 && down >= 2 && down > up * 4) {
            chan_reverse();
            toast("Bộ này xếp tập mới trước · đã đảo lại để xem từ tập đầu (Y để đổi)");
            Log_msg("playlist %s: newest first (%d down, %d up of %d), reversed", A.plId, down, up, A.found.count);
        }
    }
    if (A.plSaveWhenLoaded) { A.plSaveWhenLoaded = false; chan_savePlaylist(); }
}
static void more_results(void) {
    if (A.searchJob || A.foundEnd || !A.found.count) return;
    A.foundAppend = true;
    if (A.channelView) { char arg[160]; chan_arg(arg, sizeof(arg)); A.searchJob = Yt_channelPage(arg, A.found.count, A.chanMode ? 50 : 20); }
    else A.searchJob = Yt_searchPage(search_q(A.lastQuery), A.found.count, 20, false, true);
}
/* ---------- phone remote (YouTube app "Link with TV code") ---------- */
static void screen_wake(void);
static void lounge_tick(Uint32 now, const PlayerStatus *st) {
    if (!S.lounge) return;
    LoungeCmd c;
    while (Lounge_take(&c)) {
        switch (c.kind) {
            case LC_PLAYLIST: {
                VideoList q = {0}; int idx = 0, n = 0;
                char ids[2048]; snprintf(ids, sizeof(ids), "%s", c.ids[0] ? c.ids : c.video);
                for (char *save = NULL, *t = strtok_r(ids, ",", &save); t && n < 200; t = strtok_r(NULL, ",", &save), n++) {
                    VideoItem v; memset(&v, 0, sizeof(v)); snprintf(v.id, sizeof(v.id), "%s", t);
                    snprintf(v.title, sizeof(v.title), "%s", T("Video từ điện thoại"));
                    if (!strcmp(t, c.video)) idx = q.count;
                    VideoList_add(&q, &v);
                }
                if (!q.count) break;
                if (A.hasCur && !strcmp(A.cur.id, c.video)) { if (c.time > 0) Player_seek(c.time); VideoList_clear(&q); break; }
                A.loungeSeek = c.time > 1 ? c.time : 0;
                if (A.screenOff) screen_wake();
                if (A.hidden) A.hidden = false;
                VideoList_clear(&A.queue); A.queue = q; A.moreDone = true;
                play_index(idx);
                A.screen = SC_WATCH;
                break; }
            case LC_PLAY: if (st->state == PS_PAUSED) Player_togglePause(); break;
            case LC_PAUSE: if (st->state == PS_PLAYING) Player_togglePause(); break;
            case LC_SEEK: if (A.hasCur && !st->live) Player_seek(c.time); break;
            case LC_NEXT: play_index(A.qpos + 1); break;
            case LC_PREV: play_index(A.qpos - 1); break;
            case LC_STOP: if (st->state == PS_PLAYING) Player_togglePause(); break;
            case LC_CONNECTED: toast("Điện thoại %s đã kết nối · chọn video trên điện thoại để phát", c.who); break;
            case LC_DISCONNECTED: toast("Điện thoại đã ngắt kết nối"); break;
        }
    }
    /* tell the phone what plays: on a change, and every 5 s while playing */
    if (A.hasCur) {
        int ls = st->state == PS_PLAYING ? 1 : st->state == PS_PAUSED ? 2 : st->state == PS_ENDED ? 0 : 3;
        if (ls != A.loungeLastState || (ls == 1 && (Sint32)(now - A.loungeReportAt) >= 0)) {
            Lounge_report(A.cur.id, ls, st->position, st->duration, 100);
            A.loungeLastState = ls; A.loungeReportAt = now + 5000;
        }
    }
}
/* ---------- new uploads of followed channels (badge + optional download while charging) ---------- */
#define NC_MAX 500
static struct { char cid[40], latest[16], seen[16]; int fresh; } nc[NC_MAX];
static int nnc; static bool nc_loaded, nc_dirty;
static void nc_path(char *p, size_t n) { snprintf(p, n, "%s/channel-news.json", paths.data); }
static void nc_load(void) {
    if (nc_loaded) return;
    nc_loaded = true;
    char p[1300]; nc_path(p, sizeof(p));
    JSON_Value *r = json_parse_file(p); JSON_Array *a = json_value_get_array(r);
    for (size_t i = 0; a && i < json_array_get_count(a) && nnc < NC_MAX; i++) {
        JSON_Object *o = json_array_get_object(a, i); const char *c = json_object_get_string(o, "c");
        if (!c) continue;
        snprintf(nc[nnc].cid, 40, "%s", c);
        snprintf(nc[nnc].latest, 16, "%s", json_object_get_string(o, "l") ? json_object_get_string(o, "l") : "");
        snprintf(nc[nnc].seen, 16, "%s", json_object_get_string(o, "s") ? json_object_get_string(o, "s") : "");
        nc[nnc].fresh = (int)json_object_get_number(o, "n"); nnc++;
    }
    json_value_free(r);
}
static void nc_save(void) {
    if (!nc_dirty) return;
    nc_dirty = false;
    JSON_Value *r = json_value_init_array();
    for (int i = 0; i < nnc; i++) {
        JSON_Value *v = json_value_init_object(); JSON_Object *o = json_value_get_object(v);
        json_object_set_string(o, "c", nc[i].cid); json_object_set_string(o, "l", nc[i].latest); json_object_set_string(o, "s", nc[i].seen); json_object_set_number(o, "n", nc[i].fresh);
        json_array_append_value(json_value_get_array(r), v);
    }
    char p[1300], t[1360]; nc_path(p, sizeof(p)); snprintf(t, sizeof(t), "%s.tmp", p);
    if (json_serialize_to_file(r, t) == JSONSuccess) rename(t, p);
    json_value_free(r);
}
static int nc_find(const char *cid, bool add) {
    nc_load();
    for (int i = 0; i < nnc; i++) if (!strcmp(nc[i].cid, cid)) return i;
    if (!add || nnc >= NC_MAX) return -1;
    memset(&nc[nnc], 0, sizeof(nc[0])); snprintf(nc[nnc].cid, 40, "%s", cid); return nnc++;
}
static int channel_new(const char *cid) { if (!S.newbadge || !cid || !*cid) return 0; int i = nc_find(cid, false); return i >= 0 ? nc[i].fresh : 0; }
/* 2.7: the row of subscribed channels over the Subscriptions feed (as on youtube.com): those with new
 * videos first. Rebuilt every few seconds, not every frame. */
#define STRIP_MAX 14
static int strip_idx[STRIP_MAX], strip_n; static Uint32 strip_at;
static bool strip_on(void) { return !K.enabled && chip_id(A.tab) == CH_SUBS && Store_channels()->count > 0; }
static int strip_count(void) {
    Uint32 now = SDL_GetTicks();
    if (strip_at && now - strip_at < 3000) return strip_n;
    const VideoList *ch = Store_channels(); strip_n = 0; strip_at = now ? now : 1;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < ch->count && strip_n < STRIP_MAX; i++) if ((channel_new(ch->items[i].channel_id) > 0) == (pass == 0)) strip_idx[strip_n++] = i;
    return strip_n;
}
static int channels_new_total(void) {
    if (!S.newbadge) return 0;
    const VideoList *ch = Store_channels(); int t = 0;
    for (int i = 0; i < ch->count; i++) t += channel_new(ch->items[i].channel_id);
    return t;
}
static void channel_seen(const char *cid) {
    int i = nc_find(cid, false);
    if (i >= 0 && (nc[i].fresh || strcmp(nc[i].seen, nc[i].latest))) { snprintf(nc[i].seen, 16, "%s", nc[i].latest); nc[i].fresh = 0; nc_dirty = true; nc_save(); }
}
static void newvideo_tick(Uint32 now) {
    if (!S.newbadge && !S.autodl) return;
    if (A.ncJob) {
        JobState js = Yt_state(A.ncJob);
        if (js != JOB_DONE && js != JOB_FAILED) return;
        VideoList l = {0};
        if (js == JOB_DONE && Yt_takeList(A.ncJob, &l) && l.count) {
            int i = A.ncIdx < Store_channels()->count ? nc_find(Store_channels()->items[A.ncIdx].channel_id, true) : -1;
            if (i >= 0) {
                int fresh = 0;
                if (!nc[i].seen[0]) snprintf(nc[i].seen, 16, "%s", l.items[0].id);   /* first check: nothing is "new" yet */
                else { fresh = l.count; for (int k = 0; k < l.count; k++) if (!strcmp(l.items[k].id, nc[i].seen)) { fresh = k; break; } }
                if (fresh > nc[i].fresh) A.ncNew += fresh - nc[i].fresh;
                if (strcmp(nc[i].latest, l.items[0].id) || nc[i].fresh != fresh) nc_dirty = true;
                snprintf(nc[i].latest, 16, "%s", l.items[0].id); nc[i].fresh = fresh;
                /* charging on Wi-Fi: keep the newest one for offline viewing (≤ 480p, ≤ 5 a day) */
                SysStatus ss; Sys_status(&ss);
                time_t tn = time(NULL); int day = (int)(tn / 86400);
                if (day != A.autodlDay) { A.autodlDay = day; A.autodlToday = 0; }
                if (S.autodl && fresh > 0 && ss.plugged && ss.wifi > 0 && A.autodlToday < 5 && !Download_busy() && !l.items[0].live && !Store_hasDownload(l.items[0].id)) {
                    VideoItem v = l.items[0]; if (!v.channel_id[0]) snprintf(v.channel_id, sizeof(v.channel_id), "%s", nc[i].cid);
                    if (Download_start(&v, 480, DL_VIDEO)) { A.autodlToday++; Log_msg("autodl %s (%s)", v.id, v.title); }
                }
            }
        }
        VideoList_clear(&l); Yt_forget(A.ncJob); A.ncJob = 0;
        A.ncIdx++; A.ncRound++; A.ncNext = now + 4000;   /* gently, one channel at a time */
        return;
    }
    static bool started;
    if (!started) { started = true; A.ncNext = now + 180000; return; }   /* first round 3 minutes after start, when the app has settled */
    if ((Sint32)(now - A.ncNext) < 0) return;
    const VideoList *ch = Store_channels();
    /* a long list (an account's subscriptions) is checked 40 channels a round, carrying on next round:
     * a few minutes of light work every 2 h however many channels there are */
    if (A.ncIdx >= ch->count || !ch->count || A.ncRound >= 40) {
        if (A.ncRound && A.ncNew > 0 && S.newbadge) toast("Có %d video mới từ kênh bạn theo dõi · xem ở tab Kênh", A.ncNew);
        if (A.ncRound) { nc_save(); A.ncNew = 0; }
        if (A.ncIdx >= ch->count) A.ncIdx = 0;
        A.ncRound = 0; A.ncNext = now + (S.autodl ? 30 : 120) * 60000u;   /* every 2 h (30 min when auto-download is on) */
        return;
    }
    SysStatus ss; Sys_status(&ss);
    PlayerStatus ps; Player_status(&ps);
    /* not while a video plays or opens, nor while YouTube asks to slow down: this is the least urgent work */
    bool busy = A.resolveJob || ps.state == PS_LOADING || ps.state == PS_BUFFERING || (ps.state == PS_PLAYING && !ps.audio_only);
    if (ss.wifi <= 0 || A.hidden || busy || Yt_throttled()) { A.ncNext = now + 30000; return; }
    const char *cid = ch->items[A.ncIdx].channel_id;
    if (!cid[0]) { A.ncIdx++; return; }
    A.ncJob = Yt_channelPage(cid, 0, 6);
}
static void open_channel(const VideoItem *c) {
    channel_seen(c->channel_id);
    if (K.enabled && K.approved_only && !Kids_approved(c->channel_id)) { toast("Chế độ trẻ em: kênh này chưa được duyệt"); return; }
    VideoList_clear(&A.found); A.searchErr[0] = 0; A.foundAppend = false; A.foundEnd = false;
    snprintf(A.channelId, sizeof(A.channelId), "%s", c->channel_id);
    if (A.searchJob) Yt_forget(A.searchJob);
    A.searchJob = Yt_channelPage(c->channel_id, 0, PAGE_ONE);
    snprintf(A.resultTitle, sizeof(A.resultTitle), T("Kênh %s"), c->title); A.channelView = true;
    snprintf(A.chanTitle, sizeof(A.chanTitle), "%s", c->title); A.chanMode = 0; A.chanPlSel = 0; A.plSaveWhenLoaded = false; A.chanFromHome = false;
    A.screen = SC_SEARCH; A.results = true; A.resultSel = 0; A.rscroll = 0;
}
static void open_panel(Panel p) {
    A.panelFirst = 0;
    A.panel = p; A.osd = true;
    if (p == PANEL_QUALITY) A.panelSel = A.quality;
    else if (p == PANEL_SPEED) A.panelSel = A.speedIx;
    else A.panelSel = 0;
    if (p == PANEL_CHAPTERS) { PlayerStatus st; Player_status(&st); for (int i = 0; i < A.stream.nchap; i++) if (A.stream.chap[i].t <= st.position + 0.5) A.panelSel = i; }
}
static int chapter_at(double pos) { int c = -1; for (int i = 0; i < A.stream.nchap; i++) if (A.stream.chap[i].t <= pos + 0.3) c = i; return c; }
/* Tùy chọn video (SELECT): ids keep their old numbers (0-8), 2.3.10 adds 9-16 */
enum { OPT_QUALITY, OPT_SPEED, OPT_BG, OPT_LATER, OPT_FOLLOW, OPT_DOWNLOAD, OPT_STATS, OPT_SUBS, OPT_SLEEP,
       OPT_REPEAT, OPT_AB, OPT_CHAPTERS, OPT_BOOST, OPT_LOCK, OPT_MUSIC, OPT_PLAYLIST, OPT_SKIP, OPT_LIKE, OPT_SCREENOFF, OPT_RADIO, OPT_FILL, OPT_ZOOM };
/* full screen: "Mặc định" (the whole picture) <-> "Lấp đầy màn hình" (zoomed to cover the panel) */
static void video_fill_toggle(void) {
    S.vfill = !S.vfill; Settings_save(); A.panX = A.panY = 0;
    toast(S.vfill ? "Lấp đầy màn hình" : "Mặc định · đủ khung hình");
}
/* 2.8 Zoom (full screen, like pinch-to-zoom on a phone): R1 / L1 zoom in / out by steps, the D-pad moves
 * the view to the part worth looking at, X puts it back, B is done. Kept for the video, reset by the next. */
static const float ZOOM_STEP[] = {1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f};
#define ZOOM_N 6
static void zoom_reset(void) { A.zoomIx = 0; A.panX = A.panY = 0; A.zoomMode = false; }
static void zoom_key(Key k) {
    if (k == K_R1 && A.zoomIx < ZOOM_N - 1) A.zoomIx++;
    else if (k == K_L1 && A.zoomIx > 0) { A.zoomIx--; if (!A.zoomIx && !S.vfill) A.panX = A.panY = 0; }
    else if (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN) {
        float *p = k == K_LEFT || k == K_RIGHT ? &A.panX : &A.panY, d = (k == K_LEFT || k == K_UP) ? -0.2f : 0.2f;
        *p += d; if (*p < -1) *p = -1; if (*p > 1) *p = 1;
    }
    else if (k == K_X) { A.zoomIx = 0; A.panX = A.panY = 0; }
    else if (k == K_B) { A.zoomMode = false; return; }
    else if (k == K_A || k == K_START || k == K_SELECT || k == K_L2 || k == K_R2) { playback_key(k); return; }
    A.zoomShownAt = SDL_GetTicks();
}
static int opt_list(int *ids) {
    int n = 0;
    ids[n++] = OPT_QUALITY; ids[n++] = OPT_SPEED; ids[n++] = OPT_FILL; ids[n++] = OPT_ZOOM; ids[n++] = OPT_SUBS;
    if (A.stream.nchap && !A.cur.live) ids[n++] = OPT_CHAPTERS;
    ids[n++] = OPT_MUSIC; ids[n++] = OPT_SCREENOFF;
    if (!A.cur.live) ids[n++] = OPT_RADIO;
    ids[n++] = OPT_REPEAT;
    if (!A.cur.live) ids[n++] = OPT_AB;
    ids[n++] = OPT_BOOST; ids[n++] = OPT_SLEEP; ids[n++] = OPT_LOCK;
    if (Account_signedIn()) ids[n++] = OPT_LIKE;
    ids[n++] = OPT_PLAYLIST; ids[n++] = OPT_DOWNLOAD; ids[n++] = OPT_LATER; ids[n++] = OPT_FOLLOW;
    ids[n++] = OPT_BG; ids[n++] = OPT_STATS;
    return n;
}
static int options_count(void) { int ids[24]; return opt_list(ids); }
static int opt_id(int i) { int ids[24], n = opt_list(ids); return i >= 0 && i < n ? ids[i] : OPT_STATS; }
static const char *REPEAT_LABEL[4] = {"Tắt", "Lặp video này", "Lặp cả danh sách", "Phát ngẫu nhiên"};
static const char *DL_LABEL[DL_KINDS] = {"Video 720p (trong app)", "Video + lưu file MP4", "Nhạc M4A (AAC, gốc)", "Nhạc Opus (gốc, nhẹ)", "Nhạc MP3 128 kbps"};
static const char *DL_NOTE[DL_KINDS] = {"Thư viện › Đã tải · xem không cần mạng", "Thêm file “Tên video.mp4” trong thư mục NXT Tube", "Không chuyển đổi · chất lượng như YouTube", "Không chuyển đổi · file nhỏ nhất", "Chuyển đổi trên máy · hợp mọi loa / xe hơi"};
static const char *FDATE[6] = {"Bất kỳ", "1 giờ qua", "Hôm nay", "Tuần này", "Tháng này", "Năm nay"};
static const char *FDUR[4] = {"Bất kỳ", "Dưới 4 phút", "4 – 20 phút", "Trên 20 phút"};
static const char *FSORT[4] = {"Liên quan", "Mới nhất", "Nhiều lượt xem", "Đánh giá cao"};
static int panel_rows(void) {
    switch (A.panel) {
        case PANEL_QUALITY: return NQ;
        case PANEL_SPEED: return NS;
        case PANEL_DOWNLOAD: return DL_KINDS;
        case PANEL_PLAYLIST: return PL_count() + (PL_count() < PL_LIMIT ? 1 : 0);
        case PANEL_CHAPTERS: return A.stream.nchap;
        case PANEL_FILTER: return 6;
        default: return options_count();
    }
}
/* search filters as YouTube's "params" (protobuf: 1 sort, 2 {1 date, 2 type, 3 length, 8 live}) */
static const char *search_q(const char *q) {
    static char out[400];
    if (A.fMusic) { snprintf(out, sizeof(out), "@music:%s", q); return out; }   /* songs: other filters do not apply */
    if (!A.fDate && !A.fDur && !A.fSort && !A.fLive) return q;
    unsigned char b[16]; int n = 0, f = 0; unsigned char fl[12];
    if (A.fSort) { b[n++] = 0x08; b[n++] = (unsigned char)(A.fSort == 1 ? 2 : A.fSort == 2 ? 3 : 1); }
    if (A.fDate) { fl[f++] = 0x08; fl[f++] = (unsigned char)A.fDate; }
    fl[f++] = 0x10; fl[f++] = 1;
    if (A.fDur) { fl[f++] = 0x18; fl[f++] = (unsigned char)(A.fDur == 1 ? 1 : A.fDur == 2 ? 3 : 2); }
    if (A.fLive) { fl[f++] = 0x40; fl[f++] = 1; }
    b[n++] = 0x12; b[n++] = (unsigned char)f; memcpy(b + n, fl, f); n += f;
    static const char *B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char e[48]; int k = 0;
    for (int i = 0; i < n; i += 3) {
        unsigned v = b[i] << 16 | (i + 1 < n ? b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        e[k++] = B64[v >> 18 & 63]; e[k++] = B64[v >> 12 & 63];
        if (i + 1 < n) e[k++] = B64[v >> 6 & 63]; else { memcpy(e + k, "%3D", 3); k += 3; }
        if (i + 2 < n) e[k++] = B64[v & 63]; else { memcpy(e + k, "%3D", 3); k += 3; }
    }
    e[k] = 0;
    snprintf(out, sizeof(out), "@sp:%s|%s", e, q);
    return out;
}
static bool saver_active(void) {
    if (!S.saver) return false;
    SysStatus st; Sys_status(&st);
    return st.battery >= 0 && st.battery < 20 && !st.plugged;
}
static const char *SUB_OVERRIDE[] = {"Theo cài đặt", "Bật · dịch", "Ngôn ngữ gốc", "Tắt"};
static void subs_restart(void) {
    if (!A.hasCur || !A.streamReady) return;
    Subs_open(A.localPlayback ? NULL : &A.stream, A.subOverride);
}
static void open_panel(Panel p);
static void play_index(int i);
static void screen_off(void);
static void run_opt(int id) {
    PlayerStatus ps; Player_status(&ps);
    switch (id) {
        case OPT_REPEAT: A.repeat = (A.repeat + 1) % 4; toast("Lặp lại: %s", T(REPEAT_LABEL[A.repeat])); break;
        case OPT_AB:
            if (A.abA < 0) { A.abA = ps.position; toast("Điểm A: %d:%02d · chọn lần nữa để đặt điểm B", (int)A.abA / 60, (int)A.abA % 60); }
            else if (A.abB < 0) {
                if (ps.position > A.abA + 1) { A.abB = ps.position; toast("Lặp đoạn A–B · %d:%02d – %d:%02d", (int)A.abA / 60, (int)A.abA % 60, (int)A.abB / 60, (int)A.abB % 60); Player_seek(A.abA); }
                else toast("Điểm B phải sau điểm A");
            } else { A.abA = A.abB = -1; toast("Đã tắt lặp đoạn A–B"); }
            break;
        case OPT_CHAPTERS: open_panel(PANEL_CHAPTERS); return;
        case OPT_BOOST: S.boost = (S.boost + 1) % 7; Player_setBoost(S.boost, S.voice); Settings_save(); toast("Tăng âm lượng: %d%%", 100 + 50 * S.boost); break;
        case OPT_LOCK: A.keyLock = true; A.lockTaps = 0; A.panel = PANEL_NONE; toast("Đã khóa phím · bấm SELECT 3 lần để mở"); return;
        case OPT_MUSIC: {
            bool on = strcmp(QUALITY_ID[A.quality], "audio");
            if (on) { A.prevQuality = A.quality; A.quality = NQ - 1; } else A.quality = A.prevQuality >= 0 && A.prevQuality < NQ - 1 ? A.prevQuality : 0;
            if (A.streamReady) start_player(0, true);
            toast(on ? "Chế độ nghe nhạc · tắt hình, mát máy" : "Đã bật lại hình");
            A.panel = PANEL_NONE; return;
        }
        case OPT_PLAYLIST: open_panel(PANEL_PLAYLIST); return;
        case OPT_LIKE: {
            bool on = Account_likeState(A.cur.id) != 1;
            Account_likeSet(A.cur.id, on); A.likedDirty = true;
            Account_like(A.cur.id, on); toast(on ? "Đã thích · lưu vào tài khoản Google" : "Đã bỏ thích"); A.panel = PANEL_NONE; return; }
        case OPT_SCREENOFF: A.panel = PANEL_NONE; screen_off(); return;
        case OPT_FILL: video_fill_toggle(); return;
        case OPT_ZOOM: A.panel = PANEL_NONE; A.screen = SC_FULL; A.zoomMode = true; A.zoomShownAt = SDL_GetTicks(); return;
        case OPT_RADIO: start_radio(false); A.panel = PANEL_NONE; return;
        case OPT_DOWNLOAD:
            if (A.cur.live) { toast("Không tải được video trực tiếp"); A.panel = PANEL_NONE; return; }
            if (Download_busy()) { toast("Đang tải video khác, chờ xong nhé"); A.panel = PANEL_NONE; return; }
            open_panel(PANEL_DOWNLOAD); return;
        case 8: sleep_set((A.sleepMode + 1) % SLEEP_N); break;
        case 7: A.subOverride = (A.subOverride + 1) % 4; subs_restart(); toast("Phụ đề: %s", T(SUB_OVERRIDE[A.subOverride])); break;
        case 0: open_panel(PANEL_QUALITY); break;
        case 1: open_panel(PANEL_SPEED); break;
        case 2: A.panel = PANEL_NONE; go_background(); break;
        case 3: toast(Store_toggleLater(&A.cur) ? "Đã thêm vào Xem sau" : "Đã bỏ khỏi Xem sau"); Store_save(); A.panel = PANEL_NONE; break;
        case 4: if (!A.cur.channel_id[0]) { toast("Không rõ kênh của video này"); break; }
            { bool on = Store_toggleChannel(&A.cur);
              if (Account_signedIn()) { Account_subscribe(A.cur.channel_id, on); snprintf(A.subLocalId, sizeof(A.subLocalId), "%s", A.cur.channel_id); A.subLocalAt = SDL_GetTicks(); toast(on ? "Đã đăng ký %s (cả tài khoản Google)" : "Đã hủy đăng ký %s (cả tài khoản Google)", A.cur.channel); }
              else toast(on ? "Đã theo dõi %s" : "Đã bỏ theo dõi %s", A.cur.channel); }
            Store_save(); A.panel = PANEL_NONE; break;

        case 6: A.stats = !A.stats; A.panel = PANEL_NONE; break;
    }
}
static void run_option(int i) { run_opt(opt_id(i)); }
static void open_text(int target);
static void panel_key(Key k) {
    int count = panel_rows(); if (count < 1) { A.panel = PANEL_NONE; return; }
    if (A.panelSel >= count) A.panelSel = count - 1;
    if (A.panel == PANEL_FILTER) {
        int d = k == K_LEFT ? -1 : k == K_RIGHT ? 1 : k == K_A && A.panelSel < 5 ? 1 : 0;
        if (k == K_UP) A.panelSel = (A.panelSel + 5) % 6;
        else if (k == K_DOWN) A.panelSel = (A.panelSel + 1) % 6;
        else if (d && A.panelSel == 4) A.fMusic = !A.fMusic;
        else if (d && A.panelSel == 0) A.fDate = (A.fDate + 6 + d) % 6;
        else if (d && A.panelSel == 1) A.fDur = (A.fDur + 4 + d) % 4;
        else if (d && A.panelSel == 2) A.fSort = (A.fSort + 4 + d) % 4;
        else if (d && A.panelSel == 3) A.fLive = !A.fLive;
        else if ((k == K_A && A.panelSel == 5) || k == K_START) { A.panel = PANEL_NONE; if (A.lastQuery[0]) run_search(A.lastQuery); }
        else if (k == K_X) { A.fDate = A.fDur = A.fSort = 0; A.fLive = false; A.fMusic = false; }
        else if (k == K_B || k == K_SELECT) A.panel = PANEL_NONE;
        return;
    }
    if (A.panel == PANEL_DOWNLOAD || A.panel == PANEL_PLAYLIST || A.panel == PANEL_CHAPTERS) {
        if (k == K_UP) A.panelSel = (A.panelSel + count - 1) % count;
        else if (k == K_DOWN) A.panelSel = (A.panelSel + 1) % count;
        else if (k == K_B) A.panel = A.panelDirect ? PANEL_NONE : PANEL_OPTIONS;   /* opened by a button beside the player: B just closes */
        else if (k == K_A && A.panel == PANEL_DOWNLOAD) {
            int kind = A.panelSel;
            if (kind <= DL_VIDEO_MP4 && Store_hasDownload(A.cur.id) && access(Store_downloadPath(A.cur.id, false), F_OK) == 0) {
                if (kind == DL_VIDEO) toast("Video đã có trong máy");
                else { char m[400]; Export_video(&A.cur, m, sizeof(m)); toast("%s", m); }
            } else if (Download_start(&A.cur, saver_active() ? 480 : 720, kind)) toast("Bắt đầu tải: %s", T(DL_LABEL[kind]));
            else toast("Đang tải video khác, chờ xong nhé");
            A.panel = PANEL_NONE;
        } else if (k == K_A && A.panel == PANEL_PLAYLIST) {
            if (A.panelSel >= PL_count()) { open_text(6); return; }
            bool added = PL_toggle(A.panelSel, &A.cur);
            toast(added ? "Đã thêm vào “%s”" : "Đã bỏ khỏi “%s”", T(PL_name(A.panelSel)));
        } else if (k == K_A && A.panel == PANEL_CHAPTERS) {
            Player_seek(A.stream.chap[A.panelSel].t + 0.05); A.panel = PANEL_NONE;
            flash(A.stream.chap[A.panelSel].title);
        }
        return;
    }
    if (k == K_UP) { do A.panelSel = (A.panelSel + count - 1) % count; while (A.panel == PANEL_QUALITY && !quality_available(A.panelSel)); }
    else if (k == K_DOWN) { do A.panelSel = (A.panelSel + 1) % count; while (A.panel == PANEL_QUALITY && !quality_available(A.panelSel)); }
    else if ((k == K_LEFT || k == K_RIGHT) && A.panel == PANEL_OPTIONS && opt_id(A.panelSel) == OPT_BOOST) {
        S.boost = (S.boost + 7 + (k == K_LEFT ? -1 : 1)) % 7; Player_setBoost(S.boost, S.voice); Settings_save();
    }
    else if ((k == K_LEFT || k == K_RIGHT) && A.panel == PANEL_OPTIONS && opt_id(A.panelSel) == OPT_REPEAT) A.repeat = (A.repeat + 4 + (k == K_LEFT ? -1 : 1)) % 4;
    else if (k == K_A) {
        if (A.panel == PANEL_QUALITY) {
            if (A.panelSel != A.quality || A.force720) { A.force720 = false; A.quality = A.panelSel; Store_setQuality(QUALITY_ID[A.quality]); Store_save(); if (A.streamReady) start_player(0, true); }
            A.panel = PANEL_NONE;
        } else if (A.panel == PANEL_SPEED) { A.speedIx = A.panelSel; Player_setSpeed(SPEEDS[A.speedIx]); A.panel = PANEL_NONE; }
        else run_option(A.panelSel);
        A.osdUntil = SDL_GetTicks() + 3000;
    } else if (k == K_B || (k == K_X && A.panel == PANEL_QUALITY) || (k == K_START && A.panel == PANEL_SPEED) || (k == K_SELECT && A.panel == PANEL_OPTIONS)) A.panel = PANEL_NONE;
}
static void playback_key(Key k) {
    PlayerStatus st; Player_status(&st);
    Uint32 now = SDL_GetTicks();
    if (k == K_A) { if (A.watchErr[0] && !A.resolveJob) { VideoItem v = A.cur; open_video(&v, NULL, A.qpos); } else Player_togglePause(); A.osd = true; A.osdUntil = now + 3000; }
    else if (k == K_LEFT || k == K_RIGHT || k == K_L2 || k == K_R2) {
        int d = k == K_LEFT ? -10 : k == K_RIGHT ? 10 : k == K_L2 ? -60 : 60;
        if (st.live) flash(T("Trực tiếp · không tua được"));
        else {
            /* presses in quick succession add up and seek once */
            double base = A.seekPending ? A.seekTarget : st.position;
            A.seekTotal = A.seekPending ? A.seekTotal + d : d;
            A.seekTarget = base + d;
            if (A.seekTarget < 0) A.seekTarget = 0;
            if (st.duration > 0 && A.seekTarget > st.duration - 1) A.seekTarget = st.duration - 1;
            A.seekPending = true; A.seekAt = now + 260;
            char f[64], tm[24]; fmt_time(A.seekTarget, tm, sizeof(tm));
            snprintf(f, sizeof(f), A.seekTotal > 0 ? T("+%d giây") : T("−%d giây"), abs(A.seekTotal));
            size_t fl = strlen(f); snprintf(f + fl, sizeof(f) - fl, " · %s", tm);
            flash(f);
        }
        A.osd = true; A.osdUntil = now + 3000;
    }
    else if (k == K_L1 || k == K_R1) {
        int next = A.qpos + (k == K_R1 ? 1 : -1);
        if (next >= 0 && next < A.queue.count) play_index(next); else toast(k == K_R1 ? "Hết danh sách" : "Đây là video đầu tiên");
    }
    else if (k == K_X) open_panel(PANEL_QUALITY);
    else if (k == K_START) open_panel(PANEL_SPEED);
    else if (k == K_SELECT) { open_panel(PANEL_OPTIONS); A.panelDirect = false; }
}

/* ---------- settings ---------- */
static int run_icon_script(const char *arg, char *out, size_t n) {
    char cmd[1600]; snprintf(cmd, sizeof(cmd), "sh \"%s/integration/install-tools-icon.sh\" %s 2>&1", paths.app, arg);
    FILE *p = popen(cmd, "r");
    if (!p) { snprintf(out, n, "%s", T("Không chạy được trình cài icon")); return -1; }
    char line[256]; out[0] = 0;
    while (fgets(line, sizeof(line), p)) { size_t l = strlen(line); while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0; if (*line) snprintf(out, n, "%s", line); }
    int st = pclose(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
static void icon_state(void) {
#ifndef NXT_TUBE_ROM_NXREDUX
    A.iconState = 2; return;
#endif
    char out[64]; run_icon_script("--status", out, sizeof(out));
    A.iconState = !strcmp(out, "installed") ? 1 : !strcmp(out, "ready") ? 0 : 2;
}
static void clear_cache(void) {
    char dir[1200]; snprintf(dir, sizeof(dir), "%s/thumbs", paths.cache);
    DIR *d = opendir(dir); struct dirent *e; int n = 0;
    while (d && (e = readdir(d))) { if (e->d_name[0] == '.') continue; char p[1500]; snprintf(p, sizeof(p), "%s/%s", dir, e->d_name); if (!unlink(p)) n++; }
    if (d) closedir(d);
    d = opendir(paths.cache);
    while (d && (e = readdir(d))) { if (!strncmp(e->d_name, "feed-", 5)) { char p[1500]; snprintf(p, sizeof(p), "%s/%s", paths.cache, e->d_name); unlink(p); } }
    if (d) closedir(d);
    Log_msg("cache cleared: %d thumbnails", n);
}
static void apply_audio(void) {
    Player_setAudioMode(S.audio_out); Sys_applyGain();
    A.usbCard = AudioRoute_usbCard();
}
#define export_dir Export_dir
static void export_all(char *m, size_t n) { Export_all(m, n); }
static void import_takeout(void) { char m[300]; if (Import_takeout(m, sizeof(m)) > 0) { reset_feeds(); load_feed(A.tab, false); } toast("%s", m); }
static void setting_change(int row, int dir) {
    switch (row) {
        case SET_LANG: S.lang = 1 - S.lang; break;
        case SET_QUALITY: A.quality = (A.quality + NQ + dir) % NQ; Store_setQuality(QUALITY_ID[A.quality]); Store_save(); break;
        case SET_AUTOPLAY: S.autoplay = !S.autoplay; break;
        case SET_PREFETCH: S.prefetch = !S.prefetch; break;
        case SET_SUBS: S.sub_mode = (S.sub_mode + 3 + dir) % 3; Settings_save(); if (A.hasCur) subs_restart(); return;
        case SET_SUBLANG: {
            int i = -1;
            for (int k = 0; k < SUB_NLANGS; k++) if (!strcmp(SUB_LANGS[k].code, S.sub_lang)) i = k;
            i = (i + 1 + SUB_NLANGS + 1 + dir) % (SUB_NLANGS + 1) - 1;   /* -1 = follow the app's language */
            snprintf(S.sub_lang, sizeof(S.sub_lang), "%s", i < 0 ? "" : SUB_LANGS[i].code);
            Settings_save(); if (A.hasCur) subs_restart(); return;
        }
        case SET_SUBSIZE: S.sub_size = (S.sub_size + 3 + dir) % 3; break;
        case SET_OTA_AUTO: S.ota_auto = !S.ota_auto; break;
        case SET_YTDLP_AUTO: S.ytdlp_auto = !S.ytdlp_auto; break;
        case SET_FPS60: S.fps60 = !S.fps60; Player_setFull60(S.fps60); break;
        case SET_HWDEC: S.hwdec = !S.hwdec; Player_setHwDecode(S.hwdec); if (A.hasCur && A.streamReady) start_player(0, true); break;
        case SET_SLEEP_ACT: S.sleep_pause = !S.sleep_pause; break;
        case SET_TELEX: S.telex = !S.telex; A.telexOff = !S.telex; break;
        case SET_AVSYNC: S.av_offset_ms += dir * 20; if (S.av_offset_ms > 400) S.av_offset_ms = 400; if (S.av_offset_ms < -400) S.av_offset_ms = -400; Player_setAvOffset(S.av_offset_ms); break;
        case SET_AUDIO: S.audio_out = (S.audio_out + 3 + dir) % 3; apply_audio();
            toast(Player_usbOutput() ? "Âm thanh ra DAC USB" : S.audio_out == 2 ? "Không thấy DAC USB · đang dùng loa máy" : "Âm thanh ra loa / tai nghe"); break;
        case SET_BOTTOM: {
            S.bottom_dac = !S.bottom_dac;
            int r = AudioRoute_setBottom(S.bottom_dac);
            A.bottomSwitched = S.bottom_dac;
            if (S.bottom_dac) toast(r == 1 ? "Cổng sạc đã chuyển sang chế độ DAC" : "Đã gửi lệnh chuyển cổng sạc sang DAC");
            else toast(r == 2 ? "Cổng sạc đã trở lại chế độ sạc" : "Đã gửi lệnh trả cổng sạc về chế độ sạc");
            A.nextUsbPoll = SDL_GetTicks() + 1500;
            break;
        }
        case SET_THEME: S.theme = (S.theme + THEMES + dir) % THEMES; D_setTheme(S.theme); break;
        case SET_SAVER: S.saver = !S.saver; break;
        case SET_SPONSOR: S.sponsor = (S.sponsor + 3 + dir) % 3; break;
        case SET_BOOST: S.boost = (S.boost + 7 + dir) % 7; Player_setBoost(S.boost, S.voice); break;
        case SET_VOICE: S.voice = !S.voice; Player_setBoost(S.boost, S.voice); break;
        case SET_BALANCE: S.balance += dir * 5; if (S.balance > 100) S.balance = 100; if (S.balance < -100) S.balance = -100; Player_setBalance(S.balance); break;
        case SET_NEWBADGE: S.newbadge = !S.newbadge; break;
        case SET_EQ: S.eq = (S.eq + 6 + dir) % 6; Player_setEq(S.eq); break;
        case SET_ACCHIST: S.acc_history = !S.acc_history; break;
        case SET_AUTODL: S.autodl = !S.autodl; break;
        case SET_HOME: S.home_mode = 1 - S.home_mode; { Feed *f = &A.feed[0]; for (int i = 0; i < f->njobs; i++) if (f->jobs[i]) Yt_forget(f->jobs[i]); VideoList_clear(&f->list); memset(f, 0, sizeof(*f)); } break;
        default: return;
    }
    Settings_save();
}
static void setting_action(int row) {
    Uint32 now = SDL_GetTicks();
    switch (row) {
        case SET_KEYS: A.keyPage = true; A.keySelRow = 0; A.capture = -1; return;
        case SET_CUSTOM: A.custPage = true; A.custSel = 0; A.custScroll = 0; return;
        case SET_LOUNGE: S.lounge = true; Settings_save(); Lounge_requestCode(); A.loungePanel = true; A.loungeState = 0; return;
        case SET_IMPORT: import_takeout(); return;
        case SET_EXPORT: { char m[300]; export_all(m, sizeof(m)); toast("%s", m); return; }
        case SET_ACCOUNT:
            if (!Account_signedIn()) { Account_startLogin(); A.loginPanel = true; return; }
            if (A.confirmRow == SET_ACCOUNT && now < A.confirmUntil) {
                A.confirmRow = -1; Account_logout(); reset_feeds(); load_feed(A.tab, true); toast("Đã đăng xuất tài khoản Google");
            } else { A.confirmRow = SET_ACCOUNT; A.confirmUntil = now + 4000; toast("Bấm A lần nữa để đăng xuất"); }
            return;
        case SET_SUBLANG: {
            int pk = Subs_packFor(S.sub_lang);
            if (pk && !Subs_packReady(pk)) {
                int pr = Subs_packProgress(pk);
                if (pr >= 0 && pr <= 100) toast("Đang tải gói chữ %s… %d%%", T(Subs_packName(pk)), pr);
                else if (Subs_packDownload(pk)) toast("Bắt đầu tải gói chữ %s (%d MB)", T(Subs_packName(pk)), Subs_packMB(pk));
                return;
            }
            setting_change(row, 1); return;
        }
        case SET_ICON: {
            char out[160];
            if (A.iconState == 1) {
                if (A.confirmRow == SET_ICON && now < A.confirmUntil) {
                    int r = run_icon_script("--restore", out, sizeof(out));
                    snprintf(A.iconStatus, sizeof(A.iconStatus), "%s", *out ? out : r == 0 ? T("Đã xong") : T("Không thực hiện được"));
                    toast("%s", A.iconStatus); A.confirmRow = -1;
                } else { A.confirmRow = SET_ICON; A.confirmUntil = now + 3000; toast("Bấm A lần nữa để gỡ icon (trả lại launcher cũ)"); }
            } else {
                int r = run_icon_script("", out, sizeof(out));
                snprintf(A.iconStatus, sizeof(A.iconStatus), "%s", *out ? out : r == 0 ? T("Đã xong") : T("Không thực hiện được"));
                toast("%s", A.iconStatus);
            }
            icon_state();
            return;
        }
        case SET_CACHE: clear_cache(); reset_feeds(); load_feed(A.tab, true); toast("Đã xóa bộ nhớ đệm ảnh và danh sách"); return;
        case SET_HISTORY:
            if (A.confirmRow == SET_HISTORY && now < A.confirmUntil) { Store_clearHistory(); Store_save(); toast("Đã xóa lịch sử xem"); A.confirmRow = -1; }
            else { A.confirmRow = SET_HISTORY; A.confirmUntil = now + 3000; toast("Bấm A lần nữa để xóa lịch sử xem"); }
            return;
        case SET_SEARCHES:
            if (A.confirmRow == SET_SEARCHES && now < A.confirmUntil) { Store_clearSearches(); Store_save(); toast("Đã xóa lịch sử tìm kiếm"); A.confirmRow = -1; }
            else { A.confirmRow = SET_SEARCHES; A.confirmUntil = now + 3000; toast("Bấm A lần nữa để xóa lịch sử tìm kiếm"); }
            return;
        case SET_VERSION: case SET_ABOUT: A.about = true; return;
        case SET_UPDATE: {
            int st = Ota_state();
            if (st == OTA_AVAILABLE) {
                if (A.confirmRow == SET_UPDATE && now < A.confirmUntil) { A.confirmRow = -1; if (Ota_install()) toast("Bắt đầu tải bản cập nhật"); }
                else { A.confirmRow = SET_UPDATE; A.confirmUntil = now + 4000; toast("Bấm A lần nữa để tải và cài bản %s", Ota_latest()); }
            } else if (st == OTA_READY) { A.restart = true; A.quit = true; }
            else if (st != OTA_CHECKING && st != OTA_DOWNLOADING) Ota_check(true);
            return;
        }
        case SET_YTDLP: {
            int st = Ytdlp_state();
            if (st == YTDLP_CHECKING || st == YTDLP_DOWNLOADING || st == YTDLP_TESTING) { toast("%s", Ytdlp_message()); return; }
            Ytdlp_checkNow(); toast("Đang kiểm tra yt-dlp mới…"); return;
        }
        case SET_HISTEST: {
            char m[220]; int st = Account_historyQuickState(m, sizeof(m));
            if (!Account_signedIn()) { toast("Đăng nhập Google trước (dòng Tài khoản Google ở trên)"); return; }
            if (st == 1) { toast("%s", m); return; }
            static char ids[48][16]; static int lens[48]; int n = 0;
            const VideoList *ls[4] = {&A.feed[A.tab].list, &A.queue, &A.found, &A.feed[0].list};
            for (int l = 0; l < 4; l++) for (int i = 0; i < ls[l]->count && n < 48; i++) {
                const VideoItem *v = &ls[l]->items[i];
                if (v->live || strlen(v->id) != 11 || (v->duration > 0 && v->duration < 60)) continue;
                bool dup = false; for (int k = 0; k < n; k++) if (!strcmp(ids[k], v->id)) dup = true;
                if (!dup) { snprintf(ids[n], 16, "%s", v->id); lens[n] = v->duration; n++; }
            }
            if (!n) { toast("Mở trang chủ (hoặc tìm kiếm) để có vài video rồi thử lại"); return; }
            if (Account_historyQuickTest((const char (*)[16])ids, lens, n)) toast("Bắt đầu thử 4 cách · khoảng 3–4 phút, cứ dùng app bình thường");
            return;
        }
        case SET_YTDLP_BACK: {
            const char *pv = Ytdlp_prevVersion();
            if (!pv) { toast("Chưa có bản yt-dlp trước để quay về"); return; }
            if (A.confirmRow == SET_YTDLP_BACK && now < A.confirmUntil) {
                A.confirmRow = -1;
                if (Ytdlp_rollback(T("bạn chọn quay về"))) toast("Đang quay về yt-dlp %s…", pv); else toast("yt-dlp đang bận · thử lại sau");
            } else { A.confirmRow = SET_YTDLP_BACK; A.confirmUntil = now + 4000; toast("Bấm A lần nữa để dùng lại yt-dlp %s", pv); }
            return;
        }
        case SET_KIDS: A.screen = SC_KIDS; A.kidsPage = 0; A.kidsSel = 0; A.kidsScroll = 0; return;
        default: setting_change(row, 1); return;
    }
}
static void capture_assign(int phys) {
    int row = A.capture; A.capture = -1;
    if (row < 0 || row >= KM_COUNT) return;
    for (int i = 0; i < KM_COUNT; i++) if (i != row && S.keymap[i] == phys) S.keymap[i] = S.keymap[row];   /* swap */
    S.keymap[row] = phys;
    Settings_save();
    toast(T("Đã gán %s cho chức năng %s"), phys_name(phys), KM_LABEL[row]);
}
#define CUST_ROWS (1 + CH_N + 5)   /* colours, home tabs, status icons (no custom app name: the app keeps its own) */
static const char *STATUS_ITEM[5] = {"Pin", "Wi-Fi", "Bluetooth", "Đồng hồ", "DAC USB"};
static void open_text(int target) {
    A.textFor = target; A.raw[0] = 0; A.query[0] = 0; A.rawLiteral = false; A.wordEntry = false;
    A.screen = SC_SEARCH; A.results = false; A.channelView = false; A.searchFocus = 0; if (A.keySel < 0 || A.keySel >= 40) A.keySel = 10;
}
static void cust_key(Key k) {
    int order[CH_N]; chip_full_order(order);
    int r = A.custSel;
    if (k == K_UP && r > 0) A.custSel--;
    else if (k == K_DOWN && r < CUST_ROWS - 1) A.custSel++;
    else if (k == K_B) { A.custPage = false; Settings_save(); reset_feeds(); load_feed(A.tab, false); }
    else if (r == 0 && (k == K_LEFT || k == K_RIGHT || k == K_A)) { S.theme = (S.theme + THEMES + (k == K_LEFT ? -1 : 1)) % THEMES; D_setTheme(S.theme); Settings_save(); }
    else if (r >= 1 && r < 1 + CH_N) {
        int i = r - 1, id = order[i];
        if (k == K_A) {
            if (id >= CH_CUSTOM0) open_text(2 + id - CH_CUSTOM0);
            else { S.chip_hidden ^= 1u << id; Settings_save(); }
        } else if (k == K_X && id >= CH_CUSTOM0) { S.custom_chip[id - CH_CUSTOM0][0] = 0; Settings_save(); }
        else if ((k == K_L1 || k == K_LEFT) && i > 0) { int t = order[i - 1]; order[i - 1] = id; order[i] = t; chip_save_order(order); A.custSel--; Settings_save(); }
        else if ((k == K_R1 || k == K_RIGHT) && i < CH_N - 1) { int t = order[i + 1]; order[i + 1] = id; order[i] = t; chip_save_order(order); A.custSel++; Settings_save(); }
        else if (k == K_Y) { S.chip_order[0] = 0; S.chip_hidden = 0; Settings_save(); toast("Đã trả lại thứ tự tab mặc định"); }
    } else if (r >= 1 + CH_N && k == K_A) { S.status_hide ^= 1u << (r - 1 - CH_N); Settings_save(); }
}
static void settings_key(Key k) {
    if (A.custPage) { cust_key(k); return; }
    if (A.keyPage) {
        if (A.capture >= 0) return;
        if (k == K_UP && A.keySelRow > 0) A.keySelRow--;
        else if (k == K_DOWN && A.keySelRow < KM_COUNT - 1) A.keySelRow++;
        else if (k == K_A) { A.capture = A.keySelRow; A.captureUntil = SDL_GetTicks() + 6000; }
        else if (k == K_X) { Settings_defaultKeys(); Settings_save(); toast("Đã khôi phục phím mặc định"); }
        else if (k == K_Y) { int a = S.keymap[0]; S.keymap[0] = S.keymap[1]; S.keymap[1] = a; Settings_save(); toast("Đã đổi chỗ A và B"); }
        else if (k == K_B) A.keyPage = false;
        return;
    }
    if (A.helpPage) {
        if (k == K_L1 || k == K_LEFT) { A.helpSec = (A.helpSec + HELP_N - 1) % HELP_N; A.helpWant = A.helpScroll = 0; }
        else if (k == K_R1 || k == K_RIGHT) { A.helpSec = (A.helpSec + 1) % HELP_N; A.helpWant = A.helpScroll = 0; }
        else if (k == K_UP) { A.helpWant -= 120; if (A.helpWant < 0) A.helpWant = 0; }
        else if (k == K_DOWN) { A.helpWant += 120; if (A.helpWant > A.helpMax) A.helpWant = (float)A.helpMax; }
        else if (k == K_B) A.helpPage = false;
        return;
    }
    if (A.setGroup < 0) {   /* the list of groups */
        if (k == K_UP && A.groupSel > 0) A.groupSel--;
        else if (k == K_DOWN && A.groupSel < G_N - 1) A.groupSel++;
        else if (k == K_A || k == K_RIGHT) {
            if (A.groupSel == G_KIDS) { setting_action(SET_KIDS); return; }   /* parents' page (asks for the PIN) */
            if (A.groupSel == G_HELP) { A.helpPage = true; A.helpSec = 0; A.helpWant = A.helpScroll = 0; return; }
            A.setGroup = A.groupSel; A.setSel = 0; A.setScroll = 0;
        }
        else if (k == K_B) { A.screen = SC_HOME; A.focus = 0; A.settingsUnlocked = false; }
        return;
    }
    int ids[8], n = group_rows(A.setGroup, ids);
    if (A.setSel >= n) A.setSel = n ? n - 1 : 0;
    int id = n ? ids[A.setSel] : -1;
    if (k == K_UP && A.setSel > 0) A.setSel--;
    else if (k == K_DOWN && A.setSel < n - 1) A.setSel++;
    else if (k == K_LEFT && id >= 0) setting_change(id, -1);
    else if (k == K_RIGHT && id >= 0) setting_change(id, 1);
    else if (k == K_A && id >= 0) setting_action(id);
    else if (k == K_Y && id == SET_BALANCE) { S.balance = 0; Player_setBalance(0); Settings_save(); toast("Cân bằng loa: giữa"); }
    else if (k == K_L1 || k == K_R1) {   /* next / previous group without going back */
        int g = A.setGroup;
        do g = (g + (k == K_R1 ? 1 : G_N - 1)) % G_N; while (g == G_KIDS || g == G_HELP);
        A.setGroup = A.groupSel = g; A.setSel = 0; A.setScroll = 0;
    }
    else if (k == K_B) { A.groupSel = A.setGroup; A.setGroup = -1; }
}

/* ---------- volume, screen off, quick panel ---------- */
static void volume_step(int dir) {
#ifdef NXT_TUBE_PW
    Sys_volumeKey();
#endif
    int v = Sys_volume();
    bool dac = Player_usbOutput();
    if (!(A.volExternal && !dac)) {
        A.volExpect = v + dir < 0 ? 0 : v + dir > 20 ? 20 : v + dir;
        Sys_setVolume(A.volExpect);
        A.volCheckUntil = dac ? 0 : SDL_GetTicks() + 350;
    }
    A.lastVol = Sys_volume();
    A.volUntil = SDL_GetTicks() + 1600;
}
static void volume_tick(Uint32 now) {
    int v = Sys_volume();
    if (A.volCheckUntil && now < A.volCheckUntil && v != A.volExpect) {
        /* the firmware also reacted to the key: let it handle the speaker from now on */
        A.volExternal = true; A.volCheckUntil = 0;
        Sys_setVolume(A.volExpect); v = A.volExpect;
        Log_msg("volume keys are handled by the firmware; app only shows the level");
    }
    if (A.volCheckUntil && now >= A.volCheckUntil) A.volCheckUntil = 0;
    if (v != A.lastVol) { A.lastVol = v; A.volUntil = now + 1600; }
    Sys_tick(now);
}
static void screen_off(void) {
    A.screenOff = true; A.quick = false; A.panel = PANEL_NONE;
    if (A.hasCur && A.streamReady) start_player(0, true);   /* keep only the sound: saves battery */
    Sys_setBacklight(false);
    Sys_cpuLevel(0);
    Log_msg("screen off, audio continues");
}
static void screen_wake(void) {
    if (!A.screenOff) return;
    A.screenOff = false;
    Sys_cpuLevel(1);
    Sys_setBacklight(true);
    if (A.hasCur && A.streamReady) start_player(0, true);
    A.osd = true; A.osdUntil = SDL_GetTicks() + 3000;
    Log_msg("screen on");
}
#define QUICK_N 5
static void pin_key(Key k);
static void kids_key(Key k);
static void kids_overlay_key(Key k);
static void kids_tick(void);
static void quick_key(Key k) {
    if (k == K_UP) A.quickSel = (A.quickSel + QUICK_N - 1) % QUICK_N;
    else if (k == K_DOWN) A.quickSel = (A.quickSel + 1) % QUICK_N;
#ifdef NXT_TUBE_PW
    else if ((k == K_LEFT || k == K_RIGHT) && !Player_usbOutput()) {
        int v = Sys_volume() + (k == K_RIGHT ? 1 : -1); Sys_setVolume(v < 0 ? 0 : v > 20 ? 20 : v);
        A.lastVol = Sys_volume(); A.volUntil = SDL_GetTicks() + 1600;
    }
#endif
    else if (k == K_LEFT || k == K_RIGHT) volume_step(k == K_RIGHT ? 1 : -1);
    else if (k == K_B || k == K_HOME) A.quick = false;
    else if (k == K_A) {
        A.quick = false;
        if (A.quickSel == 1) screen_off();
        else if (A.quickSel == 2) { if (A.kidsLock) toast("Chế độ trẻ em: đã hết giờ xem"); else if (A.hasCur) go_background(); else toast("Chưa có video đang phát"); }
        else if (A.quickSel == 3) { A.quick = true; sleep_set((A.sleepMode + 1) % SLEEP_N); }
        else if (A.quickSel == 4) request_quit();
    }
}
/* The firmware's on-screen panel (trimui_osdd: Stock "Task Manager", NX Redux OSD).
 * Its daemon is meant to grab the pad, but on the Brick Pro the grab misses, so while
 * it is up we ignore every input; otherwise the app would move along with the panel. */
static bool osd_present(void) {
    static Uint32 next; static bool has;
    Uint32 now = SDL_GetTicks();
    if ((Sint32)(now - next) >= 0) { next = now + 2000; has = !access("/tmp/trimui_osd", F_OK); }
    return has;
}
static bool osd_shown(void) { return osd_present() && !access("/tmp/trimui_osd/osdd_show_up", F_OK); }
static void osd_request(void) {
    int fd = open("/tmp/show_osdd", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) close(fd);
    A.osdGateUntil = SDL_GetTicks() + 1500;      /* until the daemon raises its flag */
}
/* true while the firmware panel owns the buttons */
static bool osd_gate(void) {
    Uint32 now = SDL_GetTicks();
    if (A.osdAsk && (Sint32)(now - A.osdAskAt) >= 0) {
        A.osdAsk = false;
        /* the firmware did not open its panel by itself: ask for it now (only once per press) */
        if (A.osdAskOpen && !osd_shown()) osd_request();
        A.osdAskOpen = false;
    }
    if (osd_shown()) { A.osdGateUntil = now + 250; return true; }
    return A.osdAsk || (Sint32)(now - A.osdGateUntil) < 0;
}
static void handle_key(Key k) {
    if (k == K_VOLUP || k == K_VOLDN) { volume_step(k == K_VOLUP ? 1 : -1); return; }
    if (k == K_POWER) {
        /* the power button reaches us twice (keyboard event and input device): one press = one toggle */
        static Uint32 last_power;
        Uint32 t = SDL_GetTicks();
        if (t - last_power < 700) return;
        last_power = t;
        if (A.screenOff) screen_wake(); else screen_off();
        return;
    }
    if (A.screenOff) { screen_wake(); return; }        /* any other key turns the screen back on */
    if (k == K_A && A.sleepMode && A.sleepAt && (Sint32)(A.sleepAt - SDL_GetTicks()) < 60000) {
        A.sleepAt += 15 * 60000u; A.sleepFading = false; Player_setFade(1); toast("Thêm 15 phút"); return;
    }
    if (A.pinFor) { pin_key(k); return; }
    if (A.keyLock && (A.screen == SC_WATCH || A.screen == SC_FULL)) {
        /* pocket mode: only SELECT ×3 opens it (volume / power still work above) */
        Uint32 t = SDL_GetTicks();
        if (k == K_SELECT) { if (t - A.lockTapAt > 1500) A.lockTaps = 0; A.lockTapAt = t; if (++A.lockTaps >= 3) { A.keyLock = false; toast("Đã mở khóa phím"); return; } }
        flash(T("Đã khóa phím · SELECT ×3"));
        return;
    }
    if (A.loungePanel) {                                /* phone pairing: B closes, A new code, X turns it off */
        if (k == K_B) A.loungePanel = false;
        else if (k == K_A) { Lounge_requestCode(); A.loungeState = 0; }
        else if (k == K_X) { S.lounge = false; Settings_save(); Lounge_enable(false, NULL); A.loungePanel = false; toast("Đã tắt điều khiển bằng điện thoại"); }
        return;
    }
    if (A.loginPanel) {                                 /* Google sign-in: B closes, A retries after an error */
        if (k == K_B) { Account_cancelLogin(); A.loginPanel = false; }
        else if (k == K_A && A.loginState == ACC_ERROR) Account_startLogin();
        return;
    }

    if (k == K_HOME) {
        /* one press can reach us twice (pad button + keyboard key, or a key the firmware
         * sends again on release): count it once. A new press needs 700 ms since the last
         * one and 350 ms since the button was let go. */
        static Uint32 last_home;
        Uint32 t = SDL_GetTicks();
        if (t - last_home < 700 || (A.homeUpAt && t - A.homeUpAt < 350)) return;
        last_home = t;
        /* firmware with its own panel (Stock Task Manager, NX Redux OSD): let it show that.
         * Its key daemon may open the panel by itself (NX Redux): then asking for it too would
         * open and close it at once. So wait a moment and ask only if it did not appear.
         * On Stock we paused keymon: nobody else opens it, ask right away. */
        if (osd_present()) {
            if (osd_shown() || A.osdAsk) return;
            bool keymon = Sys_keymonActive();
#ifdef NXT_TUBE_ROM_STOCK
            if (!keymon) { osd_request(); return; }
#endif
            /* keymon running: it opens the panel itself, just wait for it. Otherwise give
             * whatever daemon handles Home a moment, and ask only if nothing appeared. */
            A.osdAsk = true; A.osdAskOpen = !keymon; A.osdAskAt = t + (keymon ? 1500 : 900);
            return;
        }
        A.quick = !A.quick; A.quickSel = 0; return;
    }
    if (A.about) { if (k == K_A || k == K_B || k == K_START || k == K_MENU) A.about = false; return; }
    if (A.quick) { quick_key(k); return; }
#ifdef NXT_TUBE_DEV_TG5050
    if (k == K_MENU) { A.quick = true; A.quickSel = 0; return; }   /* Smart Pro S: MENU opens the quick panel (Home is the firmware's) */
#else
    if (k == K_MENU) { request_quit(); return; }      /* logo button: quit at once */
#endif
    if (K.enabled && (A.kidsLock || A.kidsBreak) && !parent_mode()) { kids_overlay_key(k); return; }
    if (A.dialog) {
        if (k == K_UP || k == K_DOWN) A.dialogSel = 1 - A.dialogSel;
        else if (k == K_START) A.dialog = false;
        else if (k == K_A && A.dialogSel == 0) { A.dialog = false; go_background(); }
        else if (k == K_A || k == K_B) { A.dialog = false; request_quit(); }
        return;
    }
    if (A.panel && (A.screen == SC_WATCH || A.screen == SC_FULL || (A.screen == SC_SEARCH && A.panel == PANEL_FILTER))) { panel_key(k); return; }
    /* L2/R2 move between the main sections everywhere except while watching */
    if ((k == K_L2 || k == K_R2) && A.screen != SC_WATCH && A.screen != SC_FULL && !(A.screen == SC_SETTINGS && (A.keyPage || A.custPage || A.helpPage)) && !A.textFor) {
        go_section(current_section() + (k == K_R2 ? 1 : -1));
        return;
    }
    switch (A.screen) {
    case SC_HOME: {
        VideoList *l = &A.feed[A.tab].list;
        if (k == K_Y) { open_search(); return; }
        if (k == K_B) { if (A.focus != 0) { A.focus = 0; return; } leave_home(); return; }
        if (k == K_SELECT) { if (A.hasCur) A.screen = SC_WATCH; return; }
        if (k == K_L1 || k == K_R1) { A.tab = (A.tab + (k == K_R1 ? 1 : CHIPS - 1)) % CHIPS; A.sel = 0; A.scroll = 0; A.focus = 0; load_feed(A.tab, false); return; }
        if (k == K_START) { load_feed(A.tab, true); toast("Đang làm mới %s", T(chip_label(A.tab))); return; }
        if (A.focus == 1) {
            if (k == K_LEFT && A.tab > 0) { A.tab--; A.sel = 0; A.scroll = 0; load_feed(A.tab, false); }
            else if (k == K_RIGHT && A.tab < CHIPS - 1) { A.tab++; A.sel = 0; A.scroll = 0; load_feed(A.tab, false); }
            else if (k == K_DOWN || k == K_A) A.focus = strip_on() && k == K_DOWN ? 3 : 0;
            return;
        }
        if (A.focus == 3) {   /* the row of subscribed channels */
            int n = strip_count();
            if (!strip_on()) { A.focus = 0; return; }
            if (A.stripSel > n) A.stripSel = n;
            if (k == K_LEFT && A.stripSel > 0) A.stripSel--;
            else if (k == K_RIGHT && A.stripSel < n) A.stripSel++;
            else if (k == K_UP) A.focus = 1;
            else if (k == K_DOWN) A.focus = 0;
            else if (k == K_A) {
                if (A.stripSel >= n) { A.screen = SC_LIBRARY; A.libTab = 2; A.libSel = 0; A.focus = 0; }
                else { VideoItem c = Store_channels()->items[strip_idx[A.stripSel]]; open_channel(&c); if (A.channelView) A.chanFromHome = true; }
            }
            return;
        }
        if (A.focus == 2) {
            if (k == K_LEFT && A.navSel > 0) A.navSel--;
            else if (k == K_RIGHT && A.navSel < 4) A.navSel++;
            else if (k == K_UP) A.focus = 0;
            else if (k == K_A) { if (A.navSel == 0) A.focus = 0; else go_section(A.navSel); }
            return;
        }
        int up = 0, down = 0;
        if (k == K_A) { if (l->count) open_video(&l->items[A.sel], l, A.sel), A.screen = SC_WATCH; else load_feed(A.tab, true); return; }
        if (k == K_X && l->count) { toast(Store_toggleLater(&l->items[A.sel]) ? "Đã thêm vào Xem sau" : "Đã bỏ khỏi Xem sau"); Store_save(); return; }
        grid_move(k, &A.sel, l->count, &up, &down);
        if (up) A.focus = strip_on() ? 3 : 1;
        if (down) { if (feed_busy(&A.feed[A.tab]) || !A.feed[A.tab].exhausted) request_page(A.tab, true); else { A.focus = 2; A.navSel = 0; } }
        return;
    }
    case SC_LIBRARY: {
        const VideoList *l = library_list();
        if (k == K_B) { A.screen = SC_HOME; A.focus = 0; return; }
        if (k == K_Y) { open_search(); return; }
        if (k == K_SELECT) { if (A.hasCur) A.screen = SC_WATCH; return; }
        int ntabs = 4 + PL_count() + (Account_signedIn() && !K.enabled ? 1 : 0);
        if (k == K_L1 || k == K_R1) { A.libTab = (A.libTab + (k == K_R1 ? 1 : ntabs - 1)) % ntabs; A.libSel = 0; A.lscroll = 0; return; }
        if (k == K_X && l->count && A.libTab >= 4 && A.libTab < 4 + PL_count()) {
            VideoItem v = l->items[A.libSel]; PL_toggle(A.libTab - 4, &v);
            if (A.libSel >= PL_list(A.libTab - 4)->count && A.libSel) A.libSel--;
            toast("Đã bỏ khỏi “%s”", T(PL_name(A.libTab - 4))); return;
        }
        if (k == K_START && A.libTab >= 5 && A.libTab < 4 + PL_count()) {
            Uint32 t = SDL_GetTicks();
            if (A.confirmRow == 100 + A.libTab && t < A.confirmUntil) { toast("Đã xóa danh sách “%s”", PL_name(A.libTab - 4)); PL_delete(A.libTab - 4); A.libTab = 4; A.libSel = 0; A.confirmRow = -1; }
            else { A.confirmRow = 100 + A.libTab; A.confirmUntil = t + 3000; toast("Bấm START lần nữa để xóa danh sách này"); }
            return;
        }
        if (k == K_A && l->count) {
            if (A.libTab == 2) { VideoItem c = l->items[A.libSel]; open_channel(&c); }
            else { VideoList copy = {0}; VideoList_copy(&copy, l); open_video(&copy.items[A.libSel], &copy, A.libSel); VideoList_clear(&copy); A.screen = SC_WATCH; }
            return;
        }
        if (k == K_X && l->count && A.libTab == 1) { Store_toggleLater(&l->items[A.libSel]); Store_save(); if (A.libSel >= Store_later()->count && A.libSel) A.libSel--; toast("Đã bỏ khỏi Xem sau"); return; }
        grid_move(k, &A.libSel, l->count, NULL, NULL);
        return;
    }
    case SC_SETTINGS: settings_key(k); return;
    case SC_KIDS: kids_key(k); return;
    case SC_SEARCH: {
        if (A.textFor) {
            /* typing the app title or a keyword tab (Cài đặt › Tùy biến) */
            bool go = k == K_START || (k == K_A && !strcmp(KEYS[A.keySel], "go"));
            if (go || (k == K_B && !A.raw[0])) {
                if (A.textFor == 6) {   /* new playlist from the watch screen */
                    if (go) {
                        update_query(); char *q = A.query; while (*q == ' ') q++;
                        int pl = *q ? PL_create(q) : -1;
                        if (pl >= 0) { PL_toggle(pl, &A.cur); toast("Đã tạo “%s” và thêm video", q); } else if (*q) toast("Tối đa 8 danh sách");
                    }
                    A.textFor = 0; A.raw[0] = 0; A.query[0] = 0; A.screen = SC_WATCH; A.panel = PANEL_NONE; return;
                }
                if (go) {
                    update_query();
                    char *q = A.query; while (*q == ' ') q++;
                    if (A.textFor == 1) { snprintf(S.app_title, sizeof(S.app_title), "%s", q); toast(*q ? "Đã đổi tên ứng dụng" : "Đã trả lại tên mặc định"); }
                    else { snprintf(S.custom_chip[A.textFor - 2], sizeof(S.custom_chip[0]), "%s", q); toast(*q ? "Đã thêm tab “%s”" : "Đã xóa tab từ khóa", q); }
                    Settings_save();
                }
                A.textFor = 0; A.raw[0] = 0; A.query[0] = 0; A.screen = SC_SETTINGS; A.custPage = true; return;
            }
            if (k == K_L1 || k == K_R1 || k == K_Y || (k == K_RIGHT && A.keySel % 10 == 9)) { if (k == K_Y && strlen(A.raw) + 1 < sizeof(A.raw)) strcat(A.raw, " "); return; }
        }
        if (A.wordEntry) {
            /* adding a blocked word for kids mode: the keyboard types it, START/Tìm saves it */
            bool go = k == K_START || (k == K_A && !strcmp(KEYS[A.keySel], "go"));
            if (go) {
                update_query();
                if (Kids_addWord(A.query)) toast("Đã thêm từ khóa cấm: %s", A.query); else toast("Từ khóa trống hoặc đã có");
                A.wordEntry = false; A.raw[0] = 0; A.screen = SC_KIDS; A.kidsPage = 3; A.kidsListSel = K.nwords ? K.nwords - 1 : 0; return;
            }
            if (k == K_B && !A.raw[0]) { A.wordEntry = false; A.screen = SC_KIDS; A.kidsPage = 3; return; }
            if (k == K_L1 || k == K_R1 || k == K_Y || (k == K_RIGHT && A.keySel % 10 == 9)) { if (k == K_Y && strlen(A.raw) + 1 < sizeof(A.raw)) strcat(A.raw, " "); return; }
        }
        if (A.results) {
            if (k == K_UP && A.resultSel > 0) A.resultSel--;
            else if (k == K_DOWN && A.resultSel + 1 < A.found.count) A.resultSel++;
            else if (k == K_DOWN) more_results();
            else if (A.channelView && (k == K_L1 || k == K_R1) && A.chanMode < 2) { A.chanMode = !A.chanMode; chan_load(); return; }
            else if (A.channelView && A.chanMode == 1 && (k == K_A || k == K_X) && A.found.count) {   /* open (X: open and keep) a playlist */
                VideoItem *pl = &A.found.items[A.resultSel];
                snprintf(A.plId, sizeof(A.plId), "%s", pl->pl_id); snprintf(A.plTitle, sizeof(A.plTitle), "%s", pl->title);
                A.chanPlSel = A.resultSel; A.chanMode = 2; A.plSaveWhenLoaded = k == K_X; chan_load(); return;
            }
            else if (A.channelView && A.chanMode == 2 && k == K_X) { if (A.searchJob || !A.foundEnd) { A.plSaveWhenLoaded = true; toast("Đang tải hết các tập, xong sẽ lưu…"); } else chan_savePlaylist(); }
            else if (A.channelView && A.chanMode == 2 && k == K_Y) {   /* newest first <-> episode 1 first */
                if (A.searchJob || !A.foundEnd) toast("Đang tải hết các tập, đợi một chút…");
                else if (A.found.count > 1) { A.plOrdered = true; chan_reverse(); toast("Đã đảo thứ tự các tập"); }
                return;
            }
            else if (A.channelView && A.chanMode == 2 && k == K_B) { int back = A.chanPlSel; A.chanMode = 1; A.plSaveWhenLoaded = false; chan_load(); A.chanPlSel = back; return; }
            else if (k == K_A && A.found.count) {
                open_video(&A.found.items[A.resultSel], &A.found, A.resultSel); A.screen = SC_WATCH;
                if (A.channelView && A.chanMode == 2) A.moreDone = true;   /* a playlist plays its own episodes in order and stops at the last: no unrelated suggestions after it */
            }
            else if (k == K_X && A.found.count) { toast(Store_toggleLater(&A.found.items[A.resultSel]) ? "Đã thêm vào Xem sau" : "Đã bỏ khỏi Xem sau"); Store_save(); }
            else if (k == K_B) { if (A.channelView) { if (A.chanFromHome) { A.screen = SC_HOME; A.focus = 3; } else { A.screen = SC_LIBRARY; A.libTab = 2; } A.channelView = false; } else A.results = false; }
            else if (k == K_Y) { A.screen = SC_HOME; A.focus = 0; }
            else if (k == K_SELECT && !A.channelView) { open_panel(PANEL_FILTER); return; }
            if (A.resultSel + 4 >= A.found.count) more_results();
            return;
        }
        const VideoList *rec = Store_recentSearches();
        if (A.searchFocus == 1) {   /* recent searches */
            int n = rec->count < 8 ? rec->count : 8;
            if (!n) { A.searchFocus = 0; return; }
            if (k == K_UP && A.recentSel > 0) A.recentSel--;
            else if (k == K_DOWN && A.recentSel + 1 < n) A.recentSel++;
            else if (k == K_LEFT || k == K_B) A.searchFocus = 0;
            else if (k == K_A || k == K_START) {
                char q[256]; snprintf(q, sizeof(q), "%s", rec->items[A.recentSel].title);
                snprintf(A.raw, sizeof(A.raw), "%s", q); A.rawLiteral = true; update_query();
                run_search(q);
            } else if (k == K_X) { Store_removeSearch(A.recentSel); Store_save(); if (A.recentSel && A.recentSel >= Store_recentSearches()->count) A.recentSel--; if (!Store_recentSearches()->count) A.searchFocus = 0; }
            return;
        }
        int col = A.keySel % 10, row = A.keySel / 10;
        size_t qlen = strlen(A.raw);
        if (k == K_LEFT) A.keySel = row * 10 + (col + 9) % 10;
        else if (k == K_RIGHT) { if (col == 9 && rec->count) { A.searchFocus = 1; if (A.recentSel >= rec->count) A.recentSel = 0; } else A.keySel = row * 10 + (col + 1) % 10; }
        else if (k == K_UP) A.keySel = ((row + 3) % 4) * 10 + col;
        else if (k == K_DOWN) A.keySel = ((row + 1) % 4) * 10 + col;
        else if (k == K_B && qlen) { A.raw[qlen - 1] = 0; if (!A.raw[0]) A.rawLiteral = false; }
        else if (k == K_B) { A.screen = SC_HOME; A.focus = 0; }
        else if (k == K_Y) { if (qlen + 1 < sizeof(A.raw)) strcat(A.raw, " "); }
        else if (k == K_SELECT) { A.telexOff = !A.telexOff; toast(A.telexOff ? "Tắt gõ Telex · gõ chữ không dấu" : "Bật gõ Telex · vd: vieetj = việt"); }
        else if (k == K_X) { A.raw[0] = 0; A.rawLiteral = false; }
        else if (k == K_L1 || k == K_R1) { if (rec->count) { A.searchFocus = 1; A.recentSel = 0; } }
        else if (k == K_A || k == K_START) {
            const char *key = KEYS[A.keySel];
            if (k == K_A && (!strcmp(key, "sym") || !strcmp(key, "abc"))) kb_sym = !kb_sym;
            else if (k == K_A && !strcmp(key, "del")) { if (qlen) A.raw[qlen - 1] = 0; }
            else if (k == K_A && !strcmp(key, "space")) { if (qlen + 1 < sizeof(A.raw)) strcat(A.raw, " "); }
            else if (k == K_START || !strcmp(key, "go")) { update_query(); run_search(A.query); }
            else if (qlen + strlen(key) < sizeof(A.raw)) strcat(A.raw, key);
        }
        return;
    }
    case SC_WATCH: {
        if (A.watchFocus == 2) {   /* the buttons beside the player */
            static const int ids[5] = {4, 3, OPT_DOWNLOAD, 0, 1};
            int s = A.btnSel, nn = A.queue.count - A.qpos - 1;
            if (k == K_B) { A.watchFocus = 0; return; }
            if (k == K_A) { run_opt(ids[s]); A.panelDirect = true; return; }
            if (k == K_UP) { if (s >= 3) A.btnSel = s - 2; else if (s) A.btnSel = 0; return; }
            if (k == K_DOWN) { if (s == 0) A.btnSel = 2; else if (s <= 2) A.btnSel = s + 2; else if (nn > 0) { A.watchFocus = 1; A.nextSel = 0; } return; }
            if (k == K_LEFT) { if (s == 2 || s == 4) A.btnSel = s - 1; else A.watchFocus = 0; return; }
            if (k == K_RIGHT) { if (s == 1 || s == 3) A.btnSel = s + 1; return; }
        }
        if (k == K_B) {   /* back to the list the video was opened from (a playlist, a channel, search, library) */
            A.screen = A.backScreen == SC_SEARCH || A.backScreen == SC_LIBRARY ? A.backScreen : SC_HOME;
            if (A.screen == SC_HOME) A.focus = 0;
            return;
        }
        if (k == K_Y) { A.screen = SC_FULL; A.osd = true; A.osdUntil = SDL_GetTicks() + 3000; return; }
        int nnext = A.queue.count - A.qpos - 1; if (nnext < 0) nnext = 0;
        if (A.watchFocus == 1) {
            /* the suggestion row only moves the selection: never seeks */
            if (k == K_LEFT) { if (A.nextSel > 0) A.nextSel--; }
            else if (k == K_RIGHT) { if (A.nextSel + 1 < nnext) A.nextSel++; else if (A.moreJob) flash(T("Đang tải thêm gợi ý…")); }
            else if (k == K_L2) { A.nextSel = A.nextSel >= 4 ? A.nextSel - 4 : 0; }
            else if (k == K_R2) { A.nextSel = A.nextSel + 4 < nnext ? A.nextSel + 4 : (nnext ? nnext - 1 : 0); }
            else if (k == K_UP) A.watchFocus = 0;
            else if (k == K_A && nnext > 0) play_index(A.qpos + 1 + A.nextSel);
            else if (k != K_DOWN) playback_key(k);
            return;
        }
        if (k == K_DOWN) { if (nnext > 0) { A.watchFocus = 1; A.nextSel = 0; } return; }
        if (k == K_UP && A.watchFocus == 0 && A.panel == PANEL_NONE) { A.watchFocus = 2; A.btnSel = 0; return; }
        playback_key(k);
        return;
    }
    case SC_FULL: {
        if (A.zoomMode) { zoom_key(k); return; }
        if (k == K_B || k == K_Y) { A.screen = SC_WATCH; return; }
        if (k == K_DOWN) { A.zoomMode = true; A.zoomShownAt = SDL_GetTicks(); return; }   /* like pinch-to-zoom on a phone */
        if (k == K_UP) { A.osd = true; A.osdUntil = SDL_GetTicks() + 3000; return; }
        playback_key(k);
        return;
    }
    }
}

/* ---------- drawing ---------- */
static void draw_logo(int x, int y) {
    D_roundRing(x, y + 6, 36, 28, 6, 3, C_TOMATO);
    D_tri(x + 13, y + 12, x + 13, y + 26, x + 25, y + 19, C_TOMATO);
    D_line(x + 11, y, x + 18.5f, y + 6.5f, 2.6f, C_TOMATO); D_line(x + 26, y, x + 18.5f, y + 6.5f, 2.6f, C_TOMATO);
    int w = D_text(F_PIXEL, 46, "NXT", x + 48, y - 8, C_INK, 0, AL_LEFT);
    int w2 = D_text(F_PIXEL, 46, "TUBE", x + 48 + w, y - 8, C_TOMATO, 0, AL_LEFT);
    int bx = x + 48 + w + w2 + 10;
    D_round(bx, y + 10, 64, 24, 4, C_MUSTARD);
    D_text(F_PIXEL, 22, "RETRO", bx + 32, y + 9, C_DARK, 0, AL_CENTER);
}
static void draw_stripes(int y) { D_rect(0, y, SCREEN_W, 2, C_TOMATO); D_rect(0, y + 2, SCREEN_W, 2, C_MUSTARD); D_rect(0, y + 4, SCREEN_W, 2, C_INK); }

/* a channel's real picture as a disc, when the Google account told us where it is; false = draw the initials */
static bool draw_avatar(const char *cid, const char *name, int cx, int cy, int r, SDL_Color bg) {
    char key[16];
    if (!Account_avatarKey(cid, name, key)) return false;
    SDL_Texture *t = Thumbs_get(key);
    if (!t) return false;
    SDL_Rect q = {cx - r, cy - r, 2 * r, 2 * r};
    SDL_RenderCopy(A.ren, t, NULL, &q);
    D_corners(q.x, q.y, q.w, q.h, r, bg);
    D_ring(cx, cy, r, 2, C_BLACK);
    return true;
}
static void draw_card(int x, int y, int w, const VideoItem *v, bool selected, double progress, const char *meta_override, bool channel_card) {
    if (selected) { x -= 3; y -= 3; }
    int th = (w - 16) * 9 / 16, h = 8 + th + 10 + 55 + 4 + 23 + 8;
    if (selected) { D_shadow(x, y, w, h, 16, 9); D_round(x, y, w, h, 16, C_RAISED); D_focus(x + 4, y + 4, w - 8, h - 8, 12); }
    SDL_Color bg = selected ? C_RAISED : C_BG;
    SDL_Rect tr = {x + 8, y + 8, w - 16, th};
    if (channel_card) {
        D_round(tr.x, tr.y, tr.w, tr.h, 12, C_BAR); D_roundRing(tr.x, tr.y, tr.w, tr.h, 12, 2, C_BLACK);
        int r = 52, cx = tr.x + tr.w / 2, cy = tr.y + tr.h / 2;
        D_circle(cx + 6, cy + 6, r, C_BLACK);
        if (!draw_avatar(v->channel_id, v->title, cx, cy, r, C_BAR)) {
            D_circle(cx, cy, r, avatar_color(v->title)); D_ring(cx, cy, r, 3, C_BLACK);
            char ini[16]; initials(v->title, ini); D_text(F_XBOLD, 34, ini, cx, cy - D_fontHeight(F_XBOLD, 34) / 2, C_INK, 0, AL_CENTER);
        }
    } else {
        D_thumb(v->id, tr, bg);
        char badge[24];
        if (v->live) {
            int bw = D_textW(F_XBOLD, 15, "TRỰC TIẾP") + 16;
            D_round(tr.x + tr.w - bw - 8, tr.y + tr.h - 32, bw, 24, 4, C_TOMATO);
            D_text(F_XBOLD, 15, "TRỰC TIẾP", tr.x + tr.w - bw / 2 - 8, tr.y + tr.h - 30, C_DARK, 0, AL_CENTER);
        } else if (v->duration > 0) {
            fmt_time(v->duration, badge, sizeof(badge));
            int bw = D_textW(F_PIXEL, 24, badge) + 14;
            D_round(tr.x + tr.w - bw - 8, tr.y + tr.h - 36, bw, 28, 4, RGBA(8, 7, 12, 220));
            D_text(F_PIXEL, 24, badge, tr.x + tr.w - bw / 2 - 8, tr.y + tr.h - 36, C_INK, 0, AL_CENTER);
        }
        if (Store_hasDownload(v->id)) {
            int bw = D_textW(F_XBOLD, 14, "ĐÃ TẢI") + 14;
            D_round(tr.x + 8, tr.y + 8, bw, 22, 4, C_MUSTARD);
            D_text(F_XBOLD, 14, "ĐÃ TẢI", tr.x + 8 + bw / 2, tr.y + 10, C_DARK, 0, AL_CENTER);
        }
        if (progress > 0) { D_rect(tr.x, tr.y + tr.h - 6, tr.w, 6, RGBA(244, 239, 230, 80)); D_rect(tr.x, tr.y + tr.h - 6, (int)(tr.w * progress), 6, C_TOMATO); }
    }
    int ty = y + 8 + th + 10;
    int tx = x + 10, tw = w - 20;
    if (!channel_card) {
        SDL_Color ac = avatar_color(v->channel);
        D_circle(x + 30, ty + 20, 20, C_BLACK);
        if (!draw_avatar(v->channel_id, v->channel, x + 30, ty + 20, 19, bg)) {
            D_circle(x + 30, ty + 20, 18, ac);
            char ini[16]; initials(v->channel, ini); D_text(F_XBOLD, 15, ini, x + 30, ty + 20 - D_fontHeight(F_XBOLD, 15) / 2, C_INK, 0, AL_CENTER);
        }
        tx = x + 62; tw = w - 72;
    }
    D_textBox(F_SEMI, 22, v->title, tx, ty - 2, tw, 2, 28, C_INK);
    char meta[200], views[64];
    if (meta_override) snprintf(meta, sizeof(meta), "%s", meta_override);
    else { fmt_views(v->views, v->live, views, sizeof(views)); snprintf(meta, sizeof(meta), "%s%s%s", v->channel, *views ? " · " : "", views); }
    D_text(F_REG, 18, meta, tx, ty + 56, C_MUTED, tw, AL_LEFT);
}

static void draw_nav(int active, int focus_sel) {
    D_rect(0, 692, SCREEN_W, 76, C_BAR); D_rect(0, 692, SCREEN_W, 2, C_RAISED);
    const char *icons[5] = {"house", "search", "list-video", "library", "settings"}, *labels[5] = {"Trang chủ", "Tìm kiếm", "Kênh", "Thư viện", "Cài đặt"};
    int cw = SCREEN_W / 5;
    for (int i = 0; i < 5; i++) {
        int cx = i * cw + cw / 2;
        if (i == focus_sel) { D_round(i * cw + 8, 700, cw - 16, 62, 12, C_RAISED); D_roundRing(i * cw + 8, 700, cw - 16, 62, 12, 4, C_MUSTARD); }
        SDL_Color c = i == active ? C_INK : C_DIM;
        if (i == active) D_round(cx - 22, 696, 44, 4, 2, C_TOMATO);
        D_icon(icons[i], cx - 14, 706, 28, c);
        D_text(i == active ? F_BOLD : F_MED, 16, labels[i], cx, 738, c, cw - 8, AL_CENTER);
    }
    /* section switch hint at the bar edges */
    D_text(F_PIXEL, 20, KN(K_L2), 6, 708, C_DIM, 0, AL_LEFT);
    D_text(F_PIXEL, 20, KN(K_R2), SCREEN_W - 6, 708, C_DIM, 0, AL_RIGHT);
}
/* status for drawing: a seek still being collected shows its target already */
static void ui_status(PlayerStatus *st) {
    Player_status(st);
    if (A.seekPending) { st->position = A.seekTarget; st->buffered = 0; }
}
static void draw_mini(void) {
    D_rect(0, 608, SCREEN_W, 84, C_SURFACE); D_rect(0, 608, SCREEN_W, 2, C_BLACK);
    SDL_Texture *t; int w, h;
    Player_present(A.ren, &t, &w, &h);
    PlayerStatus st; ui_status(&st);
    SDL_Rect v = {12, 614, 128, 72};
    if (st.audio_only || !t) D_thumb(A.cur.id, v, C_SURFACE); else D_video(t, w, h, v);
    D_roundRing(v.x, v.y, v.w, v.h, 6, 2, C_BLACK);
    if (st.state == PS_PAUSED) D_tri(v.x + 52, v.y + 22, v.x + 52, v.y + 50, v.x + 76, v.y + 36, C_INK);
    if (st.duration > 0) { D_rect(v.x, v.y + v.h - 4, v.w, 4, RGBA(244, 239, 230, 70)); D_rect(v.x, v.y + v.h - 4, (int)(v.w * fmin(1, st.position / st.duration)), 4, C_TOMATO); }
    D_text(F_SEMI, 20, A.cur.title, 156, 622, C_INK, SCREEN_W - 424, AL_LEFT);
    char tm[64], a[24], b[24]; fmt_time(st.position, a, sizeof(a)); fmt_time(st.duration, b, sizeof(b));
    if (st.live) snprintf(tm, sizeof(tm), "%s", T("TRỰC TIẾP")); else if (A.resolveJob) snprintf(tm, sizeof(tm), "%s", T("Đang lấy luồng…")); else snprintf(tm, sizeof(tm), "%s / %s", a, b);
    D_text(A.resolveJob ? F_MED : F_PIXEL, A.resolveJob ? 18 : 24, tm, 156, 652, C_MUTED, 0, AL_LEFT);
    D_hint(SCREEN_W - 214, 637, KN(K_SELECT), "Mở lại");
}

static int grid_vh(void) { return A.hasCur ? 462 : 546; }
static void card_meta(const VideoList *l, int i, int libtab, char *meta, size_t n, const char **mo, double *progress) {
    *mo = NULL; *progress = libtab == 0 ? Store_historyProgress(i) : libtab < 0 ? l->items[i].watched : 0;
    if (libtab == 0) { snprintf(meta, n, "%s · %s", l->items[i].channel, *progress >= 0.97 ? T("đã xem hết") : T("xem tiếp")); *mo = meta; }
    if (libtab == 2) { int f = channel_new(l->items[i].channel_id); if (f) snprintf(meta, n, T("%d video mới · A xem"), f); else snprintf(meta, n, "%s", T("A xem video mới của kênh")); *mo = meta; }
    if (libtab >= 4 && libtab < 4 + PL_count()) { snprintf(meta, n, "%s · %s", l->items[i].channel, T("X bỏ khỏi danh sách")); *mo = meta; }
    if (libtab == 3) { snprintf(meta, n, "%s · %s", l->items[i].channel, T("xem không cần mạng")); *mo = meta; }
}
static int grid_y0 = 146;   /* top of the grid: lower while the channel row sits over the Subscriptions feed */
static void draw_grid(const VideoList *l, int sel, bool focus, float *scroll, int libtab, bool loading_more, bool at_end) {
    int vh = grid_vh() - (grid_y0 - 146);
    const int gc = GCOLS, gx = (SCREEN_W - (gc * 332 - 20)) / 2;
    int row = sel / gc; float target = row * 298 + 306 - vh; if (target < 0) target = 0;
    *scroll += (target - *scroll) * 0.35f; if (fabsf(target - *scroll) < 1) *scroll = target;
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, grid_y0, SCREEN_W, vh});
    int first = (int)(*scroll / 298) * gc;
    for (int i = first; i < l->count && i < first + 3 * gc; i++) {
        int x = gx + (i % gc) * 332, y = grid_y0 + 18 + (i / gc) * 298 - (int)*scroll;
        if (y > grid_y0 + vh) break;
        char meta[200]; const char *mo; double progress;
        card_meta(l, i, libtab, meta, sizeof(meta), &mo, &progress);
        if (!(focus && i == sel)) draw_card(x, y, 312, &l->items[i], false, progress, mo, libtab == 2);
    }
    if (focus && sel < l->count) {
        int i = sel, x = gx + (i % gc) * 332, y = grid_y0 + 18 + (i / gc) * 298 - (int)*scroll;
        char meta[200]; const char *mo; double progress;
        card_meta(l, i, libtab, meta, sizeof(meta), &mo, &progress);
        draw_card(x, y, 312, &l->items[i], true, progress, mo, libtab == 2);
    }
    /* footer below the last row: loading more / end of list */
    int fy = grid_y0 + 18 + ((l->count + gc - 1) / gc) * 298 - (int)*scroll;
    if (fy < grid_y0 + vh) {
        if (loading_more) { D_spinner(SCREEN_W / 2 - 120, fy + 24, 12, C_MUSTARD); D_text(F_MED, 18, "Đang tải thêm video…", SCREEN_W / 2 - 96, fy + 12, C_MUTED, 0, AL_LEFT); }
        else if (at_end) D_text(F_MED, 18, "Hết danh sách", SCREEN_W / 2, fy + 12, C_DIM, 0, AL_CENTER);
    }
    SDL_RenderSetClipRect(A.ren, NULL);
}
static void draw_chips(const char *const *labels, int n, int active, bool focused, int y) {
    /* the row scrolls so the chosen chip (and a bit of its neighbour) is always in view */
    int xs[48], ws[48], total = 24; if (n > 48) n = 48;
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) { ws[i] = D_textW(F_SEMI, 21, T(labels[i])) + 36; xs[i] = total; total += ws[i] + 12; }
    static float off; static int last_n = -1;
    int want = 0, view = SCREEN_W - 24;
    if (active >= 0 && active < n) {
        int right = xs[active] + ws[active] + (active + 1 < n ? 48 : 0), left = xs[active] - (active > 0 ? 48 : 0) - 24;
        want = (int)off;
        if (right - want > view) want = right - view;
        if (left < want) want = left;
        if (want > total - 12 - view) want = total - 12 - view;
        if (want < 0) want = 0;
    }
    if (last_n != n) { off = (float)want; last_n = n; }
    off += (want - off) * 0.35f; if (fabsf(want - off) < 1) off = (float)want;
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, y - 10, SCREEN_W, 64});
    for (int i = 0; i < n; i++) {
        const char *lab = T(labels[i]);
        int w = ws[i], x = xs[i] - (int)off;
        bool on = i == active;
        if (x + w < 0 || x > SCREEN_W) continue;
        D_round(x, y, w, 44, 10, on ? C_INK : C_SURFACE);
        if (!on) D_roundRing(x, y, w, 44, 10, 2, C_LINE);
        if (on && focused) D_roundRing(x - 7, y - 7, w + 14, 58, 14, 4, C_MUSTARD);
        D_text(F_SEMI, 21, lab, x + w / 2, y + 22 - D_fontHeight(F_SEMI, 21) / 2, on ? C_DARK : C_INK, 0, AL_CENTER);
    }
    SDL_RenderSetClipRect(A.ren, NULL);
    /* more chips beyond the edge: a soft fade with an arrow */
    if (off > 1) { for (int k = 0; k < 28; k++) D_rect(k, y - 4, 1, 52, RGBA(0x16, 0x14, 0x1C, (Uint8)(255 - k * 9))); D_tri(14, y + 14, 14, y + 30, 6, y + 22, C_MUTED); }
    if (total - 12 - (int)off > view + 2) { for (int k = 0; k < 28; k++) D_rect(SCREEN_W - 1 - k, y - 4, 1, 52, RGBA(0x16, 0x14, 0x1C, (Uint8)(255 - k * 9))); D_tri(SCREEN_W - 14, y + 14, SCREEN_W - 14, y + 30, SCREEN_W - 6, y + 22, C_MUTED); }
}
static void draw_empty(const char *title, const char *note, bool loading) {
    int cy = 146 + grid_vh() / 2;
    if (loading) D_spinner(SCREEN_W / 2, cy - 40, 30, C_MUSTARD);
    D_text(F_BOLD, 24, title, SCREEN_W / 2, cy + 6, C_INK, 900, AL_CENTER);
    if (note && *note) D_text(F_REG, 19, note, SCREEN_W / 2, cy + 44, C_MUTED, 900, AL_CENTER);
}
/* ---------- status in the header: clock, battery, Wi-Fi, Bluetooth, USB DAC ---------- */
static int status_min = 300;       /* the screen's title ends here: the status stays right of it */
static void draw_battery(int x, int cy, const SysStatus *st) {
    /* body 36x20 with a nub; fill by level (green while charging, red when low) */
    int bw = 36, bh = 20, y = cy - bh / 2;
    SDL_Color edge = C_MUTED;
    D_round(x, y, bw, bh, 5, edge); D_round(x + 2, y + 2, bw - 4, bh - 4, 3, C_BG);
    D_round(x + bw, cy - 4, 4, 8, 2, edge);
    int pct = st->battery < 0 ? 0 : st->battery;
    SDL_Color fill = st->plugged ? RGBA(0x6B, 0xCB, 0x77, 255) : pct <= 15 ? C_TOMATO : pct <= 30 ? C_MUSTARD : C_INK;
    int fw = (bw - 8) * pct / 100; if (pct > 0 && fw < 3) fw = 3;
    if (fw > 0) D_round(x + 4, y + 4, fw, bh - 8, 2, fill);
    if (st->plugged) D_icon("zap", x + bw / 2 - 9, cy - 9, 18, st->charging || pct < 60 ? C_DARK : C_DARK);
}
static int draw_status(int right, int min_left, int cy) {
    SysStatus st; Sys_status(&st);
    char clock[8] = "";
    time_t now = time(NULL); struct tm tmv;
    if (now > 1600000000 && localtime_r(&now, &tmv)) strftime(clock, sizeof(clock), "%H:%M", &tmv);   /* no clock set: hide it */
    char pct[8] = ""; if (st.battery >= 0) snprintf(pct, sizeof(pct), "%d%%", st.battery);
    /* items by priority: battery, clock, Wi-Fi, Bluetooth, DAC; drop the last ones if space is short */
    int wbat = st.battery >= 0 ? D_textW(F_SEMI, 19, pct) + 6 + 40 : 0;
    int wclk = clock[0] ? D_textW(F_SEMI, 20, clock) : 0;
    int wwifi = st.wifi ? 26 : 0, wbt = st.bt ? 22 : 0, wdac = (A.usbCard >= 0 || (getenv("NXT_TUBE_FAKE_STATUS") && strchr(getenv("NXT_TUBE_FAKE_STATUS"), 'd'))) ? D_textW(F_BOLD, 14, "DAC") + 14 : 0;
    if (S.status_hide & 1) wbat = 0;
    if (S.status_hide & 2) wwifi = 0;
    if (S.status_hide & 4) wbt = 0;
    if (S.status_hide & 8) wclk = 0;
    if (S.status_hide & 16) wdac = 0;
    int w[5] = {wbat, wclk, wwifi, wbt, wdac}, gap = 14, room = right - min_left, used = 0;
    bool on[5] = {0};
    for (int i = 0; i < 5; i++) if (w[i] && used + w[i] + (used ? gap : 0) <= room) { on[i] = true; used += w[i] + (used ? gap : 0); }
    int x = right;
    /* right to left: clock, battery, Wi-Fi, Bluetooth, DAC */
    if (on[1]) { x -= wclk; D_text(F_SEMI, 20, clock, x, cy - D_fontHeight(F_SEMI, 20) / 2, C_INK, 0, AL_LEFT); x -= gap; }
    if (on[0]) {
        x -= 40; draw_battery(x, cy, &st);
        int tw = D_textW(F_SEMI, 19, pct); x -= 6 + tw;
        D_text(F_SEMI, 19, pct, x, cy - D_fontHeight(F_SEMI, 19) / 2, st.battery <= 15 && !st.plugged ? C_TOMATO : C_MUTED, 0, AL_LEFT);
        x -= gap;
    }
    if (on[2]) {
        x -= 26; D_icon("wifi", x, cy - 13, 26, C_LINE);
        if (st.wifi < 3) D_icon(st.wifi == 2 ? "wifi-2" : "wifi-1", x, cy - 13, 26, C_MUTED); else D_icon("wifi", x, cy - 13, 26, C_MUTED);
        x -= gap;
    }
    if (on[3]) { x -= 22; D_icon("bluetooth", x - 2, cy - 13, 26, RGBA(0x6C, 0xA8, 0xFF, 255)); x -= gap; }
    if (on[4]) {
        x -= wdac; D_round(x, cy - 12, wdac, 24, 6, C_MUSTARD);
        D_text(F_BOLD, 14, "DAC", x + wdac / 2, cy - D_fontHeight(F_BOLD, 14) / 2, C_DARK, 0, AL_CENTER);
        x -= gap;
    }
    return x;
}
static int header_hints(int right, const char *const *keys, const char *const *texts, int n) {
    int x = right;
    for (int i = 0; i < n; i++) {
        int kw = D_textW(F_PIXEL, 24, keys[i]) + (strlen(keys[i]) > 1 ? 14 : 0); if (kw < 28) kw = 28;
        x -= kw + 8 + D_textW(F_MED, 18, texts[i]) + 18;
        D_hint(x, 24, keys[i], texts[i]);
    }
    draw_status(x - 22, status_min, 38);
    status_min = 300;
    return x;
}
/* the row of subscribed channels (Subscriptions tab): avatar, name, a dot when it has new videos */
#define STRIP_H 112
static void draw_strip(bool focused) {
    const VideoList *ch = Store_channels(); int n = strip_count();
    const int cw = 118, x0 = 24, y = 146;
    int sel = A.stripSel > n ? n : A.stripSel;
    float want = (sel + 1) * cw + x0 > SCREEN_W - 24 ? (float)((sel + 1) * cw + x0 - (SCREEN_W - 24)) : 0;
    if (!focused) want = 0;
    A.stripScroll += (want - A.stripScroll) * 0.35f; if (fabsf(want - A.stripScroll) < 1) A.stripScroll = want;
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, y, SCREEN_W, STRIP_H});
    for (int i = 0; i <= n; i++) {
        int x = x0 + i * cw - (int)A.stripScroll, cx = x + cw / 2 - 4, cy = y + 38;
        if (x + cw < 0 || x > SCREEN_W) continue;
        bool on = focused && i == sel;
        if (on) { D_round(x, y + 2, cw - 8, STRIP_H - 6, 12, C_RAISED); D_roundRing(x - 3, y - 1, cw - 2, STRIP_H, 14, 3, C_MUSTARD); }
        char name[64], ini[16];
        if (i == n) {
            D_circle(cx, cy, 28, C_INK); D_ring(cx, cy, 28, 2, C_BLACK); D_text(F_XBOLD, 26, "›", cx, cy - D_fontHeight(F_XBOLD, 26) / 2 - 2, C_DARK, 0, AL_CENTER);
            snprintf(name, sizeof(name), T("Tất cả %d kênh"), ch->count);
        } else {
            const VideoItem *c = &ch->items[strip_idx[i]];
            D_circle(cx + 3, cy + 3, 28, C_BLACK);
            if (!draw_avatar(c->channel_id, c->title, cx, cy, 28, on ? C_RAISED : C_BG)) {
                D_circle(cx, cy, 28, avatar_color(c->title)); D_ring(cx, cy, 28, 2, C_BLACK);
                initials(c->title, ini); D_text(F_XBOLD, 20, ini, cx, cy - D_fontHeight(F_XBOLD, 20) / 2, C_INK, 0, AL_CENTER);
            }
            if (channel_new(c->channel_id) > 0) { D_circle(cx + 21, cy - 21, 8, C_BLACK); D_circle(cx + 21, cy - 21, 6, C_MUSTARD); }
            snprintf(name, sizeof(name), "%s", c->title);
        }
        D_text(F_SEMI, 14, name, cx, y + 76, C_INK, cw - 14, AL_CENTER);
    }
    SDL_RenderSetClipRect(A.ren, NULL);
}
static void draw_home(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BG);
    draw_logo(24, 20);
    const char *k[2] = {KN(K_B), KN(K_Y)}, *t[2] = {"Thoát", "Tìm kiếm"};
    status_min = 292;
    if (K.enabled) {
        char b[96], m[32];
        if (K.daily_min) { fmt_minutes(Kids_leftToday(), m, sizeof(m)); snprintf(b, sizeof(b), T("Trẻ em · còn %s"), m); }
        else snprintf(b, sizeof(b), "%s", T("Chế độ trẻ em"));
        status_min = 292 + D_textW(F_BOLD, 17, b) + 24 + 16;
    }
    header_hints(SCREEN_R - 50, k, t, 2);
    D_circle(SCREEN_W - 47, 38, 23, C_BLACK); D_circle(SCREEN_W - 47, 38, 21, C_MUSTARD); D_text(F_XBOLD, 18, "NX", SCREEN_W - 47, 38 - D_fontHeight(F_XBOLD, 18) / 2, C_DARK, 0, AL_CENTER);
    draw_stripes(76);
    if (K.enabled) {
        char b[96], m[32];
        if (K.daily_min) { fmt_minutes(Kids_leftToday(), m, sizeof(m)); snprintf(b, sizeof(b), T("Trẻ em · còn %s"), m); }
        else snprintf(b, sizeof(b), "%s", T("Chế độ trẻ em"));
        int bw = D_textW(F_BOLD, 17, b) + 24;
        D_round(292, 24, bw, 32, 16, C_MUSTARD); D_text(F_BOLD, 17, b, 292 + bw / 2, 30, C_DARK, 0, AL_CENTER);
    }
    { const char *labs[CH_N]; for (int i = 0; i < nchips; i++) labs[i] = chip_label(i); draw_chips(labs, nchips, A.tab, A.focus == 1, 92); }
    Feed *f = &A.feed[A.tab];
    VideoList *l = &f->list;
    bool busy = feed_busy(f);
    if (A.sel >= l->count && l->count) A.sel = l->count - 1;
    if (A.focus == 3 && !strip_on()) A.focus = 0;
    /* the channel row shows while the feed is at its first row (or the row itself is in use) */
    bool strip = strip_on() && (A.focus == 3 || A.focus == 1 || A.sel < GCOLS);
    grid_y0 = strip ? 146 + STRIP_H : 146;
    if (strip) draw_strip(A.focus == 3);
    if (l->count) { draw_grid(l, A.sel, A.focus == 0, &A.scroll, -1, busy && !f->replacing, f->exhausted); }
    else if (busy) draw_empty(T("Đang tải danh sách video…"), T("Lần đầu có thể mất vài giây"), true);
    else if (f->err[0]) draw_empty(T("Chưa tải được danh sách"), f->err, false);
    else draw_empty(T("Chưa có video"), T("Bấm A để tải lại"), false);
    grid_y0 = 146;
    if (busy && f->replacing && l->count) D_spinner(SCREEN_R - 18, 146 + 18, 10, C_MUSTARD);
    if (A.hasCur) draw_mini();
    draw_nav(0, A.focus == 2 ? A.navSel : -1);
}
static void draw_library(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BG);
    D_text(F_XBOLD, 34, A.libTab == 2 ? "Kênh" : "Thư viện", 24, 16, C_INK, 0, AL_LEFT);
    if (Download_busy()) D_text(F_MED, 17, Download_status(), 230, 28, C_MUSTARD, 420, AL_LEFT);
    char l1r1[16]; snprintf(l1r1, sizeof(l1r1), "%s %s", KN(K_L1), KN(K_R1));
    const char *k[3] = {KN(K_B), l1r1, KN(K_START)}, *t[3] = {"Về", "Đổi mục", "Xóa danh sách"};
    status_min = Download_busy() ? 660 : 24 + D_textW(F_XBOLD, 34, T(A.libTab == 2 ? "Kênh" : "Thư viện")) + 30;
    header_hints(SCREEN_R, k, t, A.libTab >= 5 && A.libTab < 4 + PL_count() ? 3 : 2);   /* your own playlists can be deleted */
    draw_stripes(76);
    const char *tabs[4] = {"Lịch sử", "Xem sau", "Kênh theo dõi", "Đã tải"};
    bool liked_tab = Account_signedIn() && !K.enabled;
    int ntabs = 4 + PL_count() + (liked_tab ? 1 : 0); if (ntabs > 40) ntabs = 40;
    if (A.libTab >= ntabs) A.libTab = 0;
    char lbl[40][72]; const char *lp[40];
    int counts[4] = {Store_history()->count, Store_later()->count, Store_channels()->count, Store_downloads()->count};
    int fresh = channels_new_total();
    for (int i = 0; i < 4; i++) {
        if (i == 2 && fresh) snprintf(lbl[i], sizeof(lbl[i]), T("%s %d · %d mới"), T(tabs[i]), counts[i], fresh);
        else snprintf(lbl[i], sizeof(lbl[i]), "%s %d", T(tabs[i]), counts[i]);
        lp[i] = lbl[i];
    }
    for (int i = 4; i < 4 + PL_count() && i < ntabs; i++) { snprintf(lbl[i], sizeof(lbl[i]), "%s %d", T(PL_name(i - 4)), PL_list(i - 4)->count); lp[i] = lbl[i]; }
    if (liked_tab) { int i = ntabs - 1; snprintf(lbl[i], sizeof(lbl[i]), "%s %d", T("Đã thích (Google)"), A.likedList.count); lp[i] = lbl[i]; }
    draw_chips(lp, ntabs, A.libTab, false, 92);
    const VideoList *l = library_list();
    if (A.libSel >= l->count) A.libSel = l->count ? l->count - 1 : 0;
    if (l->count) draw_grid(l, A.libSel, true, &A.lscroll, A.libTab, false, false);
    else {
        const char *notes[5] = {"Video bạn xem sẽ hiện ở đây, kèm chỗ xem dở", "Bấm X trên một video để lưu xem sau", "Khi xem video: SELECT › Theo dõi kênh · hoặc nhập từ Google Takeout (Cài đặt)", "Khi xem video: SELECT › Tải về máy", "Khi xem video: SELECT › Thêm vào danh sách phát"};
        if (A.libTab == 4 + PL_count()) draw_empty(T(A.likedJob ? "Đang tải video đã thích…" : "Chưa có video đã thích"), T("Video bạn bấm Thích trên điện thoại, máy tính hay máy này"), A.likedJob != 0);
        else draw_empty(T("Chưa có gì ở mục này"), T(notes[A.libTab < 4 ? A.libTab : 4]), false);
    }
    if (A.hasCur) draw_mini();
    draw_nav(A.libTab == 2 ? 2 : 3, -1);
}
static void draw_panel(void);
static void draw_search(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BG);
    if (A.results && A.channelView) {
        D_text(F_XBOLD, A.chanMode == 2 ? 26 : 30, A.resultTitle, 24, A.chanMode == 2 ? 22 : 18, C_INK, SCREEN_W - 64, AL_LEFT);
        if (A.chanMode == 2) {
            char sub[260]; snprintf(sub, sizeof(sub), A.found.count ? T("%s · %d video") : "%s", A.chanTitle, A.found.count);
            D_text(F_MED, 18, sub, 24, 70, C_MUTED, SCREEN_W - 64, AL_LEFT);
        } else {
            const char *labs[2] = {"Video", "Danh sách phát"}; char l1r1[16]; snprintf(l1r1, sizeof(l1r1), "%s %s", KN(K_L1), KN(K_R1));
            draw_chips(labs, 2, A.chanMode, false, 72);
            D_hint(SCREEN_W - 190, 82, l1r1, "Đổi mục");
        }
    } else {
        D_shadow(24, 24, SCREEN_W - 54, 72, 14, 6); D_round(24, 24, SCREEN_W - 54, 72, 14, C_SURFACE); D_roundRing(24, 24, SCREEN_W - 54, 72, 14, 3, C_BLACK);
        D_icon("search", 44, 45, 30, C_MUSTARD);
        int tw = 0;
        update_query();
        if (A.query[0]) tw = D_text(F_SEMI, 30, A.query, 88, 60 - D_fontHeight(F_SEMI, 30) / 2, C_INK, 556, AL_LEFT);
        else D_text(F_REG, 28, A.textFor == 1 ? "Tên hiện ở góc trên (để trống = mặc định)…" : A.textFor == 6 ? "Tên danh sách phát mới…" : A.textFor ? "Từ khóa cho tab mới…" : A.wordEntry ? "Nhập từ khóa cấm…" : "Tìm video, kênh…", 96, 60 - D_fontHeight(F_REG, 28) / 2, RGBA(0x8F, 0x87, 0x99, 255), 0, AL_LEFT);
        if (!A.results && A.searchFocus == 0 && (SDL_GetTicks() / 500) % 2 == 0) D_rect(tw ? 88 + tw + 2 : 88, 43, 3, 34, C_MUSTARD);
        D_hint(SCREEN_W - 164, 46, KN(K_X), "Xóa hết");
        D_hint(SCREEN_W - 364, 46, KN(K_SELECT), A.telexOff ? "Telex: tắt" : "Telex: bật");
    }
    if (!A.results) {
        for (int i = 0; i < 40; i++) {
            int x = 24 + (i % 10) * 61, y = 124 + (i / 10) * 72;
            bool on = i == A.keySel && A.searchFocus == 0, go = !strcmp(KEYS[i], "go");
            const char *label = !strcmp(KEYS[i], "del") ? T("Xóa") : !strcmp(KEYS[i], "space") ? T("Cách") : go ? (A.wordEntry || A.textFor ? T(A.textFor ? "Lưu" : "Thêm") : T("Tìm")) :
                                !strcmp(KEYS[i], "sym") ? "#+=" : !strcmp(KEYS[i], "abc") ? "abc" : KEYS[i];
            if (on) { D_round(x + 3, y + 3, 53, 64, 10, C_BLACK); x -= 2; y -= 2; }
            D_round(x, y, 53, 64, 10, on ? C_MUSTARD : go ? C_TOMATO : C_SURFACE);
            D_roundRing(x, y, 53, 64, 10, 2, on || go ? C_BLACK : C_LINE);
            bool small = strlen(label) > 3 || !strcmp(KEYS[i], "sym") || !strcmp(KEYS[i], "abc");
            FontFace f = !strcmp(KEYS[i], "del") ? F_REG : F_BOLD;
            int size = small ? 16 : 28;
            D_text(f, size, label, x + 26, y + 32 - D_fontHeight(f, size) / 2, on || go ? C_DARK : C_INK, 50, AL_CENTER);
        }
        D_roundRing(24, 428, 600, 92, 14, 2, C_LINE);
        D_textBox(F_REG, 17, A.telexOff ? "Telex đang tắt: gõ không dấu vẫn tìm được. SELECT để bật lại."
                                          : "Telex: aa â · aw ă · ee ê · oo ô · ow ơ · uw ư · dd đ · s f r x j = sắc huyền hỏi ngã nặng · gõ 2 lần để giữ chữ (ff = f).", 40, 440, 570, 3, 25, C_MUTED);
        const VideoList *rec = Store_recentSearches();
        D_text(F_XBOLD, 17, "TÌM GẦN ĐÂY", 648, 124, A.searchFocus == 1 ? C_MUSTARD : C_DIM, 0, AL_LEFT);
        if (rec->count) D_text(F_MED, 15, A.searchFocus == 1 ? "A tìm lại · X xóa · Trái: bàn phím" : "Phải để chọn", SCREEN_R, 126, C_DIM, 0, AL_RIGHT);
        for (int i = 0; i < rec->count && i < 8; i++) {
            bool on = A.searchFocus == 1 && i == A.recentSel;
            int y = 152 + i * 58;
            if (on) { D_round(651, y + 3, SCREEN_W - 672, 52, 10, C_BLACK); }
            D_round(648, y, SCREEN_W - 672, 52, 10, on ? C_MUSTARD : C_BAR);
            D_icon("clock", 662, y + 14, 22, on ? C_DARK : C_DIM);
            D_text(F_REG, 20, rec->items[i].title, 696, y + 12, on ? C_DARK : C_INK, 290, AL_LEFT);
        }
        if (!rec->count) D_text(F_REG, 19, "Chưa có lượt tìm nào", 648, 160, C_DIM, 0, AL_LEFT);
    } else {
        if (!A.channelView) {
            int tw = D_text(F_MED, 18, A.resultTitle, 24, 106, C_MUTED, SCREEN_W - 380, AL_LEFT);
            char fl[160] = "";
            if (A.fDate) snprintf(fl + strlen(fl), sizeof(fl) - strlen(fl), "%s · ", T(FDATE[A.fDate]));
            if (A.fDur) snprintf(fl + strlen(fl), sizeof(fl) - strlen(fl), "%s · ", T(FDUR[A.fDur]));
            if (A.fSort) snprintf(fl + strlen(fl), sizeof(fl) - strlen(fl), "%s · ", T(FSORT[A.fSort]));
            if (A.fLive) snprintf(fl + strlen(fl), sizeof(fl) - strlen(fl), "%s · ", T("Trực tiếp"));
            if (A.fMusic) snprintf(fl, sizeof(fl), "%s · ", T("YouTube Music"));
            if (fl[0]) { fl[strlen(fl) - 4] = 0; int fw = D_textW(F_BOLD, 15, fl) + 20; D_round(24 + tw + 14, 104, fw, 26, 13, C_MUSTARD); D_text(F_BOLD, 15, fl, 24 + tw + 14 + fw / 2, 108, C_DARK, 0, AL_CENTER); }
        }
        if (A.searchJob && !A.found.count) { D_spinner(SCREEN_W / 2, 380, 30, C_MUSTARD); D_text(F_BOLD, 22, A.channelView && A.chanMode ? "Đang tải danh sách phát…" : "Đang tìm trên YouTube…", SCREEN_W / 2, 430, C_INK, 0, AL_CENTER); }
        else if (!A.found.count) D_text(F_BOLD, 22, A.searchErr[0] ? A.searchErr : T("Không có kết quả"), SCREEN_W / 2, 400, C_INK, 900, AL_CENTER);
        float target = A.resultSel > 3 ? (A.resultSel - 3) * 114 : 0;
        A.rscroll += (target - A.rscroll) * 0.35f;
        SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, 136, SCREEN_W, 578});
        for (int i = 0; i < A.found.count; i++) {
            int y = 140 + i * 114 - (int)A.rscroll;
            if (y < 30 || y > 716) continue;
            VideoItem *v = &A.found.items[i];
            bool on = i == A.resultSel;
            if (on) { D_shadow(24, y, SCREEN_W - 48, 106, 14, 8); D_round(24, y, SCREEN_W - 48, 106, 14, C_RAISED); D_roundRing(18, y - 6, SCREEN_W - 36, 118, 18, 4, C_MUSTARD); }
            if (v->id[0]) D_thumb(v->id, (SDL_Rect){30, y + 4, 176, 99}, on ? C_RAISED : C_BG); else D_round(30, y + 4, 176, 99, 8, C_SURFACE);
            if (v->pl_id[0]) {   /* a playlist: a dark band with the list mark over its cover */
                D_rect(30 + 176 - 52, y + 4, 52, 99, RGBA(8, 7, 12, 200)); D_icon("list-video", 30 + 176 - 41, y + 38, 30, C_INK);
                D_textBox(F_SEMI, 22, v->title, 226, y + 14, SCREEN_W - 264, 2, 28, C_INK);
                D_text(F_REG, 17, "Danh sách phát · A để mở", 226, y + 74, C_MUTED, SCREEN_W - 264, AL_LEFT);
                continue;
            }
            if (A.channelView && A.chanMode == 2) { char nb[8]; snprintf(nb, sizeof(nb), "%d", i + 1); D_round(34, y + 8, 30, 24, 4, RGBA(8, 7, 12, 220)); D_text(F_XBOLD, 15, nb, 49, y + 11, C_INK, 0, AL_CENTER); }
            if (v->live) { D_round(140, y + 76, 60, 22, 4, C_TOMATO); D_text(F_XBOLD, 13, "LIVE", 170, y + 79, C_DARK, 0, AL_CENTER); }
            else if (v->duration > 0) { char d[24]; fmt_time(v->duration, d, sizeof(d)); int bw = D_textW(F_PIXEL, 20, d) + 10; D_round(200 - bw, y + 76, bw, 22, 4, RGBA(8, 7, 12, 220)); D_text(F_PIXEL, 20, d, 200 - bw / 2, y + 75, C_INK, 0, AL_CENTER); }
            D_textBox(F_SEMI, 22, v->title, 226, y + 14, SCREEN_W - 264, 2, 28, C_INK);
            char views[64], meta[220]; fmt_views(v->views, v->live, views, sizeof(views));
            snprintf(meta, sizeof(meta), "%s%s%s", v->channel, *views ? " · " : "", views);
            D_text(F_REG, 17, meta, 226, y + 74, C_MUTED, SCREEN_W - 264, AL_LEFT);
        }
        int fy = 140 + A.found.count * 114 - (int)A.rscroll;
        if (A.found.count && fy < 716) {
            if (A.searchJob) { D_spinner(SCREEN_W / 2 - 120, fy + 24, 12, C_MUSTARD); D_text(F_MED, 18, "Đang tải thêm video…", SCREEN_W / 2 - 96, fy + 12, C_MUTED, 0, AL_LEFT); }
            else if (A.foundEnd) D_text(F_MED, 18, "Hết danh sách", SCREEN_W / 2, fy + 12, C_DIM, 0, AL_CENTER);
        }
        SDL_RenderSetClipRect(A.ren, NULL);
    }
    D_rect(0, 716, SCREEN_W, 52, C_BAR); D_rect(0, 716, SCREEN_W, 2, C_RAISED);
    int x = 24;
    char l2r2[16]; snprintf(l2r2, sizeof(l2r2), "%s %s", KN(K_L2), KN(K_R2));
    if (!A.results) { x += D_hint(x, 728, KN(K_A), "Gõ") + 20; x += D_hint(x, 728, KN(K_B), "Xóa chữ / về") + 20; x += D_hint(x, 728, KN(K_Y), "Dấu cách") + 20; x += D_hint(x, 728, KN(K_START), "Tìm") + 20; D_hint(x, 728, l2r2, "Đổi mục"); }
    else { x += D_hint(x, 728, "UD", "Chọn") + 20;
        if (A.channelView && A.chanMode) {
            x += D_hint(x, 728, KN(K_A), A.chanMode == 1 ? "Mở bộ này" : "Phát từ tập này") + 20; x += D_hint(x, 728, KN(K_X), "Lưu cả bộ") + 20;
            if (A.chanMode == 2) x += D_hint(x, 728, KN(K_Y), "Đảo thứ tự") + 20;
            D_hint(x, 728, KN(K_B), A.chanMode == 2 ? "Về kênh" : "Về");
        } else {
            x += D_hint(x, 728, KN(K_A), "Xem") + 20; x += D_hint(x, 728, KN(K_X), "Xem sau") + 20; if (!A.channelView) x += D_hint(x, 728, KN(K_SELECT), "Bộ lọc") + 20; x += D_hint(x, 728, KN(K_B), A.channelView ? "Về" : "Sửa từ khóa") + 20; D_hint(x, 728, l2r2, "Đổi mục");
        }
    }
    if (A.panel == PANEL_FILTER) draw_panel();
}

/* ---------- settings screen ---------- */
static void setting_text(int row, char *label, size_t ln, char *value, size_t vn, char *note, size_t nn) {
    value[0] = note[0] = 0;
    static const char *onoff[2] = {"Tắt", "Bật"};
    switch (row) {
        case SET_LANG: snprintf(label, ln, "%s", T("Ngôn ngữ / Language")); snprintf(value, vn, "%s", S.lang ? "English" : "Tiếng Việt"); snprintf(note, nn, "%s", T("Đổi ngôn ngữ giao diện")); break;
        case SET_QUALITY: snprintf(label, ln, "%s", T("Chất lượng mặc định")); snprintf(value, vn, "%s", T(QUALITY_LABEL[A.quality])); snprintf(note, nn, "%s", T(QUALITY_NOTE[A.quality])); break;
        case SET_AUTOPLAY: snprintf(label, ln, "%s", T("Tự phát video tiếp theo")); snprintf(value, vn, "%s", T(onoff[S.autoplay])); snprintf(note, nn, "%s", T("Hết video sẽ phát video kế trong danh sách")); break;
        case SET_PREFETCH: snprintf(label, ln, "%s", T("Lấy luồng trước")); snprintf(value, vn, "%s", T(onoff[S.prefetch])); snprintf(note, nn, "%s", T("Chuẩn bị sẵn video đang chọn để bấm là phát ngay")); break;
        case SET_SUBS: {
            static const char *m[3] = {"Tự động", "Luôn bật", "Tắt"};
            snprintf(label, ln, "%s", T("Phụ đề"));
            snprintf(value, vn, "%s", T(m[S.sub_mode]));
            snprintf(note, nn, "%s", T(S.sub_mode == 0 ? "Video nói tiếng khác: tự hiện phụ đề YouTube dịch sang ngôn ngữ của bạn. Cần mạng." :
                                       S.sub_mode == 1 ? "Luôn hiện phụ đề, kể cả khi video cùng ngôn ngữ với bạn" : "Không hiện phụ đề (đổi riêng từng video trong Tùy chọn video)"));
            break;
        }
        case SET_SUBLANG: {
            const char *code = S.sub_lang[0] ? S.sub_lang : S.lang ? "en" : "vi";
            const char *name = code;
            for (int k = 0; k < SUB_NLANGS; k++) if (!strcmp(SUB_LANGS[k].code, code)) name = T(SUB_LANGS[k].name);
            snprintf(label, ln, "%s", T("Ngôn ngữ phụ đề"));
            if (S.sub_lang[0]) snprintf(value, vn, "%s", name); else snprintf(value, vn, T("Theo app · %s"), name);
            int pk = Subs_packFor(code), pr = Subs_packProgress(pk);
            if (!pk) snprintf(note, nn, "%s", T("Có sẵn trong app · YouTube dịch phụ đề sang ngôn ngữ này"));
            else if (Subs_packReady(pk)) snprintf(note, nn, "%s", T("Gói chữ đã cài · YouTube dịch phụ đề sang ngôn ngữ này"));
            else if (pr >= 0 && pr <= 100) snprintf(note, nn, T("Đang tải gói chữ %s… %d%%"), T(Subs_packName(pk)), pr);
            else if (pr > 100) snprintf(note, nn, T("Tải gói chữ lỗi · bấm A để thử lại (%d MB)"), Subs_packMB(pk));
            else snprintf(note, nn, T("Cần gói chữ %s · bấm A để tải (%d MB, một lần)"), T(Subs_packName(pk)), Subs_packMB(pk));
            break;
        }
        case SET_SUBSIZE: {
            static const char *z[3] = {"Nhỏ", "Vừa", "Lớn"};
            snprintf(label, ln, "%s", T("Cỡ chữ phụ đề")); snprintf(value, vn, "%s", T(z[S.sub_size]));
            snprintf(note, nn, "%s", T("Chữ trắng trên nền tối, ở cuối khung video"));
            break;
        }
        case SET_TELEX: snprintf(label, ln, "%s", T("Gõ Telex khi tìm kiếm")); snprintf(value, vn, "%s", T(onoff[S.telex])); snprintf(note, nn, "%s", T("vieetj = việt · tắt để gõ không dấu")); break;
        case SET_AVSYNC: snprintf(label, ln, "%s", T("Bù trễ tiếng – hình")); snprintf(value, vn, "%+d ms", S.av_offset_ms);
            snprintf(note, nn, T("Hình chạy trước tiếng thì tăng, sau tiếng thì giảm · trễ ước tính %.0f ms"), Player_latencyMs()); break;
        case SET_AUDIO: { static const char *m[3] = {"Tự động", "Loa / tai nghe", "DAC USB"};
            snprintf(label, ln, "%s", T("Đầu ra âm thanh")); snprintf(value, vn, "%s", T(m[S.audio_out]));
            if (A.usbCard >= 0) snprintf(note, nn, T("Đang cắm: %s · đang phát ra %s"), AudioRoute_dacName(), Player_usbOutput() ? "DAC" : T("loa"));
            else snprintf(note, nn, "%s", T("Chưa thấy DAC USB · Tự động sẽ chuyển khi bạn cắm vào"));
            break; }
        case SET_BOTTOM: { int r = AudioRoute_bottomRole();
            snprintf(label, ln, "%s", T("Cổng sạc dùng cho DAC")); snprintf(value, vn, "%s", T(onoff[S.bottom_dac]));
            snprintf(note, nn, "%s · %s", r == 1 ? T("Cổng dưới đang ở chế độ DAC") : r == 2 ? T("Cổng dưới đang ở chế độ sạc") : T("Không đọc được trạng thái cổng"), T("không sạc được khi bật")); break; }
        case SET_HOME: snprintf(label, ln, "%s", T("Trang chủ gợi ý")); snprintf(value, vn, "%s", S.home_mode ? T("Thịnh hành") : T("Theo lịch sử")); snprintf(note, nn, "%s", T("Gợi ý từ từ khóa đã tìm và kênh đã xem")); break;
        case SET_ACCOUNT:
            snprintf(label, ln, "%s", T("Tài khoản Google"));
            if (Account_signedIn()) {
                snprintf(value, vn, "%s", Account_name()[0] ? Account_name() : T("Đã đăng nhập"));
                snprintf(note, nn, "%s", A.confirmRow == SET_ACCOUNT ? T("Bấm A lần nữa để đăng xuất") : T("Trang chủ “Dành cho bạn” và tab “Đăng ký” lấy từ tài khoản · A để đăng xuất"));
            } else {
                snprintf(value, vn, "%s", T("Chưa đăng nhập"));
                snprintf(note, nn, "%s", T("A để đăng nhập bằng mã trên điện thoại (google.com/device) · nên dùng tài khoản phụ"));
            }
            break;
        case SET_THEME: snprintf(label, ln, "%s", T("Màu giao diện")); snprintf(value, vn, "%s", T(D_themeName(S.theme))); snprintf(note, nn, "%s", T("6 bộ màu · đổi là thấy ngay · thứ tự tab trong mục Tùy biến")); break;
        case SET_SAVER: snprintf(label, ln, "%s", T("Tiết kiệm pin tự động")); snprintf(value, vn, "%s", T(onoff[S.saver]));
            snprintf(note, nn, "%s", T("Pin dưới 20% và không sạc: tối đa 480p 30 hình, tắt lấy luồng trước, giảm sáng nhẹ · mát máy hơn")); break;
        case SET_SPONSOR: { static const char *m[3] = {"Tắt", "Tự bỏ qua", "Chỉ báo"};
            snprintf(label, ln, "%s", T("Bỏ qua quảng cáo trong video")); snprintf(value, vn, "%s", T(m[S.sponsor]));
            snprintf(note, nn, "%s", T("SponsorBlock: đoạn tài trợ, tự quảng cáo, nhắc đăng ký do cộng đồng đánh dấu · đoạn đã đánh dấu hiện màu vàng trên thanh tua")); break; }
        case SET_BOOST: { static const char *m[7] = {"100%", "150%", "200%", "250%", "300%", "350%", "400%"};
            snprintf(label, ln, "%s", T("Tăng âm lượng")); snprintf(value, vn, "%s", m[S.boost]);
            snprintf(note, nn, "%s", T("Cho video thu tiếng nhỏ, tối đa 400% · có bộ giới hạn chống vỡ tiếng · trên 250% nên dùng cho video thật sự nhỏ tiếng · đổi nhanh trong Tùy chọn video (SELECT)")); break; }
        case SET_BALANCE:
            snprintf(label, ln, "%s", T("Cân bằng loa trái / phải"));
            if (!S.balance) snprintf(value, vn, "%s", T("Giữa"));
            else snprintf(value, vn, T(S.balance < 0 ? "Trái %d%%" : "Phải %d%%"), S.balance < 0 ? -S.balance : S.balance);
            snprintf(note, nn, "%s", T("Trái / Phải để nghiêng tiếng về bên đó (bên kia nhỏ lại) · dùng khi một loa nghe to hơn loa kia · Y về giữa")); break;
        case SET_VOICE: snprintf(label, ln, "%s", T("Giọng nói rõ")); snprintf(value, vn, "%s", T(onoff[S.voice]));
            snprintf(note, nn, "%s", T("Làm nổi giọng người, giảm tiếng ù trầm · hợp podcast, tin tức, loa nhỏ của máy")); break;
        case SET_NEWBADGE: snprintf(label, ln, "%s", T("Báo video mới của kênh")); snprintf(value, vn, "%s", T(onoff[S.newbadge]));
            snprintf(note, nn, "%s", T("Chấm đỏ ở tab Kênh và trên kênh có video mới từ lần xem trước · kiểm tra mỗi 2 giờ khi có Wi-Fi")); break;
        case SET_AUTODL: snprintf(label, ln, "%s", T("Tự tải video mới khi sạc")); snprintf(value, vn, "%s", T(onoff[S.autodl]));
            snprintf(note, nn, "%s", T("Đang cắm sạc + có Wi-Fi: tự tải 1 video mới nhất của mỗi kênh theo dõi (tối đa 5 video/ngày, 480p) để xem không cần mạng")); break;
        case SET_EQ: { static const char *m[6] = {"Tắt", "Trầm mạnh (Bass)", "Giọng hát", "Loa nhỏ của máy", "Tai nghe · sống động", "Rock / EDM"};
            snprintf(label, ln, "%s", T("Bộ chỉnh âm (EQ)")); snprintf(value, vn, "%s", T(m[S.eq]));
            snprintf(note, nn, "%s", T("Kiểu âm có sẵn cho loa, tai nghe, DAC · có chống vỡ tiếng · nhẹ máy")); break; }
        case SET_ACCHIST: snprintf(label, ln, "%s", T("Gửi lịch sử xem về tài khoản")); snprintf(value, vn, "%s", T(onoff[S.acc_history]));
            snprintf(note, nn, "%s", T("Máy gửi như app YouTube trên TV · hiện YouTube ghi chưa ổn định, có thể không thấy trên điện thoại")); break;
        case SET_LOUNGE: { char who[64]; int nr = Lounge_remotes(who, sizeof(who));
            snprintf(label, ln, "%s", T("Điều khiển bằng điện thoại"));
            snprintf(value, vn, "%s", !S.lounge ? T("Tắt") : nr ? T("Đã kết nối") : T("Đang chờ"));
            snprintf(note, nn, "%s", T("Ghép với app YouTube trên điện thoại như một chiếc TV: chọn video trên điện thoại là máy phát, điện thoại làm điều khiển · A lấy mã ghép nối")); break; }
        case SET_CUSTOM: snprintf(label, ln, "%s", T("Tùy biến giao diện")); snprintf(value, vn, "%s", "A");
            snprintf(note, nn, "%s", T("Màu, sắp xếp / ẩn / thêm tab trang chủ, ẩn biểu tượng thanh trạng thái")); break;
        case SET_IMPORT: snprintf(label, ln, "%s", T("Nhập kênh từ Google Takeout")); snprintf(value, vn, "%s", "A");
            snprintf(note, nn, T("Chép file subscriptions.csv (Takeout › YouTube › đăng ký) vào %s rồi bấm A"), export_dir()); break;
        case SET_EXPORT: snprintf(label, ln, "%s", T("Xuất video & nhạc đã tải")); snprintf(value, vn, "%s", "A");
            snprintf(note, nn, T("Chép mọi video / nhạc đã tải thành file có tên dễ đọc vào %s · xem được bằng máy tính, app khác"), export_dir()); break;
        case SET_KEYS: snprintf(label, ln, "%s", T("Đổi phím")); snprintf(value, vn, "%s", "A"); snprintf(note, nn, "%s", T("Gán lại A, B, X, Y, L1, R1, L2, R2, START, SELECT")); break;
        case SET_ICON: snprintf(label, ln, "%s", T("Icon trong menu Tools")); snprintf(value, vn, "%s", A.iconState == 1 ? T("Đã cài") : A.iconState == 0 ? T("Chưa cài") : T("Không hỗ trợ")); snprintf(note, nn, "%s", A.iconStatus[0] ? A.iconStatus : T("NX Redux (mọi phiên bản): thêm icon NXT Retro Tube vào menu Tools · tự sửa lại sau khi cập nhật hệ điều hành")); break;
        case SET_CACHE: snprintf(label, ln, "%s", T("Xóa bộ nhớ đệm")); snprintf(value, vn, "%s", "A"); snprintf(note, nn, "%s", T("Ảnh thu nhỏ và danh sách đã lưu")); break;
        case SET_HISTORY: snprintf(label, ln, "%s", T("Xóa lịch sử xem")); snprintf(value, vn, "%s", "A"); snprintf(note, nn, "%s", T("Bấm A hai lần để xác nhận")); break;
        case SET_SEARCHES: snprintf(label, ln, "%s", T("Xóa lịch sử tìm kiếm")); snprintf(value, vn, "%s", "A"); snprintf(note, nn, "%s", T("Bấm A hai lần để xác nhận")); break;
        case SET_HWDEC: snprintf(label, ln, "%s", T("Giải mã phần cứng (thử nghiệm)")); snprintf(value, vn, "%s", T(onoff[S.hwdec]));
            snprintf(note, nn, "%s", T("Dùng bộ giải mã video riêng của chip (A133) cho H.264: 1080p60 nhẹ máy hơn · lỗi thì tự quay về cách cũ")); break;
        case SET_FPS60: snprintf(label, ln, "%s", T("60 hình/giây thật (thử nghiệm)")); snprintf(value, vn, "%s", T(onoff[S.fps60]));
            snprintf(note, nn, "%s", T("Video 60 hình hiện đủ 60 hình: mượt hơn nhưng máy nóng và tốn pin hơn. Máy theo không kịp thì tự lùi về ~30 hình. Tắt: mát máy (mặc định).")); break;
        case SET_SLEEP_ACT: snprintf(label, ln, "%s", T("Khi hết giờ hẹn")); snprintf(value, vn, "%s", S.sleep_pause ? T("Dừng phát") : T("Thoát app"));
            snprintf(note, nn, "%s", T("Hẹn giờ tắt đặt trong Bảng nhanh hoặc Tùy chọn video (SELECT). 30 giây cuối tiếng nhỏ dần.")); break;
        case SET_YTDLP_AUTO: snprintf(label, ln, "%s", T("Tự cập nhật yt-dlp")); snprintf(value, vn, "%s", T(onoff[S.ytdlp_auto]));
            snprintf(note, nn, "%s", T("Mỗi ngày một lần lấy bản yt-dlp mới nhất, chạy thử rồi mới dùng · lỗi thì tự quay về bản trước")); break;
        case SET_YTDLP: {
            int st = Ytdlp_state();
            snprintf(label, ln, "%s", "yt-dlp");
            if (st == YTDLP_DOWNLOADING) snprintf(value, vn, "%d%%", Ytdlp_progress());
            else if (st == YTDLP_CHECKING || st == YTDLP_TESTING) snprintf(value, vn, "%s", "…");
            else snprintf(value, vn, "%s", Ytdlp_version());
            snprintf(note, nn, "%s", st == YTDLP_IDLE ? T("Phần đọc video YouTube · bấm A để kiểm tra bản mới ngay") : Ytdlp_message());
            break;
        }
        case SET_HISTEST: {
            char m[220]; int st = Account_historyQuickState(m, sizeof(m));
            snprintf(label, ln, "%s", T("Thử gửi lịch sử xem (nhanh)"));
            snprintf(value, vn, "%s", st == 1 ? "…" : st == 2 ? T("Xong") : T("Thử"));
            snprintf(note, nn, "%s", st ? m : T("Thử cùng lúc 4 cách gửi lịch sử xem lên tài khoản Google với 4 video chưa xem, khoảng 3–4 phút · cách nào được thì dùng luôn"));
            break;
        }
        case SET_YTDLP_BACK: {
            const char *pv = Ytdlp_prevVersion();
            snprintf(label, ln, "%s", T("Quay về yt-dlp trước"));
            snprintf(value, vn, "%s", pv ? pv : "—");
            snprintf(note, nn, "%s", pv ? T("Bấm A hai lần nếu bản đang dùng làm nhiều video không mở được") : T("Chưa có bản trước (có sau lần tự cập nhật đầu tiên)"));
            break;
        }
        case SET_OTA_AUTO: snprintf(label, ln, "%s", T("Tự kiểm tra cập nhật")); snprintf(value, vn, "%s", T(onoff[S.ota_auto])); snprintf(note, nn, "%s", T("Mỗi ngày một lần khi có Wi-Fi · chỉ báo, không tự cài")); break;
        case SET_UPDATE: {
            int st = Ota_state();
            snprintf(label, ln, "%s", T("Cập nhật (OTA)"));
            if (st == OTA_AVAILABLE) snprintf(value, vn, T("Có %s"), Ota_latest());
            else if (st == OTA_DOWNLOADING) snprintf(value, vn, "%d%%", Ota_progress());
            else if (st == OTA_READY) snprintf(value, vn, "%s", T("Khởi động lại"));
            else if (st == OTA_CHECKING) snprintf(value, vn, "%s", "…");
            else snprintf(value, vn, "%s", T("Kiểm tra"));
            const char *m = st == OTA_IDLE ? T("Bấm A để kiểm tra bản mới trên GitHub của tác giả") : Ota_message();
            const char *nt = st == OTA_AVAILABLE ? Ota_notes() : "";
            snprintf(note, nn, "%s%s%s%s", m, st == OTA_AVAILABLE ? T(" · A để cập nhật") : st == OTA_READY ? T(" · bấm A") : "", *nt ? " · " : "", nt);
            break;
        }
        case SET_VERSION: snprintf(label, ln, "%s", T("Phiên bản")); snprintf(value, vn, "%s", APP_VERSION); 
#ifdef NXT_TUBE_PW
            snprintf(note, nn, "NXT Retro Tube %s · %s · %s · %s · yt-dlp · Deno · FFmpeg 6.1.6 · %s", APP_VERSION, ROM_LABEL, Ota_device(), APP_AUTHOR, __DATE__); break;
#else
            snprintf(note, nn, "NXT Retro Tube %s · %s · %s · %s · yt-dlp · Deno · FFmpeg 6.1.6 · %s", APP_VERSION, ROM_LABEL, Ota_device(), APP_AUTHOR, __DATE__); break;
#endif
        case SET_KIDS: snprintf(label, ln, "%s", T("Chế độ trẻ em")); snprintf(value, vn, "%s", K.enabled ? T("Bật") : T("Tắt"));
            snprintf(note, nn, "%s", T("Phụ huynh: mã PIN, giới hạn thời gian, khung giờ, nhắc nghỉ mắt, kênh được duyệt, từ khóa cấm, báo cáo xem")); break;
        case SET_ABOUT: snprintf(label, ln, "%s", T("Tác giả · Ủng hộ")); snprintf(value, vn, "%s", "A");
            snprintf(note, nn, "%s · MoMo %s · %s · PayPal %s", APP_AUTHOR, DONATE_MOMO, DONATE_BANK, DONATE_PAYPAL); break;
    }
}
static void draw_custom(void) {
    int order[CH_N]; chip_full_order(order);
    int rowh = 54, top = 96, vis = 11;
    float target = A.custSel > vis - 3 ? (A.custSel - (vis - 3)) * rowh : 0;
    A.custScroll += (target - A.custScroll) * 0.35f; if (fabsf(target - A.custScroll) < 1) A.custScroll = target;
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, top - 6, SCREEN_W, 716 - top});
    int w = SCREEN_W - 48 - 360;
    for (int r = 0; r < CUST_ROWS; r++) {
        int y = top + r * rowh - (int)A.custScroll;
        if (y < top - rowh || y > 716) continue;
        bool on = r == A.custSel;
        char label[120], value[80]; const char *section = NULL; bool hidden = false;
        if (r == 0) { section = "Giao diện"; snprintf(label, sizeof(label), "%s", T("Màu giao diện")); snprintf(value, sizeof(value), "‹ %s ›", T(D_themeName(S.theme))); }
        else if (r < 1 + CH_N) {
            int id = order[r - 1];
            if (r == 1) section = "Tab trang chủ";
            if (id >= CH_CUSTOM0) {
                const char *kw = S.custom_chip[id - CH_CUSTOM0];
                snprintf(label, sizeof(label), "%s", kw[0] ? kw : T("+ Tab từ khóa của bạn"));
                snprintf(value, sizeof(value), "%s", kw[0] ? T("Hiện") : T("Trống"));
                hidden = !kw[0];
            } else {
                snprintf(label, sizeof(label), "%s", T(CHIPDEF_LABEL[id]));
                hidden = S.chip_hidden & (1u << id);
                snprintf(value, sizeof(value), "%s", hidden ? T("Ẩn") : T("Hiện"));
            }
        } else {
            int b = r - 1 - CH_N;
            if (b == 0) section = "Thanh trạng thái";
            snprintf(label, sizeof(label), "%s", T(STATUS_ITEM[b]));
            hidden = S.status_hide & (1u << b);
            snprintf(value, sizeof(value), "%s", hidden ? T("Ẩn") : T("Hiện"));
        }
        if (on) D_round(27, y + 3, w, 46, 10, C_BLACK);
        D_round(24, y, w, 46, 10, on ? C_INK : C_SURFACE);
        (void)section;
        D_text(F_SEMI, 19, label, 42, y + 11, on ? C_DARK : hidden ? C_DIM : C_INK, w - 220, AL_LEFT);
        int vw = D_textW(F_BOLD, 17, value) + 22; if (vw > 260) vw = 260;
        D_round(24 + w - 14 - vw, y + 8, vw, 30, 8, on ? C_MUSTARD : hidden ? C_BG : C_RAISED);
        D_text(F_BOLD, 17, value, 24 + w - 14 - vw / 2, y + 12, on ? C_DARK : hidden ? C_DIM : C_INK, vw - 10, AL_CENTER);
    }
    SDL_RenderSetClipRect(A.ren, NULL);
    /* live preview: header + chips as they will look */
    int px = SCREEN_W - 360, pw = 336;
    D_shadow(px, 96, pw, 300, 14, 6); D_round(px, 96, pw, 300, 14, C_BG); D_roundRing(px, 96, pw, 300, 14, 2, C_LINE);
    D_text(F_BOLD, 15, "Xem trước", px + 16, 106, C_DIM, 0, AL_LEFT);
    D_text(F_XBOLD, 24, "NXT TUBE", px + 16, 132, C_TOMATO, pw - 32, AL_LEFT);
    D_rect(px + 16, 172, pw - 32, 2, C_TOMATO); D_rect(px + 16, 174, pw - 32, 2, C_MUSTARD);
    int cx = px + 16, cy = 188, n = 0;
    for (int i = 0; i < CH_N && cy < 300; i++) {
        int id = order[i];
        if (S.chip_hidden & (1u << id)) continue;
        if (id >= CH_CUSTOM0 && !S.custom_chip[id - CH_CUSTOM0][0]) continue;
        const char *l = id >= CH_CUSTOM0 ? S.custom_chip[id - CH_CUSTOM0] : T(CHIPDEF_LABEL[id]);
        int tw = D_textW(F_SEMI, 15, l) + 20; if (tw > pw - 32) tw = pw - 32;
        if (cx + tw > px + pw - 16) { cx = px + 16; cy += 36; }
        if (cy + 28 > 320) break;
        D_round(cx, cy, tw, 28, 14, n == 0 ? C_INK : C_SURFACE);
        D_text(F_SEMI, 15, l, cx + tw / 2, cy + 5, n == 0 ? C_DARK : C_INK, tw - 8, AL_CENTER);
        cx += tw + 8; n++;
    }
    D_round(px + 16, 330, 90, 50, 8, C_SURFACE); D_rect(px + 16, 374, 50, 4, C_TOMATO);
    D_round(px + 116, 330, 90, 50, 8, C_SURFACE); D_roundRing(px + 114, 328, 94, 54, 9, 3, C_MUSTARD);
    D_round(px + 216, 330, 90, 50, 8, C_SURFACE);
    const char *tip = A.custSel == 0 ? "Trái / Phải đổi màu · xem ngay" :
                      A.custSel < 1 + CH_N ? "A hiện/ẩn (tab từ khóa: A sửa, X xóa) · L1/R1 hoặc Trái/Phải di chuyển · Y thứ tự mặc định" : "A hiện / ẩn biểu tượng này";
    D_textBox(F_REG, 16, tip, px, 410, pw, 4, 22, C_MUTED);
    D_rect(0, 716, SCREEN_W, 52, C_BAR);
    int x = 24;
    x += D_hint(x, 728, KN(K_A), "Đổi") + 20;
    if (A.custSel >= 1 && A.custSel < 1 + CH_N) { x += D_hint(x, 728, KN(K_L1), "Lên") + 12; x += D_hint(x, 728, KN(K_R1), "Xuống") + 20; }
    D_hint(x, 728, KN(K_B), "Xong");
}
static void group_summary(int g, char *out, size_t n) {
    static const char *onoff[2] = {"tắt", "bật"};
    SysStatus ss; Sys_status(&ss);
    switch (g) {
        case G_ACCOUNT: snprintf(out, n, T("%s · %d kênh theo dõi"), Account_signedIn() ? (Account_name()[0] ? Account_name() : T("Đã đăng nhập")) : T("Chưa đăng nhập"), Store_channels()->count); break;
        case G_PLAY: { static const char *sp[3] = {"tắt", "tự bỏ qua", "chỉ báo"};
            snprintf(out, n, T("%s · Tự phát tiếp: %s · Bỏ QC: %s"), T(QUALITY_LABEL[A.quality]), T(onoff[S.autoplay]), T(sp[S.sponsor])); break; }
        case G_AUDIO: { static const char *m[3] = {"Tự động", "Loa / tai nghe", "DAC USB"};
            snprintf(out, n, T("%s · %d%% · Giọng rõ: %s"), T(m[S.audio_out]), 100 + 50 * S.boost, T(onoff[S.voice])); break; }
        case G_SUBS: { static const char *m[3] = {"Tự động", "Luôn bật", "Tắt"}, *z[3] = {"Nhỏ", "Vừa", "Lớn"};
            const char *code = S.sub_lang[0] ? S.sub_lang : S.lang ? "en" : "vi", *name = code;
            for (int k = 0; k < SUB_NLANGS; k++) if (!strcmp(SUB_LANGS[k].code, code)) name = T(SUB_LANGS[k].name);
            snprintf(out, n, "%s · %s · %s", T(m[S.sub_mode]), name, T(z[S.sub_size])); break; }
        case G_UI: snprintf(out, n, "%s · %s", S.lang ? "English" : "Tiếng Việt", T(D_themeName(S.theme))); break;
        case G_STORAGE: snprintf(out, n, T("%d mục đã tải · thư mục %s"), Store_downloads()->count, Export_dir()); break;
        case G_SYSTEM: snprintf(out, n, T("Tiết kiệm pin: %s%s"), T(onoff[S.saver]), ss.battery >= 0 ? "" : ""); if (ss.battery >= 0) snprintf(out + strlen(out), n - strlen(out), T(" · pin %d%%"), ss.battery); break;
        case G_KIDS: snprintf(out, n, "%s", K.enabled ? T("Đang bật") : T("Tắt")); break;
        case G_ABOUT: {
            int st = Ota_state();
            if (st == OTA_AVAILABLE) snprintf(out, n, T("Có bản %s · bấm để cập nhật"), Ota_latest());
            else if (st == OTA_READY) snprintf(out, n, "%s", T("Đã tải bản mới · khởi động lại"));
            else snprintf(out, n, "NXT Retro Tube %s · %s", APP_VERSION, APP_AUTHOR);
            break; }
        case G_HELP: snprintf(out, n, "%s", T("Phím ở từng màn hình · thao tác bấm 2 lần, 3 lần")); break;
    }
}
/* ---------- 2.7 "Hướng dẫn phím": what every key does on each screen ---------- */
typedef struct { const char *keys, *text; } HelpRow;
static const HelpRow HELP_0[] = {
    {"D-pad", "Chọn video"},
    {"A", "Xem video đang chọn"},
    {"X", "Thêm / bỏ Xem sau"},
    {"Y", "Tìm kiếm"},
    {"L1 R1", "Đổi tab (Dành cho bạn, Đăng ký, Xem tiếp…)"},
    {"L2 R2", "Đổi mục chính: Trang chủ · Tìm kiếm · Kênh · Thư viện · Cài đặt"},
    {"START", "Làm mới tab đang xem"},
    {"SELECT", "Mở lại video đang phát"},
    {"B", "Thoát app · đang phát thì hỏi Nghe nền hay Thoát"},
    {"Lên", "Ở tab Đăng ký: lên hàng kênh › Trái/Phải chọn kênh, A mở kênh"},
    {NULL, NULL}};
static const HelpRow HELP_1[] = {
    {"A", "Phát / dừng"},
    {"Trái Phải", "Tua 10 giây (bấm nhanh nhiều lần sẽ cộng dồn)"},
    {"L2 R2", "Tua 60 giây"},
    {"L1 R1", "Video trước / sau"},
    {"Y", "Toàn màn hình"},
    {"X", "Chất lượng"},
    {"START", "Tốc độ phát"},
    {"SELECT", "Tùy chọn video (tải về, phụ đề, lặp, chương, khóa phím…)"},
    {"Lên", "Sang cụm nút bên phải: Theo dõi · Xem sau · Tải về · Chất lượng · Tốc độ › D-pad chọn, A bấm, B về trình phát"},
    {"Xuống", "Sang hàng Tiếp theo › Trái/Phải chọn, L2/R2 nhảy 4 video, A phát, Lên về trình phát"},
    {"B", "Về danh sách đã mở video (bộ, kênh, tìm kiếm, thư viện)"},
    {NULL, NULL}};
static const HelpRow HELP_2[] = {
    {"A", "Phát / dừng"},
    {"Trái Phải", "Tua 10 giây"},
    {"L2 R2", "Tua 60 giây"},
    {"L1 R1", "Video trước / sau"},
    {"X", "Chất lượng"},
    {"START", "Tốc độ"},
    {"SELECT", "Tùy chọn video"},
    {"Lên", "Hiện thanh thông tin"},
    {"Xuống", "Zoom: R1 phóng to · L1 thu nhỏ · D-pad chọn chỗ xem · X đặt lại · B xong"},
    {"SELECT", "Tùy chọn › Khung hình: Mặc định (đủ hình) / Lấp đầy màn hình (kín màn, cắt bớt mép)"},
    {"B / Y", "Thu nhỏ lại"},
    {NULL, NULL}};
static const HelpRow HELP_3[] = {
    {"A", "Gõ chữ đang chọn"},
    {"B", "Xóa một chữ (hết chữ thì quay về)"},
    {"Y", "Dấu cách"},
    {"X", "Xóa hết"},
    {"SELECT", "Bật / tắt gõ Telex"},
    {"START", "Tìm"},
    {"Phải", "Sang \"Tìm gần đây\": A tìm lại, X xóa, Trái về bàn phím"},
    {"Kết quả", "Lên/Xuống chọn · A xem · X Xem sau · SELECT bộ lọc (thời gian, thời lượng, YouTube Music) · B sửa từ khóa"},
    {NULL, NULL}};
static const HelpRow HELP_4[] = {
    {"L1 R1", "Đổi giữa Video và Danh sách phát của kênh"},
    {"A", "Xem video / mở một bộ"},
    {"Trong bộ", "A phát từ tập đang chọn (hết tập tự sang tập sau) · X lưu cả bộ vào Thư viện · Y đảo thứ tự tập · B về kênh"},
    {"X", "Ở mục Video: thêm / bỏ Xem sau"},
    {"B", "Quay lại"},
    {NULL, NULL}};
static const HelpRow HELP_5[] = {
    {"L1 R1", "Đổi tab: Lịch sử · Xem sau · Kênh theo dõi · Đã tải · các danh sách phát · Đã thích"},
    {"A", "Xem video / mở kênh"},
    {"X", "Bỏ video khỏi Xem sau hoặc khỏi danh sách đang mở"},
    {"START ×2", "Xóa cả danh sách phát tự tạo (bấm START hai lần)"},
    {"Y", "Tìm kiếm"},
    {"SELECT", "Mở lại video đang phát"},
    {"B", "Về trang chủ"},
    {NULL, NULL}};
static const HelpRow HELP_6[] = {
    {"A", "Mở mục / đổi giá trị"},
    {"B", "Quay lại"},
    {"L1 R1", "Sang nhóm cài đặt bên cạnh"},
    {"Lên Xuống", "Chọn dòng"},
    {NULL, NULL}};
static const HelpRow HELP_7[] = {
    {"Bảng nhanh", "Nút Home bên hông (Brick / Brick Pro) · MENU (Smart Pro S) · R3 (R36S): Tiếp tục · Tắt màn hình vẫn nghe · Nghe nền · Thoát"},
    {"Khóa phím", "SELECT › Khóa phím. Mở khóa: bấm SELECT 3 lần"},
    {"Tắt màn hình", "SELECT › Tắt màn hình, nghe tiếp. Bấm phím bất kỳ để bật lại"},
    {"Cập nhật", "Cài đặt › Cập nhật & giới thiệu › Cập nhật: A kiểm tra, A hai lần để tải và cài, A mở lại app"},
    {"Điện thoại", "Cài đặt › Tài khoản & kênh › Điều khiển bằng điện thoại: A lấy mã mới · X tắt · B đóng"},
    {"Đổi phím", "Cài đặt › Pin, phím & hệ thống › Đổi phím"},
    {NULL, NULL}};
static const char *HELP_NAME[HELP_N] = {"Trang chủ", "Xem video", "Toàn màn hình", "Tìm kiếm", "Kênh & danh sách phát", "Thư viện", "Cài đặt", "Thao tác đặc biệt"};
static const HelpRow *HELP_ROWS[HELP_N] = {HELP_0, HELP_1, HELP_2, HELP_3, HELP_4, HELP_5, HELP_6, HELP_7};
/* the key column: single key names follow the user's key map ("A", "L1"…), other words are translated */
static void help_keys(const char *keys, char *out, size_t n) {
    static const struct { const char *name; Key k; } map[] = {{"A", K_A}, {"B", K_B}, {"X", K_X}, {"Y", K_Y}, {"L1", K_L1}, {"R1", K_R1}, {"L2", K_L2}, {"R2", K_R2}, {"START", K_START}, {"SELECT", K_SELECT}};
    bool mapped = false; out[0] = 0;
    char copy[96]; snprintf(copy, sizeof(copy), "%s", keys);
    for (char *t = strtok(copy, " "); t; t = strtok(NULL, " ")) {
        const char *w = t;
        for (int i = 0; i < 10; i++) if (!strcmp(t, map[i].name)) { w = KN(map[i].k); mapped = true; }
        size_t l = strlen(out); snprintf(out + l, n - l, "%s%s", l ? " " : "", w);
    }
    if (!mapped) snprintf(out, n, "%s", T(keys));
}
static void draw_groups(void) {
    int rowh = 60, top = 92;
    int gx = SCREEN_W - 712 > 300 ? 688 : 688;
    for (int g = 0; g < G_N; g++) {
        int y = top + g * rowh;
        bool on = g == A.groupSel;
        if (on) D_round(27, y + 3, gx - 48, 54, 10, C_BLACK);
        D_round(24, y, gx - 48, 54, 10, on ? C_INK : C_SURFACE);
        D_icon(GROUP_ICON[g], 40, y + 13, 28, on ? C_DARK : C_MUSTARD);
        D_text(F_SEMI, 20, GROUP_LABEL[g], 82, y + 4, on ? C_DARK : C_INK, gx - 160, AL_LEFT);
        char sum[300]; group_summary(g, sum, sizeof(sum));
        D_text(F_REG, 15, sum, 82, y + 30, on ? C_LINE : C_MUTED, gx - 160, AL_LEFT);
        if (g == G_ABOUT && (Ota_state() == OTA_AVAILABLE || Ota_state() == OTA_READY)) D_circle(gx - 50, y + 27, 7, C_MUSTARD);
        D_tri(gx - 38, y + 20, gx - 38, y + 34, gx - 31, y + 27, on ? C_DARK : C_DIM);
    }
    /* right card: what is inside the chosen group */
    int cw = SCREEN_W - gx - 24;
    D_shadow(gx, 96, cw, 400, 14, 6); D_round(gx, 96, cw, 400, 14, C_SURFACE); D_roundRing(gx, 96, cw, 400, 14, 2, C_BLACK);
    D_icon(GROUP_ICON[A.groupSel], gx + 20, 116, 30, C_MUSTARD);
    D_text(F_BOLD, 22, GROUP_LABEL[A.groupSel], gx + 62, 118, C_INK, cw - 80, AL_LEFT);
    if (A.groupSel == G_HELP) D_textBox(F_REG, 17, "Các phím dùng ở Trang chủ, khi xem video, toàn màn hình, tìm kiếm, kênh và danh sách phát, thư viện, cài đặt · và những thao tác đặc biệt như bấm START hai lần để xóa danh sách, SELECT ba lần để mở khóa phím", gx + 20, 168, cw - 40, 8, 24, C_MUTED);
    else if (A.groupSel == G_KIDS) D_textBox(F_REG, 17, "Phụ huynh: mã PIN, giới hạn thời gian, khung giờ, nhắc nghỉ mắt, kênh được duyệt, từ khóa cấm, báo cáo xem", gx + 20, 168, cw - 40, 6, 24, C_MUTED);
    else {
        int ids[8], n = group_rows(A.groupSel, ids);
        for (int r = 0; r < n; r++) {
            char label[160], value[96], note[300];
            setting_text(ids[r], label, sizeof(label), value, sizeof(value), note, sizeof(note));
            int y = 168 + r * 38;
            D_text(F_REG, 17, label, gx + 20, y, C_MUTED, cw - 40 - 120, AL_LEFT);
            D_text(F_BOLD, 16, value, gx + cw - 20, y + 1, C_INK, 120, AL_RIGHT);
        }
    }
    D_textBox(F_REG, 16, "A mở mục · trong mục: L1/R1 sang mục khác, B quay lại", gx, 512, cw, 2, 22, C_DIM);
    draw_nav(4, -1);
}
static void draw_help(void) {
    draw_chips(HELP_NAME, HELP_N, A.helpSec, false, 92);
    A.helpScroll += (A.helpWant - A.helpScroll) * 0.35f; if (fabsf(A.helpWant - A.helpScroll) < 1) A.helpScroll = A.helpWant;
    const int top = 150, bottom = 712, kw = 168, tx = 24 + kw + 20, tw = SCREEN_W - tx - 32;
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, top, SCREEN_W, bottom - top});
    int y = top + 6 - (int)A.helpScroll;
    for (const HelpRow *r = HELP_ROWS[A.helpSec]; r->keys; r++) {
        char kl[96]; help_keys(r->keys, kl, sizeof(kl));
        D_round(24, y, kw, 30, 8, C_INK); D_text(F_XBOLD, 16, kl, 24 + kw / 2, y + 15 - D_fontHeight(F_XBOLD, 16) / 2, C_DARK, kw - 12, AL_CENTER);
        int lines = D_textBox(F_MED, 20, r->text, tx, y + 1, tw, 4, 27, C_INK);
        y += (lines < 1 ? 1 : lines) * 27 + 14;
    }
    SDL_RenderSetClipRect(A.ren, NULL);
    int total = y + (int)A.helpScroll - top; A.helpMax = total > bottom - top ? total - (bottom - top) : 0;
    if (A.helpWant > A.helpMax) A.helpWant = (float)A.helpMax;
    D_rect(0, 716, SCREEN_W, 52, C_BAR); D_rect(0, 716, SCREEN_W, 2, C_RAISED);
    char l1r1[16]; snprintf(l1r1, sizeof(l1r1), "%s %s", KN(K_L1), KN(K_R1));
    int x = 24; x += D_hint(x, 728, l1r1, "Đổi phần") + 20; if (A.helpMax) x += D_hint(x, 728, "UD", "Cuộn") + 20; D_hint(x, 728, KN(K_B), "Về Cài đặt");
}
static void draw_settings(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BG);
    const char *ttl = A.helpPage ? "Hướng dẫn phím" : A.custPage ? "Tùy biến giao diện" : A.keyPage ? "Đổi phím" : "Cài đặt";
    D_text(F_XBOLD, 34, ttl, 24, 16, C_INK, 0, AL_LEFT);
    const char *k[2] = {KN(K_B), KN(K_A)}, *t[2] = {"Về", A.keyPage ? "Gán phím" : "Chọn"};
    status_min = 24 + D_textW(F_XBOLD, 34, T(ttl)) + 30;
    header_hints(SCREEN_R, k, t, A.helpPage ? 1 : 2);
    draw_stripes(76);
    if (A.helpPage) { draw_help(); return; }
    if (A.custPage) { draw_custom(); return; }
    if (A.keyPage) {
        for (int i = 0; i < KM_COUNT; i++) {
            int y = 96 + i * 58; bool on = i == A.keySelRow;
            if (on) { D_round(27, y + 3, SCREEN_W - 54, 50, 10, C_BLACK); }
            D_round(24, y, SCREEN_W - 54, 50, 10, on ? C_INK : C_SURFACE);
            SDL_Color fg = on ? C_DARK : C_INK, sub = on ? C_LINE : C_MUTED;
            D_text(F_BOLD, 22, KM_LABEL[i], 44, y + 12, fg, 0, AL_LEFT);
            D_text(F_REG, 18, KM_ROLE[i], 190, y + 14, sub, 560, AL_LEFT);
            const char *val = A.capture == i ? T("Nhấn nút mới…") : phys_name(S.keymap[i]);
            D_round(SCREEN_W - 224, y + 9, 170, 32, 8, on ? C_MUSTARD : C_RAISED);
            D_text(A.capture == i ? F_BOLD : F_PIXEL, A.capture == i ? 16 : 24, val, SCREEN_W - 139, y + (A.capture == i ? 15 : 10), on ? C_DARK : C_INK, 160, AL_CENTER);
        }
        D_rect(0, 716, SCREEN_W, 52, C_BAR);
        int x = 24;
        x += D_hint(x, 728, KN(K_A), "Gán nút mới") + 20; x += D_hint(x, 728, KN(K_Y), "Đổi chỗ A / B") + 20; x += D_hint(x, 728, KN(K_X), "Mặc định") + 20; D_hint(x, 728, KN(K_B), "Xong");
        return;
    }
    if (A.setGroup < 0) { draw_groups(); return; }
    int ids[8], nids = group_rows(A.setGroup, ids);
    if (A.setSel >= nids) A.setSel = nids ? nids - 1 : 0;
    int rowh = 60, top = 96 + 40, vis = 9;
    D_icon(GROUP_ICON[A.setGroup], 24, 100, 26, C_MUSTARD);
    D_text(F_BOLD, 20, GROUP_LABEL[A.setGroup], 60, 101, C_MUSTARD, 560, AL_LEFT);
    float target = A.setSel > vis - 3 ? (A.setSel - (vis - 3)) * rowh : 0;
    A.setScroll += (target - A.setScroll) * 0.35f;
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, top - 6, SCREEN_W, vis * rowh + 6});
    for (int r = 0; r < nids; r++) {
        int i = ids[r];
        int y = top + r * rowh - (int)A.setScroll;
        if (y < top - rowh || y > top + vis * rowh) continue;
        char label[160], value[96], note[300];
        setting_text(i, label, sizeof(label), value, sizeof(value), note, sizeof(note));
        bool on = r == A.setSel;
        if (on) D_round(27, y + 3, 640, 52, 10, C_BLACK);
        D_round(24, y, 640, 52, 10, on ? C_INK : C_SURFACE);
        D_text(F_SEMI, 20, label, 42, y + 14, on ? C_DARK : C_INK, 400, AL_LEFT);
        int vw = D_textW(F_BOLD, 18, value) + 24;
        bool cyclic = row_cyclic(i);
        D_round(648 - vw, y + 10, vw, 32, 8, on ? C_MUSTARD : C_RAISED);
        D_text(F_BOLD, 18, value, 648 - vw / 2, y + 15, on ? C_DARK : C_INK, 0, AL_CENTER);
        if (on && cyclic) { D_tri(648 - vw - 18, y + 26, 648 - vw - 10, y + 20, 648 - vw - 10, y + 32, C_DARK); }
    }
    SDL_RenderSetClipRect(A.ren, NULL);
    /* detail card */
    char label[160], value[96], note[300];
    int cur = nids ? ids[A.setSel] : 0;
    setting_text(cur, label, sizeof(label), value, sizeof(value), note, sizeof(note));
    D_shadow(688, 96, SCREEN_W - 712, 300, 14, 6); D_round(688, 96, SCREEN_W - 712, 300, 14, C_SURFACE); D_roundRing(688, 96, SCREEN_W - 712, 300, 14, 2, C_BLACK);
    D_icon("settings", 708, 116, 30, C_MUSTARD);
    D_textBox(F_BOLD, 22, label, 708, 156, SCREEN_W - 752, 2, 28, C_INK);
    D_text(F_PIXEL, 30, value, 708, 214, C_MUSTARD, SCREEN_W - 752, AL_LEFT);
    D_textBox(F_REG, 17, note, 708, 258, SCREEN_W - 752, 5, 24, C_MUTED);
    D_textBox(F_REG, 16, row_cyclic(cur) ? "Trái / Phải để đổi giá trị" : "A để thực hiện", 708, 416, SCREEN_W - 734, 2, 22, C_DIM);
    { char l1r1[16]; snprintf(l1r1, sizeof(l1r1), "%s %s", KN(K_L1), KN(K_R1)); int hx = 708; hx += D_hint(hx, 470, l1r1, "Mục khác") + 16; D_hint(hx, 470, KN(K_B), "Danh sách mục"); }
    draw_nav(4, -1);
}

static const char *quality_badge(void) {
    PlayerStatus st; Player_status(&st);
    static char b[48];
    if (st.state == PS_IDLE || st.state == PS_ERROR || A.resolveJob) return T(QUALITY_LABEL[A.quality]);
    if (st.audio_only) return T("Chỉ âm thanh");
    if (A.localPlayback) { snprintf(b, sizeof(b), T("Đã tải · %dp"), st.height); return b; }
    if (st.height > 0) snprintf(b, sizeof(b), "%dp%s%s", st.height, st.fps > 31 ? "60" : "", st.height >= 720 ? " HD" : "");
    else snprintf(b, sizeof(b), "%s", T(QUALITY_LABEL[A.quality]));
    return b;
}
static void draw_progress(int x, int y, int w, int h, PlayerStatus *st) {
    D_round(x, y, w, h, h / 2, RGBA(244, 239, 230, 60));
    if (st->duration > 0 && !st->live) {
        double played = fmin(1, st->position / st->duration), buf = fmin(1, (st->position + st->buffered) / st->duration);
        D_round(x, y, (int)(w * buf), h, h / 2, RGBA(244, 239, 230, 120));
        D_round(x, y, (int)(w * played), h, h / 2, C_TOMATO);
        /* SponsorBlock segments (green), A–B loop (blue), chapter gaps */
        SponsorSeg seg[24]; int ns = S.sponsor ? Sponsor_get(A.cur.id, seg, 24) : 0;
        for (int i = 0; i < ns; i++) {
            int sx = x + (int)(w * fmin(1, seg[i].start / st->duration)), ex = x + (int)(w * fmin(1, seg[i].end / st->duration));
            if (ex - sx < 2) ex = sx + 2;
            D_rect(sx, y, ex - sx, h, RGBA(0x2F, 0xC5, 0x6A, 230));
        }
        if (A.abA >= 0) {
            int sx = x + (int)(w * fmin(1, A.abA / st->duration)), ex = A.abB > 0 ? x + (int)(w * fmin(1, A.abB / st->duration)) : sx + 3;
            D_rect(sx, y - 3, ex - sx < 3 ? 3 : ex - sx, 3, RGBA(0x3E, 0x8B, 0xFF, 255));
        }
        for (int i = 1; i < A.stream.nchap; i++) { int cx = x + (int)(w * fmin(1, A.stream.chap[i].t / st->duration)); D_rect(cx - 1, y, 3, h, C_BLACK); }
        int kx = x + (int)(w * played);
        D_circle(kx, y + h / 2, h + 3, C_BLACK); D_circle(kx, y + h / 2, h + 1, C_MUSTARD);
        /* seek preview: the storyboard frame where you are about to land, with the chapter name */
        static Uint32 seek_seen; static double seek_t;
        if (A.seekPending) { seek_seen = SDL_GetTicks(); seek_t = A.seekTarget; }
        if (seek_seen && SDL_GetTicks() - seek_seen < 900) {
            /* small on purpose (handheld screens): 176×99 full screen, 136×77 in the player box;
             * YouTube's frames are 160×90, so this is about their own size: sharp and cheap to draw */
            bool big = w > 900;
            int pw = big ? 176 : 136, ph = pw * 9 / 16;
            int c = chapter_at(seek_t);
            SDL_Texture *tex = NULL; SDL_Rect src = {0};
            bool have = Preview_frame(A.ren, seek_t, &tex, &src);
            if (have || c >= 0) {
                int bw = pw;
                if (!have && c >= 0) { bw = D_textW(F_SEMI, 14, A.stream.chap[c].title) + 16; if (bw > 260) bw = 260; if (bw < 90) bw = 90; }
                int tx = x + (int)(w * fmin(1, seek_t / st->duration)) - bw / 2;
                if (tx < x) tx = x;
                if (tx + bw > x + w) tx = x + w - bw;
                int boxh = (have ? ph : 0) + 24 + (c >= 0 ? 20 : 0);
                int by = y - 12 - boxh;
                D_round(tx - 3, by - 3, bw + 6, boxh + 6, 8, RGBA(8, 7, 12, 230));
                if (have) { SDL_RenderCopy(A.ren, tex, &src, &(SDL_Rect){tx, by, pw, ph}); D_roundRing(tx - 3, by - 3, pw + 6, ph + 6, 8, 2, C_MUSTARD); }
                char tm[24]; fmt_time(seek_t, tm, sizeof(tm));
                D_text(F_PIXEL, 22, tm, tx + bw / 2, by + (have ? ph : 0) + 1, C_INK, 0, AL_CENTER);
                if (c >= 0) D_text(F_SEMI, 14, A.stream.chap[c].title, tx + bw / 2, by + (have ? ph : 0) + 24, C_MUSTARD, bw - 6, AL_CENTER);
            }
        }
    } else if (st->live) D_round(x, y, w, h, h / 2, C_TOMATO);
}
/* sound only: a music screen instead of an empty video box (static, no animation: cool and cheap) */
static void draw_music(SDL_Rect a, const PlayerStatus *st, bool big) {
    D_rect(a.x, a.y, a.w, a.h, RGBA(0x12, 0x0F, 0x18, 255));
    SDL_Texture *t = Thumbs_get(A.cur.id);
    int side = a.h * (big ? 46 : 52) / 100;
    int cx = a.x + (big ? a.w / 2 - side - 10 : a.w / 2), cy = a.y + (big ? a.h / 2 : a.h * 40 / 100);
    if (t) {
        /* blurred-looking backdrop: the thumbnail stretched and darkened */
        SDL_SetTextureColorMod(t, 70, 70, 80); SDL_RenderCopy(A.ren, t, NULL, &a); SDL_SetTextureColorMod(t, 255, 255, 255);
    }
    /* record: dark disc, the cover (square crop of the 16:9 thumbnail) in the middle */
    D_circle(cx, cy, side / 2 + 10, C_BLACK);
    for (int r = side / 2 + 6; r > side / 4; r -= 7) D_ring(cx, cy, r, 1, RGBA(255, 255, 255, 18));
    if (t) { SDL_Rect src = {70, 0, 180, 180}; SDL_RenderCopy(A.ren, t, &src, &(SDL_Rect){cx - side / 4, cy - side / 4, side / 2, side / 2}); }
    D_circle(cx, cy, 6, C_BG);
    if (big) {
        int tx = cx + side / 2 + 40, tw = a.x + a.w - tx - 40;
        D_text(F_BOLD, 15, st->state == PS_PLAYING ? "ĐANG PHÁT · CHỈ ÂM THANH" : "CHỈ ÂM THANH", tx, cy - 92, C_MUSTARD, tw, AL_LEFT);
        D_textBox(F_BOLD, 30, A.cur.title, tx, cy - 64, tw, 2, 38, C_INK);
        D_text(F_REG, 20, A.cur.channel, tx, cy + 20, C_MUTED, tw, AL_LEFT);
        int c = chapter_at(st->position);
        if (c >= 0) D_text(F_SEMI, 18, A.stream.chap[c].title, tx, cy + 52, C_INK, tw, AL_LEFT);
        if (A.repeat || A.abB > 0) D_text(F_MED, 16, A.abB > 0 ? T("Lặp đoạn A–B") : T(REPEAT_LABEL[A.repeat]), tx, cy + 82, C_DIM, tw, AL_LEFT);
    }
}
static void draw_stats(int x, int y, PlayerStatus *st) {
    char lines[8][2][128];
    snprintf(lines[0][0], 128, "%s", T("Luồng")); snprintf(lines[0][1], 128, "%s", A.localPlayback ? T("Tệp đã tải") : st->live ? T("HLS trực tiếp") : T("DASH · tải từng phần 10 MB"));
    snprintf(lines[1][0], 128, "%s", T("Hình"));
    if (st->audio_only) snprintf(lines[1][1], 128, "%s", T("Tắt"));
    else snprintf(lines[1][1], 128, T("%dx%d · %.0f khung/s · %s"), st->width, st->height, st->fps, st->vcodec);
    snprintf(lines[2][0], 128, "%s", T("Tiếng")); snprintf(lines[2][1], 128, "%s · %s", st->acodec, Player_usbOutput() ? "DAC USB" : T("loa"));
    snprintf(lines[3][0], 128, "%s", T("Bộ đệm")); snprintf(lines[3][1], 128, T("%.1f giây phía trước"), st->buffered); if (!S.lang) for (char *p = lines[3][1]; *p; p++) if (*p == '.') *p = ',';
    snprintf(lines[4][0], 128, "%s", T("Giải mã")); snprintf(lines[4][1], 128, "%s", st->audio_only ? T("Chỉ giải mã tiếng") : T("Phần mềm · 4 nhân"));
    snprintf(lines[5][0], 128, "%s", T("Bỏ khung")); snprintf(lines[5][1], 128, "%u / %u", st->dropped, st->decoded);
    snprintf(lines[6][0], 128, "%s", T("Lệch A/V")); snprintf(lines[6][1], 128, T("%+d ms · đồng bộ theo tiếng"), st->av_offset_ms);
    snprintf(lines[7][0], 128, "%s", T("Trễ loa")); snprintf(lines[7][1], 128, "%.0f ms %+d ms", Player_latencyMs(), S.av_offset_ms);
    D_round(x, y, 500, 262, 12, RGBA(10, 9, 14, 225)); D_roundRing(x, y, 500, 262, 12, 2, C_LINE);
    D_text(F_XBOLD, 15, "THÔNG TIN LUỒNG", x + 18, y + 12, C_MUSTARD, 0, AL_LEFT);
    for (int i = 0; i < 8; i++) {
        D_text(F_REG, 17, lines[i][0], x + 18, y + 40 + i * 27, C_MUTED, 0, AL_LEFT);
        D_text(F_PIXEL, 24, lines[i][1], x + 136, y + 36 + i * 27, C_INK, 350, AL_LEFT);
    }
}
static void draw_player_overlays(SDL_Rect a, PlayerStatus *st, bool big) {
    int cx = a.x + a.w / 2, cy = a.y + a.h / 2;
    bool loading = A.resolveJob || st->state == PS_LOADING || st->state == PS_BUFFERING;
    if (A.watchErr[0] || st->state == PS_ERROR) {
        D_rect(a.x, a.y, a.w, a.h, RGBA(8, 7, 12, 200));
        D_text(F_BOLD, big ? 26 : 22, "Không phát được video", cx, cy - 34, C_INK, a.w - 40, AL_CENTER);
        D_text(F_REG, 18, A.watchErr[0] ? A.watchErr : st->error, cx, cy + 2, C_MUTED, a.w - 40, AL_CENTER);
        D_text(F_MED, 18, "Bấm A để thử lại", cx, cy + 34, C_MUSTARD, 0, AL_CENTER);
        return;
    }
    if (loading) {
        D_rect(a.x, a.y, a.w, a.h, RGBA(8, 7, 12, 150));
        D_spinner(cx, cy - 16, big ? 36 : 29, C_MUSTARD);
        bool slow = A.resolveJob && SDL_GetTicks() - A.resolveSince > 6000;
        const char *msg = slow ? "Video thiếu nhi / được bảo vệ · đang giải mã luồng (10–40 giây)…" : A.resolveJob ? "Đang lấy luồng YouTube…" : st->state == PS_BUFFERING ? "Mạng chậm · đang nạp thêm…" : "Đang mở luồng…";
        D_text(F_SEMI, big ? 22 : 20, msg, cx, cy + 28, C_INK, a.w - 40, AL_CENTER);
    } else if (st->state == PS_PAUSED || st->state == PS_ENDED) {
        D_circle(cx, cy, big ? 48 : 44, RGBA(8, 7, 12, 160)); D_ring(cx, cy, big ? 48 : 44, 3, C_INK);
        D_tri(cx - 12, cy - 20, cx - 12, cy + 20, cx + 22, cy, C_INK);
    }
    if (Player_switching()) { D_round(a.x + 12, a.y + 12, 210, 30, 8, RGBA(8, 7, 12, 200)); D_text(F_MED, 16, "Đang đổi chất lượng…", a.x + 22, a.y + 17, C_INK, 190, AL_LEFT); }
    if (A.flash[0] && SDL_GetTicks() < A.flashUntil) {
        int w = D_textW(F_BOLD, big ? 30 : 26, A.flash) + 44;
        D_round(cx - w / 2, cy - 30, w, 60, 30, RGBA(8, 7, 12, 210));
        D_text(F_BOLD, big ? 30 : 26, A.flash, cx, cy - D_fontHeight(F_BOLD, big ? 30 : 26) / 2, C_INK, 0, AL_CENTER);
    }
}
static void draw_panel(void) {
    if (!A.panel) return;
    int x = SCREEN_W - 392;
    D_rect(x, 0, 392, SCREEN_H, C_SURFACE); D_rect(x, 0, 3, SCREEN_H, C_BLACK);
    const char *title = A.panel == PANEL_QUALITY ? "Chất lượng video" : A.panel == PANEL_SPEED ? "Tốc độ phát" : A.panel == PANEL_DOWNLOAD ? "Tải về máy" :
                        A.panel == PANEL_PLAYLIST ? "Thêm vào danh sách" : A.panel == PANEL_CHAPTERS ? "Chương" : A.panel == PANEL_FILTER ? "Bộ lọc tìm kiếm" : "Tùy chọn video";
    char subb[300];
    const char *sub = A.panel == PANEL_QUALITY ? "Đổi chất lượng mà tiếng vẫn chạy liền" : A.panel == PANEL_SPEED ? "Tiếng giữ đúng cao độ khi tua nhanh" :
                      A.panel == PANEL_FILTER ? "Trái / Phải đổi · X bỏ hết lọc" : A.panel == PANEL_DOWNLOAD ? (snprintf(subb, sizeof(subb), T("File lưu ở %s"), Export_dir()), subb) : A.cur.title;
    D_text(F_XBOLD, 28, title, x + 20, 22, C_INK, 352, AL_LEFT);
    D_text(F_REG, 17, sub, x + 20, 62, C_MUTED, 352, AL_LEFT);
    int n = panel_rows();
    const int rowh = 66, top = 96, vis = (SCREEN_H - 50 - top) / rowh;
    if (A.panelSel < A.panelFirst) A.panelFirst = A.panelSel;
    if (A.panelSel >= A.panelFirst + vis) A.panelFirst = A.panelSel - vis + 1;
    if (A.panelFirst > 0 && n <= vis) A.panelFirst = 0;
    if (A.panelFirst > 0) D_tri(x + 196 - 8, top - 4, x + 196 + 8, top - 4, x + 196, top - 12, C_MUTED);
    if (A.panelFirst + vis < n) D_tri(x + 196 - 8, top + vis * rowh - 2, x + 196 + 8, top + vis * rowh - 2, x + 196, top + vis * rowh + 6, C_MUTED);
    PlayerStatus pst; Player_status(&pst);
    for (int i = A.panelFirst; i < n && i < A.panelFirst + vis; i++) {
        int y = top + (i - A.panelFirst) * rowh;
        bool sel = i == A.panelSel, avail = A.panel != PANEL_QUALITY || quality_available(i);
        bool current = A.panel == PANEL_QUALITY ? i == A.quality : A.panel == PANEL_SPEED ? i == A.speedIx : false;
        char label[160], note[200];
        if (A.panel == PANEL_QUALITY) { snprintf(label, sizeof(label), "%s", T(QUALITY_LABEL[i])); snprintf(note, sizeof(note), "%s", avail ? T(QUALITY_NOTE[i]) : T("Video này không có")); }
        else if (A.panel == PANEL_DOWNLOAD) { snprintf(label, sizeof(label), "%s", T(DL_LABEL[i])); snprintf(note, sizeof(note), "%s", T(DL_NOTE[i])); }
        else if (A.panel == PANEL_PLAYLIST) {
            if (i >= PL_count()) { snprintf(label, sizeof(label), "%s", T("+ Tạo danh sách mới")); snprintf(note, sizeof(note), "%s", T("Đặt tên rồi thêm video này vào")); }
            else { snprintf(label, sizeof(label), "%s", T(PL_name(i))); snprintf(note, sizeof(note), T("%d video · A thêm / bỏ"), PL_list(i)->count); current = PL_has(i, A.cur.id); }
        }
        else if (A.panel == PANEL_CHAPTERS) {
            char tm[24]; fmt_time(A.stream.chap[i].t, tm, sizeof(tm));
            snprintf(label, sizeof(label), "%s", A.stream.chap[i].title); snprintf(note, sizeof(note), "%s", tm);
            current = chapter_at(pst.position) == i;
        }
        else if (A.panel == PANEL_FILTER) {
            static const char *L[6] = {"Thời gian tải lên", "Thời lượng", "Sắp xếp", "Chỉ video trực tiếp", "Tìm trong", "Áp dụng"};
            snprintf(label, sizeof(label), "%s", T(L[i]));
            snprintf(note, sizeof(note), "%s", i == 0 ? T(FDATE[A.fDate]) : i == 1 ? T(FDUR[A.fDur]) : i == 2 ? T(FSORT[A.fSort]) : i == 3 ? T(A.fLive ? "Bật" : "Tắt") :
                     i == 4 ? T(A.fMusic ? "Bài hát (YouTube Music)" : "Video YouTube") : T("Tìm lại với bộ lọc này"));
        }
        else if (A.panel == PANEL_SPEED) { snprintf(label, sizeof(label), "%s", SPEED_LABEL[i]); snprintf(note, sizeof(note), "%s", i == 2 ? T("Bình thường") : i == 0 ? T("Chậm") : i == 5 ? T("Nhanh") : ""); }
        else {
            switch (opt_id(i)) {
                case 8: { char sl[48]; sleep_label(sl, sizeof(sl)); snprintf(label, sizeof(label), "%s · %s", T("Hẹn giờ tắt"), sl);
                    snprintf(note, sizeof(note), "%s", T(sleep_quits() ? "A đổi thời gian · hết giờ thì thoát app" : "A đổi thời gian · hết giờ thì dừng phát")); break; }
                case 7: snprintf(label, sizeof(label), "%s · %s", T("Phụ đề"), T(SUB_OVERRIDE[A.subOverride])); snprintf(note, sizeof(note), "%s", Subs_status()); break;
                case 0: snprintf(label, sizeof(label), "%s", T("Chất lượng")); snprintf(note, sizeof(note), T("%s · phím %s"), T(QUALITY_LABEL[A.quality]), KN(K_X)); break;
                case 1: snprintf(label, sizeof(label), "%s", T("Tốc độ phát")); snprintf(note, sizeof(note), T("%s · phím %s"), SPEED_LABEL[A.speedIx], KN(K_START)); break;
                case 2: snprintf(label, sizeof(label), "%s", T("Nghe nền (chỉ tiếng)")); snprintf(note, sizeof(note), "%s", T("Về menu máy, tiếng vẫn phát · mở lại app để xem tiếp")); break;
                case 3: snprintf(label, sizeof(label), "%s", Store_isLater(A.cur.id) ? T("Bỏ khỏi Xem sau") : T("Lưu vào Xem sau")); snprintf(note, sizeof(note), "%s", T("Thư viện › Xem sau")); break;
                case 4: snprintf(label, sizeof(label), "%s", Store_isChannel(A.cur.channel_id) ? T("Bỏ theo dõi kênh") : T("Theo dõi kênh")); snprintf(note, sizeof(note), "%s", A.cur.channel); break;
                case OPT_DOWNLOAD: snprintf(label, sizeof(label), "%s", Download_busy() ? T("Đang tải video khác…") : T("Tải về · video, MP4, nhạc")); snprintf(note, sizeof(note), "%s", Store_hasDownload(A.cur.id) ? T("Đã có trong máy · A để lưu file") : T("Video 720p, file MP4, M4A, Opus, MP3")); break;
                case OPT_REPEAT: snprintf(label, sizeof(label), "%s · %s", T("Lặp lại"), T(REPEAT_LABEL[A.repeat])); snprintf(note, sizeof(note), "%s", T("A / Trái / Phải: tắt, 1 video, cả danh sách, ngẫu nhiên")); break;
                case OPT_AB: {
                    char a1[16], b1[16]; fmt_time(A.abA, a1, sizeof(a1)); fmt_time(A.abB, b1, sizeof(b1));
                    if (A.abA < 0) { snprintf(label, sizeof(label), "%s", T("Lặp đoạn A–B")); snprintf(note, sizeof(note), "%s", T("A: đặt điểm A ở chỗ đang phát")); }
                    else if (A.abB < 0) { snprintf(label, sizeof(label), T("A–B · A = %s"), a1); snprintf(note, sizeof(note), "%s", T("A: đặt điểm B ở chỗ đang phát")); }
                    else { snprintf(label, sizeof(label), T("A–B · %s – %s"), a1, b1); snprintf(note, sizeof(note), "%s", T("A: tắt lặp đoạn")); }
                    break; }
                case OPT_CHAPTERS: { int c = chapter_at(pst.position); snprintf(label, sizeof(label), T("Chương (%d)"), A.stream.nchap); snprintf(note, sizeof(note), "%s", c >= 0 ? A.stream.chap[c].title : ""); break; }
                case OPT_BOOST: snprintf(label, sizeof(label), T("Âm lượng · %d%%%s"), 100 + 50 * S.boost, S.voice ? T(" · giọng rõ") : ""); snprintf(note, sizeof(note), "%s", T("Trái / Phải hoặc A đổi · tăng cho video tiếng nhỏ")); break;
                case OPT_LOCK: snprintf(label, sizeof(label), "%s", T("Khóa phím")); snprintf(note, sizeof(note), "%s", T("Bỏ túi không lo bấm nhầm · SELECT ×3 để mở")); break;
                case OPT_MUSIC: { bool on = !strcmp(QUALITY_ID[A.quality], "audio");
                    snprintf(label, sizeof(label), "%s", on ? T("Bật lại hình") : T("Chế độ nghe nhạc")); snprintf(note, sizeof(note), "%s", on ? T("Quay về chất lượng trước đó") : T("Tắt hình, màn hình nhạc · mát máy, pin lâu")); break; }
                case OPT_LIKE: { bool on = Account_likeState(A.cur.id) == 1;
                    snprintf(label, sizeof(label), "%s", on ? T("Bỏ thích") : T("Thích video này")); snprintf(note, sizeof(note), "%s", T("Lưu vào tài khoản Google · danh sách Video đã thích")); break; }
                case OPT_FILL: snprintf(label, sizeof(label), T("Khung hình · %s"), S.vfill ? T("Lấp đầy màn hình") : T("Mặc định")); snprintf(note, sizeof(note), "%s", T("Toàn màn hình: Mặc định đủ hình · Lấp đầy phóng to cho kín màn, cắt bớt mép")); break;
                case OPT_ZOOM: snprintf(label, sizeof(label), "%s", T("Zoom và di chuyển hình")); snprintf(note, sizeof(note), "%s", T("R1 phóng to · L1 thu nhỏ · D-pad chọn chỗ xem · trong toàn màn hình bấm Xuống")); break;
                case OPT_SCREENOFF: snprintf(label, sizeof(label), "%s", T("Tắt màn hình, nghe tiếp")); snprintf(note, sizeof(note), "%s", T("Tiếng vẫn chạy, đỡ tốn pin · bấm phím bất kỳ để bật lại")); break;
                case OPT_RADIO: snprintf(label, sizeof(label), "%s", T("Mix nhạc từ bài này")); snprintf(note, sizeof(note), "%s", T("YouTube Music chọn tiếp các bài hợp gu · phát liên tục")); break;
                case OPT_PLAYLIST: snprintf(label, sizeof(label), "%s", T("Thêm vào danh sách phát")); snprintf(note, sizeof(note), "%s", T("Yêu thích và danh sách của bạn · Thư viện")); break;
                default: snprintf(label, sizeof(label), "%s", A.stats ? T("Ẩn thông tin luồng") : T("Hiện thông tin luồng")); snprintf(note, sizeof(note), "%s", T("Bộ đệm, khung hình, lệch tiếng–hình")); break;
            }
        }
        D_round(x + 20, y, 352, 60, 12, sel ? C_INK : C_RAISED);
        if (sel) D_roundRing(x + 15, y - 5, 362, 70, 15, 4, C_MUSTARD);
        SDL_Color fg = sel ? C_DARK : avail ? C_INK : C_DIM, sub2 = sel ? C_LINE : C_MUTED;
        if (current) D_icon("check", x + 32, y + 17, 26, sel ? C_DARK : C_MUSTARD);
        D_text(F_BOLD, 21, label, x + 70, y + (note[0] ? 6 : 16), fg, 290, AL_LEFT);
        if (note[0]) D_text(F_REG, 15, note, x + 70, y + 35, sub2, 290, AL_LEFT);
    }
    D_text(F_MED, 17, A.panel == PANEL_DOWNLOAD || A.panel == PANEL_PLAYLIST || A.panel == PANEL_CHAPTERS ? "Lên/Xuống chọn · A Chọn · B Quay lại" : "Lên/Xuống chọn · A Áp dụng · B Đóng", x + 20, SCREEN_H - 40, C_MUTED, 0, AL_LEFT);
}
static void draw_subs(const PlayerStatus *st, int cx, int bottom, int max_w, bool full) {
    if (st->state == PS_IDLE || st->state == PS_ERROR || A.watchErr[0]) return;
    const char *line = Subs_text(st->position);
    if (!line) return;
    long idx = 0; const char *f = Subs_fontFor(Subs_target(), &idx);
    D_setSubFont(f, idx);
    static const int SZ[2][3] = {{18, 22, 26}, {24, 30, 36}};
    D_subtitle(line, SZ[full][S.sub_size], cx, bottom, max_w, full ? 3 : 2);
}
static void draw_watch(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BG);
    PlayerStatus st; ui_status(&st);
    SDL_Rect a = {24, 24, 640, 360};
    SDL_Texture *t; int w, h;
    Player_present(A.ren, &t, &w, &h);
    if (st.audio_only && st.state != PS_IDLE && st.state != PS_ERROR && !A.watchErr[0]) draw_music(a, &st, false);
    else if (st.audio_only || !t || st.state == PS_IDLE) {
        D_rect(a.x, a.y, a.w, a.h, RGBA(0x12, 0x0F, 0x18, 255));
        D_thumb(A.cur.id, (SDL_Rect){a.x + 160, a.y + 60, 320, 180}, RGBA(0x12, 0x0F, 0x18, 255));
    } else D_video(t, w, h, a);
    draw_player_overlays(a, &st, false);
    draw_subs(&st, a.x + a.w / 2, a.y + a.h - 92, a.w - 40, false);
    D_rect(a.x, a.y + a.h - 86, a.w, 86, RGBA(0, 0, 0, 120));
    draw_progress(a.x + 16, a.y + a.h - 50, a.w - 32, 6, &st);
    char tm[64], p1[24], p2[24]; fmt_time(st.position, p1, sizeof(p1)); fmt_time(st.duration > 0 ? st.duration : A.cur.duration, p2, sizeof(p2));
    if (st.live || A.cur.live) snprintf(tm, sizeof(tm), "%s", T("TRỰC TIẾP")); else snprintf(tm, sizeof(tm), "%s / %s", p1, p2);
    D_text(F_PIXEL, 26, tm, a.x + 16, a.y + a.h - 38, C_INK, 0, AL_LEFT);
    const char *qb = quality_badge(); int qw = D_textW(F_XBOLD, 15, qb) + 16;
    int sw = D_textW(F_BOLD, 15, SPEED_LABEL[A.speedIx]) + 16;
    D_round(a.x + a.w - 16 - sw, a.y + a.h - 36, sw, 26, 4, RGBA(244, 239, 230, 40)); D_text(F_BOLD, 15, SPEED_LABEL[A.speedIx], a.x + a.w - 16 - sw / 2, a.y + a.h - 33, C_INK, 0, AL_CENTER);
    D_round(a.x + a.w - 24 - sw - qw, a.y + a.h - 36, qw, 26, 4, C_MUSTARD); D_text(F_XBOLD, 15, qb, a.x + a.w - 24 - sw - qw / 2, a.y + a.h - 33, C_DARK, 0, AL_CENTER);
    D_corners(a.x, a.y, a.w, a.h, 14, C_BG);
    D_roundRing(a.x, a.y, a.w, a.h, 14, 3, C_BLACK);
    if (A.watchFocus == 0) D_roundRing(a.x - 8, a.y - 8, a.w + 16, a.h + 16, 20, 4, C_MUSTARD);
    if (A.stats) draw_stats(a.x + 12, a.y + 12, &st);
    int x = 688, cw = SCREEN_W - 712;
    int used = D_textBox(F_BOLD, 25, A.cur.title, x, 20, cw, 4, 31, C_INK);
    int y = 20 + used * 31 + 8;
    char views[64], meta[160]; fmt_views(A.cur.views, A.cur.live, views, sizeof(views));
    if (strlen(A.stream.upload_date) == 8) snprintf(meta, sizeof(meta), "%s%s%.2s/%.2s/%.4s", views, *views ? " · " : "", A.stream.upload_date + 6, A.stream.upload_date + 4, A.stream.upload_date);
    else snprintf(meta, sizeof(meta), "%s", views);
    D_text(F_REG, 18, meta, x, y, C_MUTED, cw, AL_LEFT); y += 40;
    D_circle(x + 24, y + 24, 24, C_BLACK);
    if (!draw_avatar(A.cur.channel_id, A.cur.channel, x + 24, y + 24, 23, C_BG)) {
        D_circle(x + 24, y + 24, 22, avatar_color(A.cur.channel));
        char ini[16]; initials(A.cur.channel, ini); D_text(F_XBOLD, 17, ini, x + 24, y + 24 - D_fontHeight(F_XBOLD, 17) / 2, C_INK, 0, AL_CENTER);
    }
    bool following = Store_isChannel(A.cur.channel_id);
    const char *fl = T(following ? "Đang theo dõi" : "Theo dõi");
    int fw = D_textW(F_BOLD, 16, fl) + 24;
    D_text(F_SEMI, 21, A.cur.channel, x + 60, y + 10, C_INK, cw - 72 - fw, AL_LEFT);
    D_round(x + cw - fw, y + 4, fw, 40, 10, following ? C_RAISED : C_INK);
    D_text(F_BOLD, 16, fl, x + cw - fw / 2, y + 24 - D_fontHeight(F_BOLD, 16) / 2, following ? C_INK : C_DARK, 0, AL_CENTER);
    if (A.watchFocus == 2 && A.btnSel == 0) D_roundRing(x + cw - fw - 5, y - 1, fw + 10, 50, 14, 4, C_MUSTARD);
    y += 66;
    const char *acts[4][2] = {{"clock", Store_isLater(A.cur.id) ? "Đã lưu" : "Xem sau"}, {"download", Store_hasDownload(A.cur.id) ? "Đã tải" : "Tải về"}, {"sliders-horizontal", QUALITY_LABEL[A.quality]}, {"gauge", "Tốc độ"}};
    for (int i = 0; i < 4; i++) {
        int bx = x + (i % 2) * 162, by = y + (i / 2) * 62;
        bool bon = A.watchFocus == 2 && A.btnSel == i + 1;
        D_round(bx, by, 150, 52, 12, bon ? C_RAISED : C_SURFACE); D_roundRing(bx, by, 150, 52, 12, 2, C_LINE);
        if (bon) D_roundRing(bx - 5, by - 5, 160, 62, 16, 4, C_MUSTARD);
        D_icon(acts[i][0], bx + 14, by + 15, 22, C_INK);
        D_text(F_SEMI, 17, acts[i][1], bx + 44, by + 26 - D_fontHeight(F_SEMI, 17) / 2, C_INK, 98, AL_LEFT);
    }
    D_text(F_XBOLD, 24, "Tiếp theo", 24, 402, C_INK, 0, AL_LEFT);
    D_text(F_MED, 17, "Lên: các nút bên phải · Xuống: Tiếp theo · L1/R1 video trước/sau", SCREEN_R, 408, C_MUTED, 0, AL_RIGHT);
    int nnext = A.queue.count - A.qpos - 1; if (nnext < 0) nnext = 0;
    if (A.nextSel >= nnext) A.nextSel = nnext ? nnext - 1 : 0;
    /* a sliding window of 4 over all suggestions */
    if (A.nextSel < A.nextFirst) A.nextFirst = A.nextSel;
    const int nw = NEXT_N;
    if (A.nextSel > A.nextFirst + nw - 1) A.nextFirst = A.nextSel - (nw - 1);
    if (A.nextFirst > (nnext > nw ? nnext - nw : 0)) A.nextFirst = nnext > nw ? nnext - nw : 0;
    if (nnext <= 0) D_text(F_REG, 19, A.moreJob ? "Đang tải thêm gợi ý…" : "Hết danh sách · bấm B để chọn video khác", 24, 470, C_DIM, 0, AL_LEFT);
    if (nnext > nw) {
        char pos[32]; snprintf(pos, sizeof(pos), "%d / %d", A.nextSel + 1, nnext);
        D_text(F_PIXEL, 22, pos, 150, 404, C_DIM, 0, AL_LEFT);
    }
    for (int i = A.nextFirst; i < nnext && i < A.nextFirst + nw; i++) {
        VideoItem *v = &A.queue.items[A.qpos + 1 + i];
        int cx = 24 + (i - A.nextFirst) * 248, cy = 444;
        bool on = A.watchFocus == 1 && i == A.nextSel;
        if (on) { cx -= 3; cy -= 3; D_shadow(cx, cy, 232, 216, 14, 8); D_round(cx, cy, 232, 216, 14, C_RAISED); D_roundRing(cx - 4, cy - 4, 240, 224, 16, 4, C_MUSTARD); }
        D_thumb(v->id, (SDL_Rect){cx + 6, cy + 6, 220, 124}, on ? C_RAISED : C_BG);
        if (v->duration > 0) { char d[24]; fmt_time(v->duration, d, sizeof(d)); int bw = D_textW(F_PIXEL, 20, d) + 10; D_round(cx + 220 - bw, cy + 104, bw, 22, 4, RGBA(8, 7, 12, 220)); D_text(F_PIXEL, 20, d, cx + 220 - bw / 2, cy + 103, C_INK, 0, AL_CENTER); }
        D_textBox(F_SEMI, 18, v->title, cx + 8, cy + 136, 216, 2, 23, C_INK);
        D_text(F_REG, 15, v->channel, cx + 8, cy + 186, C_MUTED, 216, AL_LEFT);
    }
    D_rect(0, 716, SCREEN_W, 52, C_BAR); D_rect(0, 716, SCREEN_W, 2, C_RAISED);
    int hx = 24;
    if (A.watchFocus == 2) { hx += D_hint(hx, 728, "UD", "Chọn nút") + 20; hx += D_hint(hx, 728, KN(K_A), "Bấm") + 20; hx += D_hint(hx, 728, KN(K_SELECT), "Tùy chọn") + 20; D_hint(hx, 728, KN(K_B), "Về trình phát"); }
    else { hx += D_hint(hx, 728, KN(K_A), "Phát/dừng") + 16; hx += D_hint(hx, 728, "LR", "Tua 10 giây") + 16; hx += D_hint(hx, 728, KN(K_Y), "Toàn màn hình") + 16; hx += D_hint(hx, 728, KN(K_X), "Chất lượng") + 16; hx += D_hint(hx, 728, KN(K_SELECT), "Tùy chọn") + 16; D_hint(hx, 728, KN(K_B), "Về"); }
    draw_panel();
}
/* zoom mode: a small map of the whole picture with the part on screen, the zoom, and the keys */
static void draw_zoom(void) {
    bool keys = A.zoomMode;
    if (!keys && SDL_GetTicks() - A.zoomShownAt > 1500) return;
    SDL_Texture *t; int w, h; Player_present(A.ren, &t, &w, &h);
    int mw = 176, mh = w > 0 && h > 0 ? mw * h / w : 99; if (mh > 176) { mh = 176; mw = 176 * w / (h ? h : 1); }
    int mx = SCREEN_R - mw, my = 24;
    D_round(mx - 10, my - 10, mw + 20, mh + 52, 12, RGBA(8, 7, 12, 190));
    if (t) SDL_RenderCopy(A.ren, t, NULL, &(SDL_Rect){mx, my, mw, mh}); else D_rect(mx, my, mw, mh, C_SURFACE);
    D_rect(mx, my, mw, mh, RGBA(0, 0, 0, 110));
    SDL_FRect v = A.zoomView;
    int vx = mx + (int)(v.x * mw), vy = my + (int)(v.y * mh), vw = (int)(v.w * mw + 0.5f), vh = (int)(v.h * mh + 0.5f);
    if (t) SDL_RenderCopy(A.ren, t, &(SDL_Rect){(int)(v.x * w), (int)(v.y * h), (int)(v.w * w), (int)(v.h * h)}, &(SDL_Rect){vx, vy, vw, vh});
    D_roundRing(vx - 1, vy - 1, vw + 2, vh + 2, 3, 2, C_MUSTARD);
    char z[32]; snprintf(z, sizeof(z), "Zoom ×%.2g", ZOOM_STEP[A.zoomIx]);
    for (char *c = z; *c; c++) if (*c == '.') *c = ',';
    D_text(F_BOLD, 18, z, mx + mw / 2, my + mh + 8, C_INK, 0, AL_CENTER);
    if (!keys) return;
    D_rect(0, 712, SCREEN_W, 56, RGBA(8, 7, 12, 210));
    char lr[16]; snprintf(lr, sizeof(lr), "%s", KN(K_R1));
    int x = 24; x += D_hint(x, 724, lr, "Phóng to") + 18; x += D_hint(x, 724, KN(K_L1), "Thu nhỏ hình") + 18;
    x += D_hint(x, 724, "UD", "Di chuyển hình") + 18; x += D_hint(x, 724, KN(K_X), "Đặt lại") + 18; D_hint(x, 724, KN(K_B), "Xong");
}
static void draw_full(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BLACK);
    PlayerStatus st; ui_status(&st);
    int fvh = SCREEN_W * 9 / 16; if (fvh > SCREEN_H) fvh = SCREEN_H;
    SDL_Rect a = {0, (SCREEN_H - fvh) / 2, SCREEN_W, fvh};
    SDL_Texture *t; int w, h;
    Player_present(A.ren, &t, &w, &h);
    if (st.audio_only && st.state != PS_IDLE && st.state != PS_ERROR && !A.watchErr[0]) draw_music((SDL_Rect){0, 0, SCREEN_W, SCREEN_H}, &st, true);
    else if (st.audio_only || !t) {
        D_rect(a.x, a.y, a.w, a.h, RGBA(0x12, 0x0F, 0x18, 255));
        D_thumb(A.cur.id, (SDL_Rect){SCREEN_CX - 160, 260, 320, 180}, RGBA(0x12, 0x0F, 0x18, 255));
    } else { VideoView vv = {S.vfill, ZOOM_STEP[A.zoomIx], A.panX, A.panY}; D_videoNative(t, w, h, &vv, &A.zoomView); }
    Uint32 now = SDL_GetTicks();
    bool osd = A.osd && (now < A.osdUntil || st.state != PS_PLAYING || A.panel) && !A.zoomMode;
    if (A.osd && now >= A.osdUntil && st.state == PS_PLAYING && !A.panel) A.osd = false;
    draw_player_overlays(a, &st, true);
    draw_subs(&st, SCREEN_CX, osd ? 668 : 656, SCREEN_W - 124, true);
    if (osd) {
        const char *qb = quality_badge(); int qw = D_textW(F_XBOLD, 17, qb) + 20, sw = D_textW(F_BOLD, 17, SPEED_LABEL[A.speedIx]) + 20;
        /* clock / battery / Wi-Fi left of the badges; the title gets what is left (at least 420 px) */
        int sl = draw_status(SCREEN_R - sw - 10 - qw - 22, 24 + 420 + 20, 47);
        int tmax = sl - 24 - 16; if (tmax > 700) tmax = 700;
        D_text(F_BOLD, 25, A.cur.title, 24, 16, C_INK, tmax, AL_LEFT);
        char views[64], meta[200]; fmt_views(A.cur.views, A.cur.live, views, sizeof(views));
        snprintf(meta, sizeof(meta), "%s%s%s", A.cur.channel, *views ? " · " : "", views);
        D_text(F_REG, 18, meta, 24, 54, C_MUTED, tmax, AL_LEFT);
        D_round(SCREEN_R - sw, 32, sw, 30, 4, RGBA(244, 239, 230, 40)); D_text(F_BOLD, 17, SPEED_LABEL[A.speedIx], SCREEN_R - sw / 2, 35, C_INK, 0, AL_CENTER);
        D_round(SCREEN_R - sw - 10 - qw, 32, qw, 30, 4, C_MUSTARD); D_text(F_XBOLD, 17, qb, SCREEN_R - sw - 10 - qw / 2, 35, C_DARK, 0, AL_CENTER);
        if (st.state == PS_PLAYING && !A.panel) { D_circle(SCREEN_CX, 384, 48, RGBA(8, 7, 12, 130)); D_ring(SCREEN_CX, 384, 48, 3, C_INK); D_round(SCREEN_CX - 16, 364, 10, 40, 3, C_INK); D_round(SCREEN_CX + 6, 364, 10, 40, 3, C_INK); }
        draw_progress(24, 684, SCREEN_W - 48, 8, &st);
        char tm[64], p1[24], p2[24]; fmt_time(st.position, p1, sizeof(p1)); fmt_time(st.duration, p2, sizeof(p2));
        if (st.live) snprintf(tm, sizeof(tm), "%s", T("TRỰC TIẾP")); else snprintf(tm, sizeof(tm), "%s / %s", p1, p2);
        D_text(F_PIXEL, 30, tm, 24, 708, C_INK, 0, AL_LEFT);
        int hx = SCREEN_R;
        const char *hk[5][2] = {{KN(K_B), "Thu nhỏ"}, {KN(K_SELECT), "Tùy chọn"}, {KN(K_START), "Tốc độ"}, {KN(K_X), "Chất lượng"}, {"UD", "Zoom"}};
        for (int i = 0; i < 5; i++) {
            int kw = D_textW(F_PIXEL, 24, hk[i][0]) + (strlen(hk[i][0]) > 1 ? 14 : 0); if (kw < 28) kw = 28;
            int ww = kw + 8 + D_textW(F_MED, 18, hk[i][1]) + 24;
            hx -= ww; D_round(hx, 708, ww - 8, 42, 10, C_SURFACE); D_roundRing(hx, 708, ww - 8, 42, 10, 2, C_LINE);
            D_hint(hx + 8, 715, hk[i][0], hk[i][1]);
        }
    }
    if (A.stats) draw_stats(24, 112, &st);
    draw_zoom();
    draw_panel();
}
static void draw_volume(void) {
    if (SDL_GetTicks() >= A.volUntil) return;
    int v = Sys_volume();
    int x = SCREEN_W - 80, y = 170, w = 60, h = 400;
    D_round(x + 6, y + 6, w, h, 16, C_BLACK); D_round(x, y, w, h, 16, C_SURFACE); D_roundRing(x, y, w, h, 16, 2, C_LINE);
    int bx = x + 20, by = y + 58, bh = h - 120;
    D_round(bx, by, 20, bh, 10, C_RAISED);
    int fill = bh * v / 20;
    if (fill > 0) D_round(bx, by + bh - fill, 20, fill, 10, v ? C_MUSTARD : C_DIM);
    char num[8]; snprintf(num, sizeof(num), "%d", v * 5);
    D_text(F_PIXEL, 30, num, x + w / 2, y + 12, C_INK, 0, AL_CENTER);
    D_icon("headphones", x + 16, y + h - 54, 28, C_MUTED);
    D_text(F_MED, 13, Sys_output(), x + w / 2, y + h - 22, C_MUTED, w - 6, AL_CENTER);
}
static void draw_quick(void) {
    if (!A.quick) return;
    D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 170));
    int w = 560, x = (SCREEN_W - w) / 2, y = 104, h = 556;
    D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
    D_text(F_XBOLD, 28, "Bảng nhanh", x + 28, y + 22, C_INK, 0, AL_LEFT);
    char vol[64]; snprintf(vol, sizeof(vol), "%s · %d%%", T(Sys_output()), Sys_volume() * 5);
    D_text(F_MED, 18, vol, x + w - 28, y + 30, C_MUTED, 0, AL_RIGHT);
    char sl[48], st[96], sn[160]; sleep_label(sl, sizeof(sl));
    snprintf(st, sizeof(st), "%s · %s", T("Hẹn giờ tắt"), sl);
    snprintf(sn, sizeof(sn), "%s", T(sleep_quits() ? "A đổi: 15 · 30 · 45 · 60 · 90 phút · hết video · tắt (thoát app)" : "A đổi: 15 · 30 · 45 · 60 · 90 phút · hết video · tắt (dừng phát)"));
    const char *t[QUICK_N] = {"Tiếp tục", "Tắt màn hình · vẫn nghe", "Nghe nền (về menu)", st, "Thoát ứng dụng"};
    const char *n[QUICK_N] = {"Đóng bảng này", "Như YouTube Premium · bấm nút bất kỳ để bật lại", "Ra menu máy, tiếng vẫn phát", sn, "Dừng phát và đóng NXT Retro Tube"};
    for (int i = 0; i < QUICK_N; i++) {
        int ry = y + 80 + i * 86; bool on = i == A.quickSel;
        D_round(x + 24, ry, w - 48, 74, 12, on ? C_INK : C_RAISED);
        if (on) D_roundRing(x + 19, ry - 5, w - 38, 84, 15, 4, C_MUSTARD);
        D_text(F_BOLD, 22, t[i], x + 44, ry + 10, on ? C_DARK : C_INK, w - 88, AL_LEFT);
        D_text(F_REG, 16, n[i], x + 44, ry + 42, on ? C_LINE : C_MUTED, w - 88, AL_LEFT);
    }
    D_text(F_MED, 17, "A Chọn · Trái/Phải âm lượng · B đóng", x + 28, y + h - 40, C_MUTED, 0, AL_LEFT);
}
static void draw_about(void) {
    if (!A.about) return;
    D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 190));
    int w = 680, x = (SCREEN_W - w) / 2, y = 120, h = 520;
    D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
    D_icon("thumbs-up", x + 30, y + 28, 34, C_MUSTARD);
    D_text(F_XBOLD, 30, "NXT Retro Tube", x + 76, y + 26, C_INK, 0, AL_LEFT);
    char ver[96]; snprintf(ver, sizeof(ver), "%s %s · %s", T("Phiên bản"), APP_VERSION, ROM_LABEL);
    D_text(F_MED, 18, ver, x + w - 30, y + 36, C_MUTED, 0, AL_RIGHT);
    D_text(F_REG, 18, T("Ứng dụng được làm bởi"), x + 30, y + 86, C_MUTED, 0, AL_LEFT);
    D_text(F_XBOLD, 34, APP_AUTHOR, x + 30, y + 112, C_INK, w - 60, AL_LEFT);
    D_textBox(F_REG, 18, T("Nếu bạn thấy app hữu ích, có thể ủng hộ tác giả một ly cà phê. Cảm ơn bạn!"), x + 30, y + 168, w - 60, 2, 26, C_MUTED);
    const char *lab[3] = {"MoMo", "Bank", "PayPal"}, *val[3] = {DONATE_MOMO, DONATE_BANK, DONATE_PAYPAL};
    for (int i = 0; i < 3; i++) {
        int ry = y + 236 + i * 76;
        D_round(x + 30, ry, w - 60, 64, 12, C_RAISED);
        D_round(x + 42, ry + 14, 104, 36, 8, C_MUSTARD);
        D_text(F_BOLD, 19, lab[i], x + 94, ry + 21, C_DARK, 0, AL_CENTER);
        D_text(F_PIXEL, 34, val[i], x + 168, ry + 13, C_INK, w - 220, AL_LEFT);
    }
    D_text(F_MED, 17, T("A / B đóng"), x + 30, y + h - 40, C_MUTED, 0, AL_LEFT);
}
/* ---------- kids mode (parental controls) ---------- */
enum { KR_ON, KR_PIN, KR_LIMIT, KR_FROM, KR_TO, KR_BREAK, KR_ONLY, KR_CHANNELS, KR_WORDS, KR_REPORT, KR_EXTRA, KR_COUNT };
static const int BREAKS[] = {0, 15, 20, 30, 45, 60};
static void kids_apply(void) { Innertube_setSafety(K.enabled); reset_feeds(); load_feed(A.tab, true); }
static void pin_open(int purpose) {
    A.pinFor = purpose; A.pinPos = 0; A.pinErrUntil = 0;
    memcpy(A.pin, "0000", 5);
}
static void kids_resume(void) {
    PlayerStatus st; Player_status(&st);
    if (A.hasCur && st.state == PS_PAUSED) Player_setPaused(false);
}
static void pin_submit(void) {
    int purpose = A.pinFor;
    if (purpose == PIN_NEW1) { memcpy(A.pinFirst, A.pin, 5); pin_open(PIN_NEW2); return; }
    if (purpose == PIN_NEW2) {
        if (strcmp(A.pinFirst, A.pin)) { toast("Hai lần nhập không khớp · nhập lại mã PIN mới"); pin_open(PIN_NEW1); return; }
        Kids_setPin(A.pin); A.pinFor = PIN_NONE;
        if (A.pinThenEnable) { A.pinThenEnable = false; K.enabled = true; A.settingsUnlocked = true; Kids_changed(); kids_apply(); toast("Đã bật Chế độ trẻ em"); }
        else toast("Đã lưu mã PIN mới");
        return;
    }
    if (!Kids_checkPin(A.pin)) { A.pinErrUntil = SDL_GetTicks() + 1500; memcpy(A.pin, "0000", 5); A.pinPos = 0; return; }
    A.pinFor = PIN_NONE;
    switch (purpose) {
        case PIN_SETTINGS: A.settingsUnlocked = true; A.screen = SC_SETTINGS; A.keyPage = false; A.custPage = false; A.helpPage = false; A.capture = -1; icon_state(); break;
        case PIN_QUIT: A.quit = true; break;
        case PIN_EXTEND: Kids_grantExtra(15); A.kidsLock = 0; kids_resume(); toast("Đã cho xem thêm 15 phút"); break;
        case PIN_HOURS: Kids_waiveHoursToday(); A.kidsLock = 0; kids_resume(); toast("Hôm nay được xem ngoài khung giờ"); break;
    }
}
static void pin_key(Key k) {
    char *d = &A.pin[A.pinPos];
    if (k == K_UP) *d = *d == '9' ? '0' : *d + 1;
    else if (k == K_DOWN) *d = *d == '0' ? '9' : *d - 1;
    else if (k == K_LEFT && A.pinPos > 0) A.pinPos--;
    else if (k == K_RIGHT && A.pinPos < 3) A.pinPos++;
    else if (k == K_X) { memcpy(A.pin, "0000", 5); A.pinPos = 0; }
    else if (k == K_A || k == K_START) { if (A.pinPos < 3 && k == K_A) A.pinPos++; else pin_submit(); }
    else if (k == K_B) { A.pinFor = PIN_NONE; A.pinThenEnable = false; }
}
static void kids_build_pick(void) {
    VideoList_clear(&A.kidsPick);
    const VideoList *srcs[2] = {Store_channels(), Store_history()};
    VideoItem cur = A.cur;
    for (int s = -1; s < 2; s++) {
        int n = s < 0 ? (A.hasCur ? 1 : 0) : srcs[s]->count;
        for (int i = 0; i < n; i++) {
            const VideoItem *v = s < 0 ? &cur : &srcs[s]->items[i];
            const char *name = s == 0 ? v->title : v->channel;
            if (!v->channel_id[0] || Kids_approved(v->channel_id)) continue;
            bool dup = false;
            for (int j = 0; j < A.kidsPick.count; j++) if (!strcmp(A.kidsPick.items[j].channel_id, v->channel_id)) dup = true;
            if (dup) continue;
            VideoItem c; memset(&c, 0, sizeof(c));
            snprintf(c.id, sizeof(c.id), "c%d", A.kidsPick.count);     /* unique key for the list */
            snprintf(c.channel_id, sizeof(c.channel_id), "%s", v->channel_id);
            snprintf(c.channel, sizeof(c.channel), "%s", name);
            snprintf(c.title, sizeof(c.title), "%s", s == 0 ? T("Kênh đang theo dõi") : s < 0 ? T("Kênh của video đang phát") : T("Đã xem gần đây"));
            VideoList_add(&A.kidsPick, &c);
        }
    }
}
static void kids_change(int row, int dir) {
    switch (row) {
        case KR_ON:
            if (!K.enabled) {
                if (!Kids_hasPin()) { A.pinThenEnable = true; pin_open(PIN_NEW1); toast("Đặt mã PIN phụ huynh (4 số) trước"); return; }
                K.enabled = true; A.settingsUnlocked = true; toast("Đã bật Chế độ trẻ em");
            } else { K.enabled = false; A.kidsLock = 0; A.kidsBreak = false; toast("Đã tắt Chế độ trẻ em"); }
            Kids_changed(); kids_apply(); return;
        case KR_LIMIT: K.daily_min += dir * 15; if (K.daily_min < 0) K.daily_min = 480; if (K.daily_min > 480) K.daily_min = 0; break;
        case KR_FROM: K.from_h = (K.from_h + dir + 24) % 24; break;
        case KR_TO: K.to_h += dir; if (K.to_h < 1) K.to_h = 24; if (K.to_h > 24) K.to_h = 1; break;
        case KR_BREAK: { int i = 0; while (i < 5 && BREAKS[i] != K.break_min) i++; i = (i + 6 + dir) % 6; K.break_min = BREAKS[i]; Kids_breakDone(); break; }
        case KR_ONLY:
            K.approved_only = !K.approved_only;
            if (K.approved_only && !K.napproved) toast("Chưa có kênh nào được duyệt · thêm kênh ở mục bên dưới");
            Kids_changed(); kids_apply(); return;
        default: return;
    }
    Kids_changed();
}
static void kids_key(Key k) {
    Uint32 now = SDL_GetTicks();
    if (A.kidsPage == 0) {
        if (k == K_UP && A.kidsSel > 0) A.kidsSel--;
        else if (k == K_DOWN && A.kidsSel < KR_COUNT - 1) A.kidsSel++;
        else if ((k == K_LEFT || k == K_RIGHT) && A.kidsSel >= KR_LIMIT && A.kidsSel <= KR_BREAK) kids_change(A.kidsSel, k == K_RIGHT ? 1 : -1);
        else if (k == K_A) {
            switch (A.kidsSel) {
                case KR_ON: case KR_ONLY: kids_change(A.kidsSel, 1); break;
                case KR_PIN: A.pinThenEnable = false; pin_open(PIN_NEW1); break;
                case KR_LIMIT: case KR_FROM: case KR_TO: case KR_BREAK: kids_change(A.kidsSel, 1); break;
                case KR_CHANNELS: A.kidsPage = 1; A.kidsListSel = 0; break;
                case KR_WORDS: A.kidsPage = 3; A.kidsListSel = 0; break;
                case KR_REPORT: A.kidsPage = 4; A.kidsListSel = 0; break;
                case KR_EXTRA: if (!K.enabled) toast("Chế độ trẻ em đang tắt"); else { Kids_grantExtra(15); A.kidsLock = 0; toast("Hôm nay được xem thêm 15 phút"); } break;
            }
        } else if (k == K_B) { A.screen = SC_SETTINGS; }
        return;
    }
    int count = A.kidsPage == 1 ? K.napproved : A.kidsPage == 2 ? A.kidsPick.count : A.kidsPage == 3 ? K.nwords : K.nlog;
    if (k == K_UP && A.kidsListSel > 0) A.kidsListSel--;
    else if (k == K_DOWN && A.kidsListSel + 1 < count) A.kidsListSel++;
    else if (k == K_B) { A.kidsPage = A.kidsPage == 2 ? 1 : 0; A.kidsListSel = 0; }
    else if (A.kidsPage == 1) {
        if (k == K_Y) { kids_build_pick(); A.kidsPage = 2; A.kidsListSel = 0; if (!A.kidsPick.count) toast("Chưa có kênh nào để chọn · hãy xem hoặc theo dõi kênh trước"); }
        else if (k == K_X && count) { Kids_removeApproved(A.kidsListSel); if (A.kidsListSel >= K.napproved && A.kidsListSel) A.kidsListSel--; kids_apply(); toast("Đã bỏ duyệt kênh"); }
    } else if (A.kidsPage == 2) {
        if (k == K_A && count) {
            VideoItem *c = &A.kidsPick.items[A.kidsListSel];
            if (Kids_toggleApproved(c->channel_id, c->channel)) toast("Đã duyệt kênh %s", c->channel);
            memmove(&A.kidsPick.items[A.kidsListSel], &A.kidsPick.items[A.kidsListSel + 1], sizeof(VideoItem) * (A.kidsPick.count - A.kidsListSel - 1));
            A.kidsPick.count--; if (A.kidsListSel >= A.kidsPick.count && A.kidsListSel) A.kidsListSel--;
            kids_apply();
        }
    } else if (A.kidsPage == 3) {
        if (k == K_Y) { A.wordEntry = true; A.raw[0] = 0; A.rawLiteral = false; open_search(); }
        else if (k == K_X && count) { Kids_removeWord(A.kidsListSel); if (A.kidsListSel >= K.nwords && A.kidsListSel) A.kidsListSel--; toast("Đã xóa từ khóa"); }
    } else if (A.kidsPage == 4) {
        if (k == K_X) {
            if (A.kidsConfirm && now < A.kidsConfirmUntil) { Kids_clearReport(); A.kidsConfirm = false; A.kidsListSel = 0; toast("Đã xóa danh sách video đã xem"); }
            else { A.kidsConfirm = true; A.kidsConfirmUntil = now + 3000; toast("Bấm X lần nữa để xóa danh sách video đã xem"); }
        }
    }
}
static void kids_tick(void) {
    if (!K.enabled) { A.kidsLock = 0; A.kidsBreak = false; return; }
    Uint32 now = SDL_GetTicks();
    if (now - A.kidsTickAt < 1000) return;
    A.kidsTickAt = now;
    PlayerStatus ks; Player_status(&ks);
    if (A.hasCur && ks.state == PS_PLAYING) Kids_tick(&A.cur);
    int r = Kids_lockReason();
    if (r && !A.kidsLock) {
        A.kidsLock = r; A.quick = false;
        Log_msg("kids: locked (%s)", r == 1 ? "daily time used up" : "outside the allowed hours");
        if (A.hidden) Player_close(); else if (A.hasCur && (ks.state == PS_PLAYING || ks.state == PS_BUFFERING)) Player_setPaused(true);
    } else if (!r && A.kidsLock) A.kidsLock = 0;
    if (!A.hidden && !A.kidsBreak && !A.kidsLock && !A.screenOff && ks.state == PS_PLAYING && Kids_breakDue()) {
        A.kidsBreak = true; A.breakUntil = now + 60000; Player_setPaused(true);
        Log_msg("kids: eye break");
    }
}
static void kids_overlay_key(Key k) {
    if (A.kidsBreak) {
        if (k == K_A && SDL_GetTicks() >= A.breakUntil) { A.kidsBreak = false; Kids_breakDone(); kids_resume(); }
        return;
    }
    if (A.kidsLock && k == K_A) pin_open(A.kidsLock == 1 ? PIN_EXTEND : PIN_HOURS);
}
static void fmt_minutes(int secs, char *out, size_t n) {
    int m = secs / 60;
    if (m >= 60) snprintf(out, n, T("%d giờ %02d phút"), m / 60, m % 60); else snprintf(out, n, T("%d phút"), m);
}
static void kids_row_text(int row, char *label, size_t ln, char *value, size_t vn, char *note, size_t nn) {
    char a[48], b[48];
    switch (row) {
        case KR_ON: snprintf(label, ln, "%s", T("Chế độ trẻ em")); snprintf(value, vn, "%s", K.enabled ? T("Bật") : T("Tắt"));
            snprintf(note, nn, "%s", T("Lọc nội dung (Chế độ hạn chế của YouTube), trang chủ cho bé, cần mã PIN để vào Cài đặt và thoát app")); break;
        case KR_PIN: snprintf(label, ln, "%s", T("Mã PIN phụ huynh")); snprintf(value, vn, "%s", Kids_hasPin() ? T("Đổi") : T("Đặt"));
            snprintf(note, nn, "%s", T("4 chữ số · dùng để mở Cài đặt, thoát app, cho xem thêm giờ")); break;
        case KR_LIMIT:
            snprintf(label, ln, "%s", T("Giới hạn mỗi ngày"));
            if (K.daily_min) { fmt_minutes(K.daily_min * 60, value, vn); } else snprintf(value, vn, "%s", T("Không giới hạn"));
            fmt_minutes(Kids_usedToday(), a, sizeof(a));
            if (K.daily_min) { fmt_minutes(Kids_leftToday(), b, sizeof(b)); snprintf(note, nn, T("Hôm nay đã xem %s · còn %s · Trái/Phải đổi 15 phút"), a, b); }
            else snprintf(note, nn, T("Hôm nay đã xem %s · Trái/Phải đổi 15 phút"), a);
            break;
        case KR_FROM: snprintf(label, ln, "%s", T("Được xem từ")); if (K.from_h == K.to_h || (K.from_h == 0 && K.to_h == 24)) snprintf(value, vn, "%s", T("Cả ngày")); else snprintf(value, vn, T("%d giờ"), K.from_h);
            snprintf(note, nn, "%s", K.from_h == K.to_h || (K.from_h == 0 && K.to_h == 24) ? T("Xem được cả ngày (từ = đến)") : T("Ngoài khung giờ này app khóa xem, cần mã PIN")); break;
        case KR_TO: snprintf(label, ln, "%s", T("Đến")); snprintf(value, vn, T("%d giờ"), K.to_h);
            snprintf(note, nn, "%s", T("Ví dụ 7 giờ đến 21 giờ · đặt 0 đến 24 để không giới hạn giờ · cần đồng hồ máy đúng giờ")); break;
        case KR_BREAK: snprintf(label, ln, "%s", T("Nhắc nghỉ mắt")); if (K.break_min) snprintf(value, vn, T("%d phút"), K.break_min); else snprintf(value, vn, "%s", T("Tắt"));
            snprintf(note, nn, "%s", T("Xem liền chừng ấy phút thì tạm dừng 1 phút cho bé nghỉ mắt")); break;
        case KR_ONLY: snprintf(label, ln, "%s", T("Chỉ xem kênh đã duyệt")); snprintf(value, vn, "%s", K.approved_only ? T("Bật") : T("Tắt"));
            snprintf(note, nn, "%s", T("Bật: bé chỉ thấy video của các kênh phụ huynh đã duyệt (an toàn nhất)")); break;
        case KR_CHANNELS: snprintf(label, ln, "%s", T("Kênh đã duyệt")); snprintf(value, vn, T("%d kênh"), K.napproved);
            snprintf(note, nn, "%s", T("A mở danh sách · Y thêm từ kênh đang theo dõi / đã xem · X bỏ duyệt")); break;
        case KR_WORDS: snprintf(label, ln, "%s", T("Từ khóa cấm")); snprintf(value, vn, T("%d từ"), K.nwords);
            snprintf(note, nn, "%s", T("Video có tiêu đề / tên kênh chứa từ này bị ẩn, tìm từ này bị chặn (không phân biệt dấu)")); break;
        case KR_REPORT: snprintf(label, ln, "%s", T("Báo cáo xem của bé")); fmt_minutes(Kids_usedToday(), value, vn);
            snprintf(note, nn, "%s", T("Thời gian xem từng ngày và các video đã xem")); break;
        case KR_EXTRA: snprintf(label, ln, "%s", T("Cho xem thêm 15 phút hôm nay")); snprintf(value, vn, "%s", "A");
            snprintf(note, nn, T("Đã cho thêm hôm nay: %d phút"), Kids_extraToday()); break;
    }
}
static void draw_kids(void) {
    D_rect(0, 0, SCREEN_W, SCREEN_H, C_BG);
    const char *titles[5] = {"Chế độ trẻ em", "Kênh đã duyệt", "Chọn kênh để duyệt", "Từ khóa cấm", "Báo cáo xem của bé"};
    D_text(F_XBOLD, 34, titles[A.kidsPage], 24, 16, C_INK, 0, AL_LEFT);
    status_min = 24 + D_textW(F_XBOLD, 34, T(titles[A.kidsPage])) + 30;
    draw_stripes(76);
    if (A.kidsPage == 0) {
        const char *k[2] = {KN(K_B), KN(K_A)}, *t[2] = {"Về", "Chọn"};
        header_hints(SCREEN_R, k, t, 2);
        int rowh = 56, top = 96, vis = 10;
        float target = A.kidsSel > vis - 3 ? (A.kidsSel - (vis - 3)) * rowh : 0;
        A.kidsScroll += (target - A.kidsScroll) * 0.35f;
        SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, top - 6, SCREEN_W, vis * rowh + 6});
        for (int i = 0; i < KR_COUNT; i++) {
            int y = top + i * rowh - (int)A.kidsScroll;
            if (y < top - rowh || y > top + vis * rowh) continue;
            char label[160], value[96], note[300]; kids_row_text(i, label, sizeof(label), value, sizeof(value), note, sizeof(note));
            bool on = i == A.kidsSel;
            if (on) D_round(27, y + 3, 640, 48, 10, C_BLACK);
            D_round(24, y, 640, 48, 10, on ? C_INK : C_SURFACE);
            D_text(F_SEMI, 20, label, 42, y + 12, on ? C_DARK : C_INK, 400, AL_LEFT);
            int vw = D_textW(F_BOLD, 18, value) + 24;
            D_round(648 - vw, y + 8, vw, 32, 8, on ? C_MUSTARD : C_RAISED);
            D_text(F_BOLD, 18, value, 648 - vw / 2, y + 13, on ? C_DARK : C_INK, 0, AL_CENTER);
        }
        SDL_RenderSetClipRect(A.ren, NULL);
        char label[160], value[96], note[300]; kids_row_text(A.kidsSel, label, sizeof(label), value, sizeof(value), note, sizeof(note));
        D_shadow(688, 96, SCREEN_W - 712, 330, 14, 6); D_round(688, 96, SCREEN_W - 712, 330, 14, C_SURFACE); D_roundRing(688, 96, SCREEN_W - 712, 330, 14, 2, C_BLACK);
        D_icon("users", 708, 116, 30, C_MUSTARD);
        D_textBox(F_BOLD, 22, label, 708, 156, SCREEN_W - 752, 2, 28, C_INK);
        D_text(F_PIXEL, 30, value, 708, 214, C_MUSTARD, SCREEN_W - 752, AL_LEFT);
        D_textBox(F_REG, 17, note, 708, 258, SCREEN_W - 752, 6, 24, C_MUTED);
        D_textBox(F_REG, 16, A.kidsSel >= KR_LIMIT && A.kidsSel <= KR_BREAK ? "Trái / Phải để đổi giá trị" : "A để thực hiện", 708, 440, SCREEN_W - 734, 2, 22, C_DIM);
        draw_nav(4, -1);
        return;
    }
    /* list pages */
    const char *keys[3]; const char *texts[3]; int nk = 0;
    keys[nk] = KN(K_B); texts[nk++] = "Về";
    if (A.kidsPage == 1) { keys[nk] = KN(K_Y); texts[nk++] = "Thêm kênh"; keys[nk] = KN(K_X); texts[nk++] = "Bỏ duyệt"; }
    else if (A.kidsPage == 2) { keys[nk] = KN(K_A); texts[nk++] = "Duyệt kênh"; }
    else if (A.kidsPage == 3) { keys[nk] = KN(K_Y); texts[nk++] = "Thêm từ"; keys[nk] = KN(K_X); texts[nk++] = "Xóa"; }
    else { keys[nk] = KN(K_X); texts[nk++] = "Xóa danh sách"; }
    header_hints(SCREEN_R, keys, texts, nk);
    int top = 96, rowh = 62;
    if (A.kidsPage == 4) {
        /* the last 7 days as bars */
        int maxs = 60 * 60; for (int i = 0; i < K.ndays && i < 7; i++) if (K.days[i].secs > maxs) maxs = K.days[i].secs;
        for (int i = 0; i < 7; i++) {
            int x = 24 + i * 140, h = i < K.ndays ? 90 * K.days[i].secs / maxs : 0;
            D_round(x, top, 128, 128, 10, C_SURFACE);
            if (h > 0) D_round(x + 44, top + 100 - h, 40, h, 6, i == 0 ? C_MUSTARD : C_TOMATO);
            char m[32]; if (i < K.ndays) fmt_minutes(K.days[i].secs, m, sizeof(m)); else snprintf(m, sizeof(m), "-");
            D_text(F_MED, 14, i < K.ndays ? K.days[i].day + 5 : "", x + 64, top + 102, C_MUTED, 120, AL_CENTER);
            D_text(F_BOLD, 15, m, x + 64, top + 4, C_INK, 120, AL_CENTER);
        }
        top += 142;
    }
    int count = A.kidsPage == 1 ? K.napproved : A.kidsPage == 2 ? A.kidsPick.count : A.kidsPage == 3 ? K.nwords : K.nlog;
    int vis = (690 - top) / rowh;
    float target = A.kidsListSel > vis - 2 ? (A.kidsListSel - (vis - 2)) * rowh : 0;
    A.kidsScroll += (target - A.kidsScroll) * 0.35f;
    if (!count) {
        const char *empty = A.kidsPage == 1 ? "Chưa duyệt kênh nào · bấm Y để thêm" : A.kidsPage == 2 ? "Chưa có kênh để chọn · hãy xem hoặc theo dõi vài kênh trước" :
                            A.kidsPage == 3 ? "Chưa có từ khóa cấm · bấm Y để thêm" : "Chưa có video nào được xem ở Chế độ trẻ em";
        D_text(F_BOLD, 22, empty, SCREEN_W / 2, top + 120, C_MUTED, 900, AL_CENTER);
    }
    SDL_RenderSetClipRect(A.ren, &(SDL_Rect){0, top - 4, SCREEN_W, 690 - top + 4});
    for (int i = 0; i < count; i++) {
        int y = top + i * rowh - (int)A.kidsScroll;
        if (y < top - rowh || y > 690) continue;
        bool on = i == A.kidsListSel;
        if (on) D_round(27, y + 3, SCREEN_W - 48, 54, 10, C_BLACK);
        D_round(24, y, SCREEN_W - 48, 54, 10, on ? C_INK : C_SURFACE);
        char l1[300], l2[200];
        if (A.kidsPage == 1) { snprintf(l1, sizeof(l1), "%s", K.approved[i].name); snprintf(l2, sizeof(l2), "%s", K.approved[i].id); }
        else if (A.kidsPage == 2) { snprintf(l1, sizeof(l1), "%s", A.kidsPick.items[i].channel); snprintf(l2, sizeof(l2), "%s", A.kidsPick.items[i].title); }
        else if (A.kidsPage == 3) { snprintf(l1, sizeof(l1), "%s", K.words[i]); l2[0] = 0; }
        else { char m[32]; fmt_minutes(K.log[i].secs, m, sizeof(m)); snprintf(l1, sizeof(l1), "%s", K.log[i].title); snprintf(l2, sizeof(l2), "%s %s · %s · %s", K.log[i].day + 5, K.log[i].at, K.log[i].channel, m); }
        D_text(F_SEMI, 20, l1, 44, y + (l2[0] ? 6 : 15), on ? C_DARK : C_INK, SCREEN_W - 94, AL_LEFT);
        if (l2[0]) D_text(F_REG, 15, l2, 44, y + 32, on ? C_LINE : C_MUTED, SCREEN_W - 94, AL_LEFT);
    }
    SDL_RenderSetClipRect(A.ren, NULL);
    draw_nav(4, -1);
}
static void draw_pin(void) {
    if (!A.pinFor) return;
    D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 200));
    int w = 560, x = (SCREEN_W - w) / 2, y = 170, h = 420;
    D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
    const char *title = A.pinFor == PIN_NEW1 ? "Đặt mã PIN phụ huynh" : A.pinFor == PIN_NEW2 ? "Nhập lại mã PIN mới" :
                        A.pinFor == PIN_SETTINGS ? "Mã PIN để mở Cài đặt" : A.pinFor == PIN_QUIT ? "Mã PIN để thoát app" :
                        A.pinFor == PIN_EXTEND ? "Mã PIN để xem thêm 15 phút" : "Mã PIN để xem ngoài giờ hôm nay";
    D_icon("users", x + 28, y + 26, 30, C_MUSTARD);
    D_text(F_XBOLD, 26, title, x + 70, y + 24, C_INK, w - 100, AL_LEFT);
    D_text(F_REG, 17, "Dành cho phụ huynh", x + 70, y + 60, C_MUTED, 0, AL_LEFT);
    for (int i = 0; i < 4; i++) {
        int bx = x + 70 + i * 110, by = y + 120;
        bool on = i == A.pinPos;
        D_round(bx, by, 90, 120, 14, on ? C_INK : C_RAISED);
        if (on) D_roundRing(bx - 5, by - 5, 100, 130, 17, 4, C_MUSTARD);
        char d[4] = {A.pin[i], 0};
        bool show = A.pinFor == PIN_NEW1 || A.pinFor == PIN_NEW2 || on;
        D_text(F_PIXEL, 72, show ? d : "*", bx + 45, by + 18, on ? C_DARK : C_INK, 0, AL_CENTER);
        if (on) { D_tri(bx + 35, by - 14, bx + 55, by - 14, bx + 45, by - 26, C_MUSTARD); D_tri(bx + 35, by + 134, bx + 55, by + 134, bx + 45, by + 146, C_MUSTARD); }
    }
    if (SDL_GetTicks() < A.pinErrUntil) D_text(F_BOLD, 20, "Sai mã PIN", x + w / 2, y + 286, C_TOMATO, 0, AL_CENTER);
    D_textBox(F_MED, 17, "Lên/Xuống đổi số · Trái/Phải chuyển ô · A xác nhận · X nhập lại · B hủy", x + 28, y + h - 64, w - 56, 2, 24, C_MUTED);
}
static void draw_kids_lock(void) {
    if (!K.enabled || (!A.kidsLock && !A.kidsBreak) || parent_mode()) return;
    D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 235));
    int w = 680, x = (SCREEN_W - w) / 2, y = 170, h = 420;
    D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
    D_icon("clock", x + w / 2 - 30, y + 34, 60, C_MUSTARD);
    if (A.kidsBreak) {
        Uint32 now = SDL_GetTicks(); int left = now < A.breakUntil ? (int)((A.breakUntil - now + 999) / 1000) : 0;
        D_text(F_XBOLD, 32, "Nghỉ mắt một chút nhé!", x + w / 2, y + 120, C_INK, w - 60, AL_CENTER);
        D_textBox(F_REG, 20, "Nhìn ra xa, chớp mắt vài lần và vươn vai. Video sẽ chờ bé.", x + 50, y + 180, w - 100, 2, 28, C_MUTED);
        char c[48]; if (left) snprintf(c, sizeof(c), T("Còn %d giây"), left); else snprintf(c, sizeof(c), "%s", T("A để xem tiếp"));
        D_text(F_PIXEL, 44, c, x + w / 2, y + 270, left ? C_MUSTARD : C_INK, 0, AL_CENTER);
        return;
    }
    D_text(F_XBOLD, 32, A.kidsLock == 1 ? "Hết giờ xem hôm nay rồi!" : "Bây giờ chưa phải giờ xem", x + w / 2, y + 120, C_INK, w - 60, AL_CENTER);
    char note[200];
    if (A.kidsLock == 1) { char m[32]; fmt_minutes(Kids_usedToday(), m, sizeof(m)); snprintf(note, sizeof(note), T("Hôm nay bé đã xem %s. Hẹn gặp lại ngày mai nhé!"), m); }
    else snprintf(note, sizeof(note), T("Bé được xem từ %d giờ đến %d giờ. Hẹn gặp lại sau nhé!"), K.from_h, K.to_h);
    D_textBox(F_REG, 20, note, x + 50, y + 180, w - 100, 2, 28, C_MUTED);
    char hint[120]; snprintf(hint, sizeof(hint), T("Phụ huynh: %s nhập mã PIN để %s"), KN(K_A), A.kidsLock == 1 ? T("cho xem thêm 15 phút") : T("cho xem hôm nay"));
    D_text(F_MED, 18, hint, x + w / 2, y + h - 60, C_DIM, w - 40, AL_CENTER);
}

static void draw_sleep(void) {
    if (!A.sleepMode || !A.sleepAt || A.screenOff) return;
    Sint32 left = (Sint32)(A.sleepAt - SDL_GetTicks());
    if (left >= 60000) return;
    char b[120]; snprintf(b, sizeof(b), T("Sắp tắt sau %d giây · A: thêm 15 phút"), left > 0 ? (left + 999) / 1000 : 0);
    int w = D_textW(F_SEMI, 20, b) + 44, y = 24;
    D_round(SCREEN_CX - w / 2 + 6, y + 6, w, 50, 12, C_BLACK); D_round(SCREEN_CX - w / 2, y, w, 50, 12, C_MUSTARD);
    D_text(F_SEMI, 20, b, SCREEN_CX, y + 25 - D_fontHeight(F_SEMI, 20) / 2, C_DARK, w - 30, AL_CENTER);
}
#include "qrcodegen.h"
/* Google sign-in: the code to type on google.com/device, and a QR code that opens it already filled in */
static void draw_lounge(void) {
    if (!A.loungePanel) return;
    A.loungeState = Lounge_code(A.loungeCode, sizeof(A.loungeCode), A.loungeMsg, sizeof(A.loungeMsg));
    D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 200));
    int w = 820, h = 470, x = (SCREEN_W - w) / 2, y = 130;
    D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
    D_icon("play", x + 30, y + 28, 32, C_MUSTARD);
    D_text(F_XBOLD, 28, "Điều khiển bằng điện thoại", x + 74, y + 26, C_INK, 0, AL_LEFT);
    if (A.loungeState == 1) {
        D_text(F_SEMI, 18, "Mã ghép nối TV", x + w / 2, y + 92, C_MUTED, 0, AL_CENTER);
        D_round(x + 110, y + 122, w - 220, 92, 14, C_BG);
        D_text(F_PIXEL, 76, A.loungeCode, x + w / 2, y + 128, C_MUSTARD, 0, AL_CENTER);
    } else if (A.loungeState < 0) {
        D_textBox(F_SEMI, 20, A.loungeMsg, x + 40, y + 110, w - 80, 3, 28, C_TOMATO);
    } else D_text(F_SEMI, 22, "Đang lấy mã…", x + w / 2, y + 150, C_MUTED, 0, AL_CENTER);
    D_textBox(F_REG, 18, "Android: app YouTube › ảnh đại diện › Cài đặt › Xem trên TV › Liên kết bằng mã TV. iPhone: bấm nút truyền (cast) ở đầu app › Liên kết bằng mã TV (Add a device). Nhập mã này, rồi chọn “NXT Retro Tube”. Lần sau chỉ cần bấm nút truyền.",
              x + 40, y + 236, w - 80, 5, 26, C_INK);
    char who[64]; int nr = Lounge_remotes(who, sizeof(who));
    char st[160]; if (nr) snprintf(st, sizeof(st), T("Đã kết nối: %s"), who[0] ? who : T("điện thoại")); else snprintf(st, sizeof(st), "%s", T("Chưa có điện thoại nào kết nối"));
    D_text(F_BOLD, 18, st, x + 40, y + 382, nr ? C_MUSTARD : C_DIM, w - 80, AL_LEFT);
    int hx = x + 40;
    hx += D_hint(hx, y + h - 50, KN(K_A), "Mã mới") + 20;
    hx += D_hint(hx, y + h - 50, KN(K_X), "Tắt tính năng") + 20;
    D_hint(hx, y + h - 50, KN(K_B), "Đóng");
}
static void draw_login(void) {
    if (!A.loginPanel) return;
    D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 200));
    int w = 820, h = 470, x = (SCREEN_W - w) / 2, y = 130;
    D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
    D_icon("users", x + 30, y + 28, 32, C_MUSTARD);
    D_text(F_XBOLD, 28, "Đăng nhập Google", x + 74, y + 26, C_INK, 0, AL_LEFT);
    if (A.loginState == ACC_SHOW && A.loginCode[0]) {
        /* QR (left) */
        char link[300]; snprintf(link, sizeof(link), "%s?user_code=%s", A.loginUrl, A.loginCode);
        static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(10)], tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
        int qs = 250, qx = x + 34, qy = y + 96;
        D_round(qx - 12, qy - 12, qs + 24, qs + 24, 12, RGBA(255, 255, 255, 255));
        if (qrcodegen_encodeText(link, tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 10, qrcodegen_Mask_AUTO, true)) {
            int n = qrcodegen_getSize(qr), m = qs / n, off = (qs - m * n) / 2;
            for (int r = 0; r < n; r++) for (int c = 0; c < n; c++)
                if (qrcodegen_getModule(qr, c, r)) D_rect(qx + off + c * m, qy + off + r * m, m, m, RGBA(0, 0, 0, 255));
        }
        D_text(F_REG, 16, "Quét bằng điện thoại", qx + qs / 2, qy + qs + 20, C_MUTED, 0, AL_CENTER);
        /* steps (right) */
        int tx = x + 330, tw = w - 360;
        D_text(F_MED, 19, "1. Trên điện thoại, mở", tx, y + 96, C_MUTED, tw, AL_LEFT);
        const char *shown = strstr(A.loginUrl, "://") ? strstr(A.loginUrl, "://") + 3 : A.loginUrl;
        D_text(F_BOLD, 26, shown, tx + 20, y + 124, C_INK, tw - 20, AL_LEFT);
        D_text(F_MED, 19, "2. Nhập mã này:", tx, y + 176, C_MUTED, tw, AL_LEFT);
        D_round(tx + 20, y + 206, tw - 40, 76, 12, C_BAR); D_roundRing(tx + 20, y + 206, tw - 40, 76, 12, 3, C_MUSTARD);
        D_text(F_PIXEL, 56, A.loginCode, tx + tw / 2, y + 214, C_MUSTARD, tw - 60, AL_CENTER);
        D_text(F_MED, 19, "3. Chọn tài khoản rồi bấm Cho phép", tx, y + 300, C_MUTED, tw, AL_LEFT);
        char left[64]; int sec = A.loginSecs < 0 ? 0 : A.loginSecs;
        snprintf(left, sizeof(left), T("Mã còn hiệu lực %d:%02d"), sec / 60, sec % 60);
        D_text(F_REG, 17, left, tx, y + 340, C_DIM, tw, AL_LEFT);
    } else {
        if (A.loginState != ACC_ERROR) D_spinner(x + w / 2, y + 220, 22, C_MUSTARD);
        D_textBox(F_SEMI, 22, A.loginMsg[0] ? A.loginMsg : T("Đang lấy mã đăng nhập…"), x + 40, y + (A.loginState == ACC_ERROR ? 170 : 270), w - 80, 3, 30, A.loginState == ACC_ERROR ? C_TOMATO : C_INK);
    }
    if (A.loginState == ACC_SHOW) D_textBox(F_REG, 17, A.loginMsg, x + 30, y + h - 76, w - 60, 1, 22, C_MUTED);
    int hx = x + 30;
    if (A.loginState == ACC_ERROR) hx += D_hint(hx, y + h - 46, KN(K_A), "Thử lại") + 20;
    D_hint(hx, y + h - 46, KN(K_B), "Hủy");
    D_text(F_REG, 15, "Chỉ dùng mã đăng nhập YouTube · không cần mật khẩu trên máy", x + w - 30, y + h - 40, C_DIM, w - 300, AL_RIGHT);
}
static void draw_overlays(void) {
    draw_kids_lock();
    draw_login();
    draw_lounge();
    draw_sleep();
    draw_about();
    draw_quick();
    draw_pin();
    draw_volume();
    if (A.toast[0] && SDL_GetTicks() < A.toastUntil) {
        int w = D_textW(F_SEMI, 20, A.toast) + 44; if (w > SCREEN_W - 64) w = SCREEN_W - 64;
        int y = A.screen == SC_FULL ? 600 : 540;
        D_round(SCREEN_CX - w / 2 + 6, y + 6, w, 50, 12, C_BLACK); D_round(SCREEN_CX - w / 2, y, w, 50, 12, C_INK);
        D_text(F_SEMI, 20, A.toast, SCREEN_CX, y + 25 - D_fontHeight(F_SEMI, 20) / 2, C_DARK, w - 30, AL_CENTER);
    }
    if (A.dialog) {
        D_rect(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 7, 12, 190));
        int w = 660, x = (SCREEN_W - w) / 2, y = 214, h = 340;
        D_round(x + 10, y + 10, w, h, 18, C_BLACK); D_round(x, y, w, h, 18, C_SURFACE); D_roundRing(x, y, w, h, 18, 3, C_BLACK);
        D_text(F_XBOLD, 28, "Đang phát video · thoát NXT Retro Tube?", x + 30, y + 28, C_INK, w - 60, AL_LEFT);
        const char *t[2] = {"Nghe nền (chỉ tiếng)", "Thoát hẳn ứng dụng"}, *n[2] = {"Thoát ra ngoài, tiếng vẫn phát · tắt hình để tiết kiệm pin", "Dừng video và đóng hoàn toàn NXT Retro Tube"};
        for (int i = 0; i < 2; i++) {
            int ry = y + 86 + i * 96; bool on = i == A.dialogSel;
            D_round(x + 30, ry, w - 60, 82, 12, on ? C_INK : C_RAISED);
            if (on) D_roundRing(x + 25, ry - 5, w - 50, 92, 15, 4, C_MUSTARD);
            D_text(F_BOLD, 24, t[i], x + 50, ry + 12, on ? C_DARK : C_INK, w - 100, AL_LEFT);
            D_text(F_REG, 18, n[i], x + 50, ry + 46, on ? C_LINE : C_MUTED, w - 100, AL_LEFT);
        }
        char hint[160]; snprintf(hint, sizeof(hint), T("%s Chọn · %s Thoát hẳn · %s Ở lại"), KN(K_A), KN(K_B), KN(K_START));
        D_text(F_MED, 18, hint, x + 30, y + h - 44, C_MUTED, 0, AL_LEFT);
    }
}

/* ---------- main loop ---------- */
static Key map_phys(int phys) {
    if (phys == 8) return K_MENU;          /* TrimUI logo */
    if (phys == 15) return K_HOME;         /* side Home (Brick Pro) */
    if (phys == 14) return K_VOLUP;
    if (phys == 13) return K_VOLDN;
    for (int i = 0; i < KM_COUNT; i++) if (S.keymap[i] == phys) return KM_KEYS[i];
    return K_NONE;
}
static Key map_key(SDL_Keycode k) {
    switch (k) {
        case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN; case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT;
        case SDLK_z: case SDLK_RETURN: return K_A; case SDLK_x: case SDLK_BACKSPACE: return K_B; case SDLK_a: return K_X; case SDLK_s: return K_Y;
        case SDLK_q: return K_L1; case SDLK_w: return K_R1; case SDLK_1: return K_L2; case SDLK_2: return K_R2;
        case SDLK_SPACE: return K_START; case SDLK_TAB: return K_SELECT; case SDLK_ESCAPE: return K_MENU;
        case SDLK_VOLUMEUP: case SDLK_EQUALS: return K_VOLUP; case SDLK_VOLUMEDOWN: case SDLK_MINUS: return K_VOLDN;
        case SDLK_HOME: case SDLK_h: return K_HOME; case SDLK_POWER: case SDLK_p: return K_POWER;
        default: return K_NONE;
    }
}
static Uint32 last_input;
static void press(Key k) { if (k == K_NONE) return; last_input = SDL_GetTicks(); if (!held[k]) { held[k] = true; repeat_at[k] = SDL_GetTicks() + 320; handle_key(k); } }
static void release(Key k) { if (k != K_NONE) { if (k == K_HOME && held[k]) A.homeUpAt = SDL_GetTicks(); held[k] = false; } }
static bool trig_down[2];
static void phys_press(int phys) {
    if (A.capture >= 0 && A.screen == SC_SETTINGS && A.keyPage) { if (phys != 8 && phys != 15 && phys != 13 && phys != 14) capture_assign(phys); return; }
    press(map_phys(phys));
}
#ifdef NXT_TUBE_PW
/* MENU is the OS hotkey on muOS / Knulli (MENU + volume = brightness, ...):
 * act on it only when it is released without another button in between */
static bool menu_down, menu_used;
static void pad_cb(int phys, bool down) {
    if (phys == 8) {
        if (down) { menu_down = true; menu_used = false; return; }
        bool fire = menu_down && !menu_used; menu_down = false;
#ifdef NXT_TUBE_ROM_DARKOS
        /* R36S: no Home / logo button; the hotkey (R3) alone opens the quick panel */
        if (fire && !(A.capture >= 0 && A.screen == SC_SETTINGS && A.keyPage)) { press(K_HOME); release(K_HOME); }
#else
        if (fire && !(A.capture >= 0 && A.screen == SC_SETTINGS && A.keyPage)) { press(K_MENU); release(K_MENU); }
#endif
        return;
    }
    if (menu_down && down) menu_used = true;
    if (menu_down && (phys == 13 || phys == 14)) return;     /* MENU + volume: the OS changes brightness */
    if (down) phys_press(phys); else release(map_phys(phys));
}
static void hat_cb(int u, int d, int l, int r) {
    if (menu_down && (u || d || l || r)) menu_used = true;
#ifdef NXT_TUBE_ROM_DARKOS
    if (menu_down && (u || d || l || r)) return;     /* hotkey + D-pad: dArkOS brightness */
#endif
    if (u) press(K_UP); else release(K_UP);
    if (d) press(K_DOWN); else release(K_DOWN);
    if (l) press(K_LEFT); else release(K_LEFT);
    if (r) press(K_RIGHT); else release(K_RIGHT);
}
#endif
static void poll_input(void) {
    SDL_Event e;
#ifndef NXT_TUBE_PW
    if (osd_gate()) {
        while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) A.quit = true;
        memset(held, 0, sizeof(held)); trig_down[0] = trig_down[1] = false;
        Sys_powerPressed();                       /* drop power presses meant for the panel */
        last_input = SDL_GetTicks();
        return;
    }
#endif
#ifdef NXT_TUBE_PW
    Pad_poll(pad_cb, hat_cb);
#endif
    while (SDL_PollEvent(&e)) {
#ifdef NXT_TUBE_PW
        /* the pad (and the OS keys) come from evdev; SDL would repeat them */
        if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP || e.type == SDL_JOYHATMOTION || e.type == SDL_JOYAXISMOTION || e.type == SDL_JOYDEVICEADDED) continue;
        if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)) {
            SDL_Keycode kc = e.key.keysym.sym;
            if (kc == SDLK_VOLUMEUP || kc == SDLK_VOLUMEDOWN || kc == SDLK_POWER || kc == SDLK_HOME || kc == SDLK_AC_HOME) continue;
            if (e.type == SDL_KEYDOWN && kc == SDLK_F4 && (e.key.keysym.mod & KMOD_ALT)) { A.quit = true; continue; }   /* Knulli exit hotkey */
        }
#endif
        switch (e.type) {
            case SDL_QUIT: A.quit = true; break;
            case SDL_JOYBUTTONDOWN: phys_press(e.jbutton.button); break;
            case SDL_JOYBUTTONUP: release(map_phys(e.jbutton.button)); break;
            case SDL_JOYHATMOTION: {
                int v = e.jhat.value;
                if (v & SDL_HAT_UP) press(K_UP); else release(K_UP);
                if (v & SDL_HAT_DOWN) press(K_DOWN); else release(K_DOWN);
                if (v & SDL_HAT_LEFT) press(K_LEFT); else release(K_LEFT);
                if (v & SDL_HAT_RIGHT) press(K_RIGHT); else release(K_RIGHT);
                break;
            }
            case SDL_JOYAXISMOTION:
                if (e.jaxis.axis == 2 || e.jaxis.axis == 5) {
                    int t = e.jaxis.axis == 2 ? 0 : 1, phys = 100 + t;
                    if (e.jaxis.value > 12000 && !trig_down[t]) { trig_down[t] = true; phys_press(phys); }
                    else if (e.jaxis.value < 6000 && trig_down[t]) { trig_down[t] = false; release(map_phys(phys)); }
                }
                break;
            case SDL_KEYDOWN: if (!e.key.repeat) press(map_key(e.key.keysym.sym)); break;
            case SDL_KEYUP: release(map_key(e.key.keysym.sym)); break;
            case SDL_JOYDEVICEADDED: if (!A.joy) A.joy = SDL_JoystickOpen(e.jdevice.which); break;
        }
    }
    Uint32 now = SDL_GetTicks();
    if (A.capture >= 0 && now > A.captureUntil) { A.capture = -1; toast("Hết giờ chờ · chưa đổi phím"); }
    if (Sys_powerPressed()) handle_key(K_POWER);
    Key rep[] = {K_UP, K_DOWN, K_LEFT, K_RIGHT, K_VOLUP, K_VOLDN};
    for (unsigned i = 0; i < sizeof(rep) / sizeof(rep[0]); i++) {
        Key k = rep[i];
        if (held[k] && now >= repeat_at[k]) { repeat_at[k] = now + (k == K_VOLUP || k == K_VOLDN ? 140 : 90); handle_key(k); }
    }
}
static bool wants_prefetch(const VideoItem *v) {
    if (v->live || strlen(v->id) != 11 || Store_hasDownload(v->id)) return false;
    if (A.hasCur && !strcmp(v->id, A.cur.id) && (A.streamReady || A.resolveJob)) return false;
    return !Yt_hasStream(v->id) && !Yt_isResolving(v->id) && !Yt_deferred(v->id);
}
static void poll_usb(Uint32 now) {
    if (now < A.nextUsbPoll) return;
    A.nextUsbPoll = now + 2000;
    int card = AudioRoute_usbCard();
#ifdef NXT_TUBE_PW
    /* PipeWire publishes the DAC a moment after the kernel card appears: retry a few times */
    static int pw_retry;
    if (card != A.usbCard) pw_retry = 4;
    else if (card >= 0 && S.audio_out != 1 && !Player_usbOutput() && pw_retry > 0) {
        pw_retry--;
        if (Player_setAudioMode(S.audio_out) && Player_usbOutput()) { Sys_applyGain(); pw_retry = 0; if (!A.hidden) toast("Đã chuyển âm thanh sang DAC USB"); }
        return;
    }
#endif
    if (card != A.usbCard) {
        Log_msg("USB audio %s (card %d)", card >= 0 ? "connected" : "removed", card);
        A.usbCard = card;
        if (S.audio_out != 1) {
            Player_setAudioMode(S.audio_out); Sys_applyGain();
            if (!A.hidden) toast(card >= 0 && Player_usbOutput() ? "Đã chuyển âm thanh sang DAC USB" : "Âm thanh trở lại loa máy");
        }
    }
}
/* CPU policy every half second: saver with the screen off / in the background,
 * full speed only for 60 fps / 1080p video or when the decoder falls behind */
static void cpu_tick(Uint32 now) {
    static Uint32 next;
    if ((Sint32)(now - next) < 0) return;
    next = now + 500;
    Sys_cpuLevel(A.screenOff || A.hidden ? 0 : Player_wantsBoost() ? 2 : 1);
}
int Yt_resolveHelper(const char *id);
/* a direct link refused by YouTube (403, mostly): once per video, ask yt-dlp for fresh links */
static void stream_retry(void) {
    static char tried[32];
    if (!A.hasCur || A.resolveJob || A.localPlayback || !A.streamReady || !A.stream.direct) return;
    PlayerStatus st; Player_status(&st);
    if (st.state != PS_ERROR || !strcmp(tried, A.cur.id)) return;
    snprintf(tried, sizeof(tried), "%s", A.cur.id);
    Log_msg("stream %s refused (%s): asking yt-dlp for new links", A.cur.id, st.error);
    Player_close(); A.streamReady = false; A.watchErr[0] = 0;
    A.resolveJob = Yt_resolveHelper(A.cur.id); A.resolveSince = SDL_GetTicks();
}
static void login_poll(void) {
    if (!A.loginPanel) return;
    int st = Account_loginState(A.loginCode, sizeof(A.loginCode), A.loginUrl, sizeof(A.loginUrl), A.loginMsg, sizeof(A.loginMsg), &A.loginSecs);
    if (st == ACC_DONE) {
        A.loginPanel = false; A.loginState = ACC_IDLE;
        reset_feeds(); A.tab = 0; load_feed(0, true);
        toast(T("Đã đăng nhập: %s"), Account_name()[0] ? Account_name() : "Google");
        return;
    }
    A.loginState = st;
}
static void update(void) {
    if (A.hwCrashToast) { A.hwCrashToast = false; toast("Giải mã phần cứng làm app dừng lần trước · đã tắt (Cài đặt › Phát video)"); }
    poll_jobs();
    login_poll();
    stream_retry();
    cpu_tick(SDL_GetTicks());
    kids_tick();
#ifdef NXT_TUBE_ROM_DARKOS
    { PlayerStatus ks; Player_status(&ks); Sys_keepAwake(ks.state == PS_PLAYING || ks.state == PS_BUFFERING || A.resolveJob); }
#endif
    Download_tick();
    Uint32 now = SDL_GetTicks();
    if (A.seekPending && (Sint32)(now - A.seekAt) >= 0) { A.seekPending = false; Player_seek(A.seekTarget); }
    volume_tick(now);
    Ota_tick(now);
    {   PlayerStatus ys; Player_status(&ys);
        Ytdlp_tick(now, A.resolveJob || ys.state == PS_LOADING || ys.state == PS_BUFFERING || (ys.state == PS_PLAYING && !ys.audio_only)); }
    if (Ota_state() != A.otaToldState) {
        int st = Ota_state(); A.otaToldState = st;
        if (st == OTA_AVAILABLE && A.screen != SC_SETTINGS) toast("Có bản cập nhật %s · Cài đặt › Cập nhật", Ota_latest());
        if (st == OTA_READY) toast("Đã cài bản %s · Cài đặt › Cập nhật › A để khởi động lại", Ota_latest());
    }
    PlayerStatus st; Player_status(&st);
    poll_usb(now);
    if (A.hasCur && (st.state == PS_PLAYING) && now - A.lastHistory > 15000) { save_history(); Store_save(); A.lastHistory = now; }
    if (A.hasCur && st.state == PS_ENDED && !A.endedHandled) {
        A.endedHandled = true;
        Store_addHistory(&A.cur, st.duration, st.duration); Store_save();
        if (A.sleepMode && SLEEP_MIN[A.sleepMode] < 0) sleep_fire();
        else if (A.repeat == 1) { if (A.qpos >= 0 && A.qpos < A.queue.count && !strcmp(A.queue.items[A.qpos].id, A.cur.id)) play_index(A.qpos); else { VideoItem v = A.cur; open_video(&v, NULL, A.qpos); } }
        else if (A.repeat == 3 && A.queue.count > 1) { int n; do n = rand() % A.queue.count; while (n == A.qpos); play_index(n); }
        else if (A.qpos + 1 < A.queue.count && (S.autoplay || A.repeat == 2)) { toast("Video tiếp theo: %s", A.queue.items[A.qpos + 1].title); play_index(A.qpos + 1); }
        else if (A.repeat == 2 && A.queue.count) play_index(0);
        else if (st.audio_only && S.autoplay && !A.cur.live) start_radio(true);   /* music mode: endless, like YouTube Music */
    }
    radio_poll();
    if (A.screen == SC_HOME || A.screen == SC_SEARCH || A.screen == SC_LIBRARY) A.backScreen = A.screen;
    { static Uint32 avAt; Uint32 t = SDL_GetTicks(); if (t - avAt > 20000 && A.screen != SC_WATCH && A.screen != SC_FULL) { avAt = t; Account_avatarFlush(); } }   /* channel pictures learnt lately */
    if (A.hasCur && A.cur.channel_id[0] && Account_signedIn() && !K.enabled) {   /* the video's channel is subscribed on the account: follow it here too */
        int sub = Account_subStateTake(A.cur.id);
        if (sub >= 0 && A.subLocalAt && !strcmp(A.subLocalId, A.cur.channel_id) && SDL_GetTicks() - A.subLocalAt < 10 * 60 * 1000) sub = -1;   /* just changed here: keep it */
        if (sub == 1 && A.cur.channel_id[0] && !Store_isChannel(A.cur.channel_id) && Store_toggleChannel(&A.cur)) { Store_save(); Log_msg("account: %s is subscribed on Google, now followed here", A.cur.channel); }
        else if (sub == 0 && Store_isChannel(A.cur.channel_id)) {   /* unsubscribed on a phone / computer: the account decides, as with likes */
            Store_toggleChannel(&A.cur); Store_save(); Log_msg("account: %s is not subscribed on Google, unfollowed here", A.cur.channel);
            toast("Đã hủy đăng ký %s trên tài khoản Google · bỏ theo dõi trên máy", A.cur.channel);
        }
    }
    {   /* channels subscribed on a phone / computer join the Channels tab (asked at start, then every 30 min) */
        static Uint32 nextAsk; static VideoItem got[400]; Uint32 now = SDL_GetTicks();
        if (Account_signedIn() && !K.enabled && (!nextAsk || now > nextAsk)) { Account_channelsFetch(); nextAsk = now + 30 * 60 * 1000; }
        int n = Account_channelsTake(got, 400), added = 0;
        for (int i = n - 1; i >= 0; i--) if (!Store_isChannel(got[i].channel_id) && Store_toggleChannel(&got[i])) added++;
        if (added) { Store_save(); Log_msg("account channels: %d new from the Google account", added); toast("Đã thêm %d kênh đăng ký từ tài khoản Google", added); }
    }
    /* Library › Đã thích (Google): the account's Liked videos, liked anywhere; refreshed every 5 min or after a like here */
    if (A.likedJob) {
        JobState js = Yt_state(A.likedJob);
        if (js == JOB_DONE || js == JOB_FAILED) {
            VideoList l = {0};
            if (js == JOB_DONE && Yt_takeList(A.likedJob, &l)) { VideoList_clear(&A.likedList); A.likedList = l; } else VideoList_clear(&l);
            Yt_forget(A.likedJob); A.likedJob = 0; A.likedAt = now ? now : 1;
        }
    } else if (A.screen == SC_LIBRARY && A.libTab == 4 + PL_count() && Account_signedIn() && !K.enabled &&
               (!A.likedAt || A.likedDirty || now - A.likedAt > 300000)) {
        A.likedJob = Yt_searchPage("@yt:VLLL", 0, 200, false, true); A.likedDirty = false;
    }
    /* your Google account: history + where you stopped (any device can continue) */
    /* watch history to the account, sent the way the Samsung TV app does. YouTube takes the reports but
     * (11/2026) files them only now and then; kept as it is in case that changes on their side. */
    if (ACC_SEND_HISTORY && A.hasCur && Account_signedIn() && S.acc_history && !st.live && st.duration > 0 && !K.enabled) {
        if (strcmp(A.accWatchId, A.cur.id)) {
            if (A.accStarted && A.accWatchId[0]) Account_watchEnd(A.accWatchId, A.accLastPos, A.accLastDur);   /* the one before: closing report (2.8.4) */
            snprintf(A.accWatchId, sizeof(A.accWatchId), "%s", A.cur.id); A.accStarted = false; A.accPingAt = now + 4000;
        }
        int sst = st.state == PS_PLAYING ? 1 : st.state == PS_PAUSED ? 2 : 0;
        if (!A.accStarted && st.state == PS_PLAYING && (Sint32)(now - A.accPingAt) >= 0) { Account_watchStart(A.cur.id, st.position, st.duration, A.streamReady ? A.stream.track_pb : "", A.streamReady ? A.stream.track_wt : ""); A.accStarted = true; A.accPingAt = now + 10000; }   /* first watch-time report after 10 s, like the TV app */
        else if (A.accStarted && sst && ((Sint32)(now - A.accPingAt) >= 0 || sst != A.accLastState)) { Account_watchTime(A.cur.id, st.position, st.duration, sst == 2); A.accPingAt = now + 30000; }
        A.accLastState = sst;
        if (sst) { A.accLastPos = st.position; A.accLastDur = st.duration; }
    }
    if (Account_signedIn()) {
        Account_tick(now);
        char hn[200]; if (Account_historyNews(hn, sizeof(hn))) toast("%s", hn);
    }
    lounge_tick(now, &st);
    if (A.hasCur && st.state == PS_PLAYING && !st.live) {
        /* A–B loop */
        if (A.abB > 0 && st.position >= A.abB && !A.seekPending) Player_seek(A.abA);
        /* SponsorBlock: jump over marked segments once each (or just say so) */
        SponsorSeg seg[24]; int ns = S.sponsor ? Sponsor_get(A.cur.id, seg, 24) : 0;
        for (int i = 0; i < ns && i < 32; i++) {
            if (A.sponsorDone & (1u << i)) continue;
            if (st.position >= seg[i].start && st.position < seg[i].end - 0.6) {
                A.sponsorDone |= 1u << i;
                if (S.sponsor == 1 && !A.seekPending) { Player_seek(seg[i].end); toast("Đã bỏ qua %s (%d giây)", T(Sponsor_catName(seg[i].cat)), (int)(seg[i].end - seg[i].start + 0.5)); }
                else toast("Đang ở %s · %d giây", T(Sponsor_catName(seg[i].cat)), (int)(seg[i].end - st.position + 0.5));
            }
        }
    }
    { char dm[300]; if (Download_finishedMsg(dm, sizeof(dm))) toast("%s", dm); }
    { int pk = D_takePackNote(); if (pk) { int mb = Subs_packMB(pk); if (mb) toast("Đang tải phông chữ %s (%d MB, một lần) để hiện tên video", T(Subs_packName(pk)), mb); else toast("Đang tải phông chữ %s (một lần) để hiện tên video", T(Subs_packName(pk))); } }
    newvideo_tick(now);
    sleep_tick(now);
    /* suggestions after the current video: top up the queue when it runs short */
    if (A.hasCur) {
        int remaining = A.queue.count - A.qpos - 1;
        if (A.moreJob) {
            JobState js = Yt_state(A.moreJob);
            if (js == JOB_DONE) {
                VideoList l = {0};
                if (Yt_takeList(A.moreJob, &l)) {
                    int before = A.queue.count;
                    for (int i = 0; i < l.count; i++) if (strcmp(l.items[i].id, A.cur.id) && Kids_allowed(&l.items[i])) VideoList_add(&A.queue, &l.items[i]);
                    A.moreStart += 20;
                    if (!l.count || (A.queue.count == before && ++A.moreEmpty >= 3)) A.moreDone = true;
                    if (A.queue.count > before) A.moreEmpty = 0;
                    Log_msg("suggestions: +%d (queue %d)", A.queue.count - before, A.queue.count);
                }
                VideoList_clear(&l); A.moreJob = 0;
            } else if (js == JOB_FAILED) { Yt_forget(A.moreJob); A.moreJob = 0; A.moreFailedAt = now; }
        } else if ((remaining < 8 || (A.watchFocus == 1 && A.nextSel >= remaining - 4)) && !A.moreDone && (!A.moreFailedAt || now - A.moreFailedAt > 30000)) {
            if (!A.moreQuery[0]) {
                /* related videos: the title's first words (plus the channel when the title is short) */
                char q[300] = ""; int words = 0; size_t k = 0;
                for (const char *p = A.cur.title; *p && words < 6 && k + 1 < sizeof(q); p++) {
                    if (*p == '|' || *p == '(' || *p == '[' || *p == '#') break;
                    if (*p == ' ' && k && q[k - 1] != ' ') words++;
                    q[k++] = *p;
                }
                q[k] = 0;
                if (words < 2 && A.cur.channel[0]) { size_t l = strlen(q); snprintf(q + l, sizeof(q) - l, " %s", A.cur.channel); }
                snprintf(A.moreQuery, sizeof(A.moreQuery), "%s", q);
            }
            if (A.moreQuery[0]) { A.moreJob = Yt_searchPage(A.moreQuery, A.moreStart, 20, false, false); Log_msg("suggestions: asking \"%s\" from %d (job %d)", A.moreQuery, A.moreStart, A.moreJob); }
        }
    }
    /* home grid near the end: load the next page */
    if (A.screen == SC_HOME && A.focus == 0) {
        Feed *f = &A.feed[A.tab];
        if (f->list.count && A.sel / GCOLS >= (f->list.count - 1) / GCOLS - 1 && !feed_busy(f) && !f->exhausted && !f->err[0]) request_page(A.tab, true);
    }
    if (Player_takeOverload() && A.hasCur && A.streamReady && !A.localPlayback && !A.force720) {
        A.force720 = true;
        int vi = pick_video();
        if (vi >= 0 && A.stream.video[vi].height <= 720) {
            Log_msg("1080p at 50/60 fps is too heavy for this device: %dp%d for this video", A.stream.video[vi].height, (int)A.stream.video[vi].fps);
            toast("1080p 60 hình quá nặng cho máy · chuyển %dp%s cho mượt (chọn lại trong Chất lượng)", A.stream.video[vi].height, A.stream.video[vi].fps > 30 ? "60" : "");
            start_player(0, true);
        }
    }
    if (A.extrasPending && A.hasCur) {
        bool up = st.state == PS_PLAYING || st.state == PS_PAUSED || st.state == PS_ENDED || st.state == PS_ERROR;
        if (up || now - A.extrasSince > 10000) {
            A.extrasPending = false;
            if (Account_signedIn() && !K.enabled) Account_likeStateFetch(A.cur.id);
            if (S.sponsor) Sponsor_fetch(A.cur.id);
            subs_restart();
        }
    }
    /* Prefetch (2.8.1): get the links of
     *   - the video under the cursor once it rests 0.4 s, wherever it is, also while a video plays
     *     (one small request: scrolling past 100 videos asks for none of them),
     *   - in a list: the two after it; while watching: only the next one (where autoplay goes),
     *     once the current video has played 20 s.
     * Never while a video is being opened, and nothing while YouTube asks us to slow down (429).
     * While a video decodes a prefetch that would need yt-dlp is left for when it is opened. */
    bool decoding = st.state == PS_PLAYING && !st.audio_only;
    Yt_setQuiet(decoding || A.resolveJob || (A.hasCur && (st.state == PS_LOADING || st.state == PS_BUFFERING)));
    if (A.hidden || !S.prefetch || saver_active() || Yt_throttled()) return;
    if (A.resolveJob || (A.hasCur && (st.state == PS_LOADING || st.state == PS_BUFFERING))) return;   /* the video being opened goes first */
    const VideoList *list = NULL; int at = -1; bool watching = false;
    if (A.screen == SC_HOME && A.focus == 0) { list = &A.feed[A.tab].list; at = A.sel; }
    else if (A.screen == SC_SEARCH && A.results) { list = &A.found; at = A.resultSel; }
    else if (A.screen == SC_LIBRARY && A.libTab != 2) { list = library_list(); at = A.libSel; }
    else if ((A.screen == SC_WATCH || A.screen == SC_FULL) && A.hasCur) { list = &A.queue; watching = true; at = A.screen == SC_WATCH && A.watchFocus == 1 ? A.qpos + 1 + A.nextSel : -1; }
    if (!list) return;
    if (at >= 0 && at < list->count) {
        const VideoItem *hover = &list->items[at];
        if (strcmp(hover->id, A.hoverId)) {
            if (A.hoverJob && A.hoverJob != A.resolveJob && Yt_state(A.hoverJob) == JOB_NONE) Yt_forget(A.hoverJob);
            A.hoverJob = 0;
            snprintf(A.hoverId, sizeof(A.hoverId), "%s", hover->id); A.hoverSince = now; A.prefetched = false;
        } else if (!A.prefetched && now - A.hoverSince > 400) {
            A.prefetched = true;
            if (wants_prefetch(hover)) A.hoverJob = Yt_resolve(hover->id, false);
        }
    }
    if (A.hoverJob) { JobState js = Yt_state(A.hoverJob); if (js == JOB_NONE || js == JOB_RUNNING) return; }   /* the chosen one first */
    if (A.warmJob) { JobState js = Yt_state(A.warmJob); if (js == JOB_NONE || js == JOB_RUNNING) return; A.warmJob = 0; }
    if (now < A.warmAfter) return;
    A.warmAfter = now + 1500;
    if (watching) {
        /* the video autoplay goes to, once this one has settled */
        if (A.qpos + 1 >= list->count || st.position < 20 || (st.state != PS_PLAYING && st.state != PS_PAUSED)) return;
        if (wants_prefetch(&list->items[A.qpos + 1])) A.warmJob = Yt_resolve(list->items[A.qpos + 1].id, false);
        return;
    }
    if (at < 0 || now - A.hoverSince < 400) return;   /* only where the cursor rests */
    for (int i = at + 1; i < list->count && i <= at + 2; i++)
        if (wants_prefetch(&list->items[i])) { A.warmJob = Yt_resolve(list->items[i].id, false); break; }
}
static void draw(void) {
    D_frame(); Thumbs_tick();
    switch (A.screen) {
        case SC_HOME: draw_home(); break;
        case SC_SEARCH: draw_search(); break;
        case SC_LIBRARY: draw_library(); break;
        case SC_SETTINGS: draw_settings(); break;
        case SC_KIDS: draw_kids(); break;
        case SC_WATCH: draw_watch(); break;
        case SC_FULL: draw_full(); break;
    }
    draw_overlays();
    SDL_RenderPresent(A.ren);
#ifdef NXT_TUBE_DEV_TG5050
    Scanout_present();             /* no-op unless the CPU draws straight to the panel */
#endif
}

static void setup_paths(void) {
    if (!getcwd(paths.app, sizeof(paths.app))) snprintf(paths.app, sizeof(paths.app), ".");
    const char *shared = getenv("SHARED_USERDATA_PATH");
    if (shared && *shared) snprintf(paths.data, sizeof(paths.data), "%s/nxt-retro-tube", shared);
    else snprintf(paths.data, sizeof(paths.data), "%s/data", paths.app);
    snprintf(paths.cache, sizeof(paths.cache), "%s/cache", paths.data);
    snprintf(paths.bin, sizeof(paths.bin), "%s/bin", paths.app);
    /* every host we talk to (youtube.com, googlevideo.com, ytimg.com) chains to these roots;
     * the short file is parsed on each TLS connect, so it keeps seeks and opens fast */
    snprintf(paths.cacert, sizeof(paths.cacert), "%s/res/google-roots.pem", paths.app);
    if (access(paths.cacert, R_OK)) snprintf(paths.cacert, sizeof(paths.cacert), "%s/res/cacert.pem", paths.app);
    mkdir(paths.data, 0755); mkdir(paths.cache, 0755);
    char p[1300];
    snprintf(p, sizeof(p), "%s/home", paths.data); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/downloads", paths.data); mkdir(p, 0755);
}
static void on_signal(int s) { (void)s; A.quit = true; }

/* QA hooks: NXT_TUBE_KEYS="RRDA.." replays keys (one each 10 frames; ',' waits),
 * NXT_TUBE_SHOT=prefix saves PNG screenshots at each '#' and at the end, then quits. */
static int test_frame, test_pos, test_shots; static bool shot_now;
static void save_shot(void) {
    const char *prefix = getenv("NXT_TUBE_SHOT"); if (!prefix) return;
    int ow = SCREEN_W, oh = SCREEN_H; SDL_GetRendererOutputSize(A.ren, &ow, &oh);
    SDL_Surface *sf = SDL_CreateRGBSurfaceWithFormat(0, ow, oh, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!sf) return;
    SDL_RenderSetLogicalSize(A.ren, 0, 0); SDL_RenderSetViewport(A.ren, NULL);
    SDL_RenderReadPixels(A.ren, NULL, SDL_PIXELFORMAT_ABGR8888, sf->pixels, sf->pitch);
    SDL_RenderSetLogicalSize(A.ren, SCREEN_W, SCREEN_H);
    char p[1200]; snprintf(p, sizeof(p), "%s%02d.png", prefix, test_shots++);
#ifdef NXT_TUBE_PW
    size_t pl = strlen(p); if (pl > 4) snprintf(p + pl - 4, sizeof(p) - (pl - 4), ".bmp");
    SDL_SaveBMP(sf, p); SDL_FreeSurface(sf); Log_msg("shot %s", p);
#else
    IMG_SavePNG(sf, p); SDL_FreeSurface(sf); Log_msg("shot %s", p);
#endif
}
static void test_script(void) {
    const char *keys = getenv("NXT_TUBE_KEYS");
    if (!keys && !getenv("NXT_TUBE_SHOT")) return;
    if (!keys) keys = "";
    test_frame++;
    if (test_frame < 40 || test_frame % 10) return;
    char c = keys[test_pos];
    if (!c) { if (test_frame > 40 + (test_pos + 4) * 10) { shot_now = true; if (test_frame > 40 + (test_pos + 5) * 10) A.quit = true; } return; }
    test_pos++;
    Key k = K_NONE;
    switch (c) { case 'U': k = K_UP; break; case 'D': k = K_DOWN; break; case 'L': k = K_LEFT; break; case 'R': k = K_RIGHT; break;
        case 'A': k = K_A; break; case 'B': k = K_B; break; case 'X': k = K_X; break; case 'Y': k = K_Y; break;
        case 'l': k = K_L1; break; case 'r': k = K_R1; break; case '[': k = K_L2; break; case ']': k = K_R2; break;
        case 'S': k = K_START; break; case 's': k = K_SELECT; break; case 'V': k = K_VOLUP; break; case 'v': k = K_VOLDN; break; case 'H': k = K_HOME; break; case 'P': k = K_POWER; break; case '#': shot_now = true; break;
        case 'E': S.lang = 1 - S.lang; break; }
    if (k != K_NONE) handle_key(k);
}

int psa_crypto_init(void);
static char self_exe[1024];
int main(int argc, char **argv) {
    { ssize_t n = readlink("/proc/self/exe", self_exe, sizeof(self_exe) - 1); self_exe[n > 0 ? n : 0] = 0;
      if (n > 0 && strstr(self_exe, " (deleted)")) *strstr(self_exe, " (deleted)") = 0; }
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--version")) { printf("%s %s\n", APP_NAME, APP_VERSION); return 0; }
    setup_paths();
    char logp[1200]; snprintf(logp, sizeof(logp), "%s/NXT_Tube_Log.txt", paths.app);
    Log_open(logp);
    Log_msg("%s %s starting, data %s", APP_NAME, APP_VERSION, paths.data);
    int s = Session_start(argc, argv);
    if (s == 1) { Log_msg("handed over to the running instance"); return 0; }
    if (s < 0) return 1;
    signal(SIGTERM, on_signal); signal(SIGINT, on_signal); signal(SIGPIPE, SIG_IGN);
#ifdef NXT_TUBE_PW
    setsid();   /* outlive the launcher's process group when listening in the background */
#endif
    psa_crypto_init();   /* mbedTLS 3.6 needs PSA for TLS 1.3 */
    Settings_load();
    Kids_load();
    Innertube_setSafety(K.enabled);
#ifdef NXT_TUBE_DEV_TG5050
    int drm = 1;
    {   const char *vd = getenv("SDL_VIDEODRIVER");
        bool qa = vd && (!strcmp(vd, "dummy") || !strcmp(vd, "offscreen"));
        if (!qa || getenv("NXT_TUBE_DISPLAY_TEST")) drm = sps_drm_wait();
        /* never let SDL drop to the invisible offscreen driver because of a race on DRM master */
        setenv("SDL_KMSDRM_REQUIRE_DRM_MASTER", "0", 0);
        /* our window may be a hidden one (CPU drawing straight to the panel): it never gets
         * keyboard focus, and SDL drops pad events for an unfocused app unless told not to */
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        /* SDL's own notes on the video drivers it tries (why KMSDRM is refused, ...) into our log */
        SDL_LogSetOutputFunction(sps_sdl_log, NULL);
        SDL_LogSetPriority(SDL_LOG_CATEGORY_VIDEO, SDL_LOG_PRIORITY_DEBUG);
        if (drm == 0 && !getenv("NXT_TUBE_DRM_PARKED")) { Log_msg("display: asking launch.sh to park the program holding the screen"); Session_quit(); return 4; }
        if (!qa && vd && (!strcasecmp(vd, "offscreen") || !vd[0])) unsetenv("SDL_VIDEODRIVER");
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        /* the default video driver did not start: try each one this SDL has */
        Log_msg("SDL_Init: %s", SDL_GetError());
        bool ok = false;
        if (!SDL_Init(SDL_INIT_EVENTS)) for (int i = 0; i < SDL_GetNumVideoDrivers() && !ok; i++) {
            const char *d = SDL_GetVideoDriver(i);
            if (!strcasecmp(d, "dummy") || !strcasecmp(d, "offscreen") || !strcasecmp(d, "evdev")) continue;
            setenv("SDL_VIDEODRIVER", d, 1);
            ok = !SDL_InitSubSystem(SDL_INIT_VIDEO);
            Log_msg("video driver %s: %s", d, ok ? "ok" : SDL_GetError());
        }
        if (!ok) { Session_quit(); SDL_Quit(); return 3; }
    }
#else
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) { Log_msg("SDL_Init: %s", SDL_GetError()); Session_quit(); return 1; }
#endif
#ifdef NXT_TUBE_DEV_TG5050
    if (getenv("NXT_TUBE_FAKE_FB")) sps_scan = true;   /* QA: scanout into a file */
    else {   /* SDL picked the invisible offscreen driver: insist on the real panel */
        const char *cur = SDL_GetCurrentVideoDriver(), *vd = getenv("SDL_VIDEODRIVER");
        bool qa = vd && (!strcmp(vd, "dummy") || !strcmp(vd, "offscreen")) && !getenv("NXT_TUBE_DISPLAY_TEST");
        if (!qa && cur && (!strcasecmp(cur, "offscreen") || !strcasecmp(cur, "dummy"))) {
            Log_msg("display: SDL chose %s (invisible), trying KMSDRM", cur);
            SDL_QuitSubSystem(SDL_INIT_VIDEO); setenv("SDL_VIDEODRIVER", "KMSDRM", 1);
            if (SDL_InitSubSystem(SDL_INIT_VIDEO)) {
                Log_msg("display: KMSDRM: %s", SDL_GetError());
                Scanout_diag();
                if (drm == 0 && !getenv("NXT_TUBE_DRM_PARKED")) { Session_quit(); SDL_Quit(); return 4; }
                /* SDL has no way to the panel here: draw on the CPU and put frames on it ourselves */
                setenv("SDL_VIDEODRIVER", "offscreen", 1); setenv("SDL_FRAMEBUFFER_ACCELERATION", "0", 1);
                if (SDL_InitSubSystem(SDL_INIT_VIDEO)) { Log_msg("display: offscreen: %s", SDL_GetError()); Session_quit(); SDL_Quit(); return 3; }
                sps_scan = true;
            }
        }
    }
    if (!create_display()) { Session_quit(); SDL_Quit(); return 3; }   /* launch.sh tries the next display stage */
#else
    if (!create_display()) { Session_quit(); SDL_Quit(); return 1; }
#endif
    open_joystick();
    char res[1200]; snprintf(res, sizeof(res), "%s/res", paths.app);
    D_setTheme(S.theme);
    if (!D_init(A.ren, res)) { Log_msg("fonts missing in %s", res); }
    Store_init();
    Account_init();
    for (int i = 0; i < NQ; i++) if (!strcmp(QUALITY_ID[i], Store_quality())) A.quality = i;
    A.speedIx = 2; A.capture = -1; A.confirmRow = -1; A.setGroup = -1;
    A.telexOff = !S.telex;
    if (S.bottom_dac) { AudioRoute_setBottom(true); A.bottomSwitched = true; SDL_Delay(400); }
    Sys_init();
    Sys_stockInit();
#ifdef NXT_TUBE_DEV_TG5050
    A.volExternal = true;          /* Smart Pro S: the firmware's keymon keeps the volume keys */
#endif
#ifdef NXT_TUBE_PW
    A.volExternal = true;          /* the OS mixer reacts to the volume keys itself */
    unsetenv("LD_PRELOAD");        /* muOS preloads its SDL overlay hooks: keep them out of the helpers */
#endif
    Player_init(S.audio_out);
    if (S.hwdec && Player_hwCrashed()) { S.hwdec = false; Settings_save(); Log_msg("hardware decoder: the last start stopped inside it, turned off"); A.hwCrashToast = true; }
    Player_setHwDecode(S.hwdec && HWDEC_ROW);
    Player_setFull60(S.fps60);
    Player_setBoost(S.boost, S.voice); Player_setBalance(S.balance);
    Player_setEq(S.eq);
    if (S.lounge) Lounge_enable(true, "NXT Retro Tube");
    Sys_applyGain();
    A.lastVol = Sys_volume();
    Player_setAvOffset(S.av_offset_ms);
    A.usbCard = AudioRoute_usbCard(); A.nextUsbPoll = SDL_GetTicks() + 3000;
    Ytdlp_init();      /* before the helpers start: a tested new yt-dlp is swapped in here */
    Yt_init();
    Ota_init();
    Thumbs_init(A.ren);
    A.screen = SC_HOME; A.keySel = 10;
    chips_build();
    load_feed(0, false);
    bool pacing_off = (getenv("NXT_TUBE_KEYS") || getenv("NXT_TUBE_SHOT")) && !getenv("NXT_TUBE_PACE");   /* QA replays count frames */
    Uint32 draws = 0, draws_at = SDL_GetTicks();
    Uint32 last_draw = 0;
    while (!A.quit) {
        if (A.hidden) {
            update();
            if (Session_poll() && !come_back()) { Log_msg("cannot restore display"); break; }
            if (A.hidden) {
                PlayerStatus st; Player_status(&st);
                if (!A.hasCur || st.state == PS_ERROR || (st.state == PS_ENDED && (!S.autoplay || A.qpos + 1 >= A.queue.count)) || st.state == PS_IDLE) {
                    if (!A.resolveJob) { Log_msg("background playback finished"); break; }
                }
                SDL_Delay(50);
            }
            continue;
        }
        poll_input();
        if (A.quit || A.hidden) continue;
        update();
        test_script();
        if (A.screenOff) {
            /* screen off: no drawing at all, sound and controls keep going */
            if (shot_now) { SDL_SetRenderDrawColor(A.ren, 0, 0, 0, 255); SDL_RenderClear(A.ren); save_shot(); shot_now = false; }
            SDL_Delay(40);
            continue;
        }
        /* redraw only when something can have changed: every vsync while you press
         * buttons, at the video's own rate while it plays, slowly otherwise */
        if (!pacing_off) {
            Uint32 now = SDL_GetTicks();
            for (int k = 0; k < K_COUNT; k++) if (held[k]) { last_input = now; break; }
            bool active = now - last_input < 1500;
            PlayerStatus pst; Player_status(&pst);
            bool playing = pst.state == PS_PLAYING && !pst.audio_only;
            bool loading = A.resolveJob || pst.state == PS_BUFFERING || pst.state == PS_LOADING;
            bool due;
            if (active) due = true;
            else if (playing) due = Player_frameDue() || now - last_draw >= 250;
            else due = now - last_draw >= (Uint32)(loading ? 66 : 100);
            if (!due) { SDL_Delay(playing ? 3 : 8); continue; }
            last_draw = now;
        }
        draw();
        draws++;
        if (SDL_GetTicks() - draws_at >= 30000) { Log_msg("ui: %.1f redraws/s", draws * 1000.0 / (SDL_GetTicks() - draws_at)); draws = 0; draws_at = SDL_GetTicks(); }
        if (shot_now) { save_shot(); shot_now = false; }
    }
    Log_msg("quitting");
    Sys_cpuRestore();
    Sys_quit();
    Sys_stockQuit();
    save_history(); Store_save(); Settings_save(); Kids_save();
    if (A.accStarted && A.accWatchId[0] && Account_signedIn()) { Account_watchEnd(A.accWatchId, A.accLastPos, A.accLastDur); Account_flush(); }   /* closing report (2.8.4) */
    Player_close();
    Thumbs_quit();
    Yt_quit();
    Player_quit();
    AudioRoute_restore();
    if (A.bottomSwitched) AudioRoute_setBottom(false);   /* give the charging port back */
    if (!A.hidden) { D_quit(); destroy_display(); }
    Session_quit();
    SDL_Quit();
    if (A.restart && self_exe[0]) {
        /* after an update: start the new program in place (same pid, launch.sh keeps waiting) */
        Log_msg("restarting %s", self_exe);
        execv(self_exe, argv);
        Log_msg("restart failed: %s", strerror(errno));
    }
    return 0;
}
