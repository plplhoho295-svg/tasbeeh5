// Prayer times + Tasbeeh + morning/evening Adhkar for LILYGO T-HMI (portrait 240x320)
#include <Arduino.h>
#include <SPI.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <xpt2046.h>
#include <WiFi.h>
#include <WebServer.h>
#include <sys/time.h>
#include <time.h>
#include "assets.h"
#include "prayer.h"

// ---------------- Pins ----------------
constexpr int PIN_PWR_EN = 10;   // must be HIGH to run on battery
constexpr int PIN_PWR_ON = 14;   // power latch (as in LILYGO factory firmware)
constexpr int PIN_BL     = 38;
constexpr int PIN_BOOT   = 0;    // hold 2 s while running = touch calibration
constexpr int T_SCLK = 1, T_MISO = 4, T_MOSI = 3, T_CS = 2, T_IRQ = 9;

TFT_eSPI    tft;
TFT_eSprite cv(&tft);            // off-screen frame, no flicker
XPT2046     touch(SPI, T_CS, T_IRQ);
Preferences prefs;
WebServer   server(80);

// ---------------- State ----------------
enum Screen { HOME, TASBEEH, MENU, READER, SETTINGS, SETTIME, ADJUST, SYNC, ALERT };
Screen screen = HOME, beforeAlert = HOME;

uint8_t city = 0;
int8_t  adj[6] = {0, 0, 0, 0, 0, 0};
int8_t  hijriAdj = 0;
bool    timeValid = false;

constexpr uint16_t TARGETS[] = {33, 99, 0};      // 0 = infinity
const char *const KEYS[] = {"c0", "c1", "c2", "c3"};
constexpr uint32_t MAX_COUNT = 999999;
uint32_t counts[4] = {0, 0, 0, 0};
uint8_t  dhikr = 0, targetIdx = 0;
bool     resetArmed = false;
uint32_t resetArmedAt = 0;

bool evening = false;
int  item = 0, done = 0, pageNo = 0;
bool finished = false;

int  edit[5];                    // year, month, day, hour, minute
bool synced = false;
int  alertPrayer = 0;
uint32_t alertAt = 0;
long lastAlertKey = -1;

// Touch calibration: raw values measured at screen x=20/219 and y=20/299
struct Cal { int16_t h0, h1, v0, v1; bool swap; };
Cal cal = {1663, 417, 1779, 414, false};

// ---------------- Clock (system time holds local time) ----------------
long nowLocal() { time_t t; time(&t); return (long)t; }
void setClock(long t) {
    struct timeval tv = {(time_t)t, 0};
    settimeofday(&tv, nullptr);
    timeValid = true;
    lastAlertKey = -1;
    prefs.putUInt("last", (uint32_t)t);
}

// ---------------- Drawing helpers ----------------
uint16_t C_WHITE, C_BLUE, C_DEEP, C_LIGHT, C_INK, C_GREEN, C_WARN;

struct Rect { int16_t x, y, w, h; };
static bool inside(const Rect &r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// Draws a 4-bit alpha image; rows [from, from+rows) only
void blit(const Img *im, int x, int y, uint16_t color, int from = 0, int rows = 9999) {
    const int stride = (im->w + 1) / 2;
    for (int j = from; j < im->h && j < from + rows; j++) {
        for (int i = 0; i < im->w; i++) {
            uint8_t b = im->data[j * stride + i / 2];
            uint8_t a = (i & 1) ? (b & 0x0F) : (b >> 4);
            if (!a) continue;
            int px = x + i, py = y + j - from;
            cv.drawPixel(px, py, a == 15 ? color : tft.alphaBlend(a * 17, color, cv.readPixel(px, py)));
        }
    }
}
// centred on (cx, cy)
void centre(const Img &im, int cx, int cy, uint16_t color) { blit(&im, cx - im.w / 2, cy - im.h / 2, color); }

const char CHARSET[] = "0123456789:/-+.";
int textWidth(const char *s, const Img *const *font) {
    int w = 0;
    for (; *s; s++) {
        const char *p = strchr(CHARSET, *s);
        w += p ? font[p - CHARSET]->w : 6;
    }
    return w;
}
void number(const char *s, int x, int cy, const Img *const *font, uint16_t color) {
    for (; *s; s++) {
        const char *p = strchr(CHARSET, *s);
        if (!p) { x += 6; continue; }
        const Img *g = font[p - CHARSET];
        blit(g, x, cy - g->h / 2, color);
        x += g->w;
    }
}
void numberC(const char *s, int cx, int cy, const Img *const *font, uint16_t color) {
    number(s, cx - textWidth(s, font) / 2, cy, font, color);
}

// A right-to-left line made of Arabic images and numbers, centred on cx
struct Part { const Img *img; const char *num; };
void rtlLine(const Part *p, int n, int cx, int cy, const Img *const *font, uint16_t color, int gap = 5) {
    int total = gap * (n - 1);
    for (int i = 0; i < n; i++) total += p[i].img ? p[i].img->w : textWidth(p[i].num, font);
    int right = cx + total / 2;
    for (int i = 0; i < n; i++) {
        int w = p[i].img ? p[i].img->w : textWidth(p[i].num, font);
        right -= w;
        if (p[i].img) blit(p[i].img, right, cy - p[i].img->h / 2, color);
        else number(p[i].num, right, cy, font, color);
        right -= gap;
    }
}

void box(const Rect &r, uint16_t fill, int radius = 8) { cv.fillRoundRect(r.x, r.y, r.w, r.h, radius, fill); }
void gradientBar(int y, int h) {
    for (int x = 0; x < 240; x += 4)
        cv.fillRect(x, y, 4, h, tft.color565(40 + x * 40 / 240, 82 + x * 58 / 240, 168 + x * 74 / 240));
}
void button(const Rect &r, const Img &label, uint16_t fill, uint16_t ink) {
    box(r, fill);
    centre(label, r.x + r.w / 2, r.y + r.h / 2, ink);
}
void header(const Img &title) {
    gradientBar(0, 40);
    centre(title, 120, 20, C_WHITE);
}

constexpr int NAV_Y = 272;
void navBar() {
    gradientBar(NAV_Y, 48);
    const Img *icons[4] = {&I_CLOCK, &I_BEADS, &I_BOOK, &I_GEAR};
    int active = screen == HOME ? 0 : screen == TASBEEH ? 1 : screen == MENU ? 2 : 3;
    for (int i = 0; i < 4; i++) {
        int cx = 210 - i * 60;                       // right to left
        if (i == active) cv.fillRoundRect(cx - 28, NAV_Y + 3, 56, 42, 10, C_WHITE);
        uint16_t ink = i == active ? C_BLUE : C_WHITE;
        centre(*icons[i], cx, NAV_Y + 16, ink);
        centre(*NAV[i], cx, NAV_Y + 36, ink);
    }
}

// ---------------- Screens ----------------
void drawHome() {
    long now = nowLocal(), day = now / 86400;
    int minute = (now % 86400) / 60;
    int gy, gm, gd, hy, hm, hd;
    civilFromDays(day, gy, gm, gd);
    hijriDate(day + hijriAdj, hy, hm, hd);
    char a[12], b[12];

    gradientBar(0, 50);
    blit(&I_MOSQUE, 196, 5, C_WHITE);
    centre(*DAY[(day + 4) % 7], 167, 25, C_WHITE);
    snprintf(a, sizeof a, "%d", hd);
    snprintf(b, sizeof b, "%d", hy);
    Part h[3] = {{nullptr, a}, {HMONTH[hm - 1], nullptr}, {nullptr, b}};
    rtlLine(h, 3, 72, 15, FONT_S, C_WHITE);
    snprintf(a, sizeof a, "%d", gd);
    snprintf(b, sizeof b, "%d", gy);
    Part g[3] = {{nullptr, a}, {GMONTH[gm - 1], nullptr}, {nullptr, b}};
    rtlLine(g, 3, 72, 35, FONT_S, C_WHITE);

    int t[6];
    prayerTimes(day, city, adj, t);
    int next = 0;
    while (next < 6 && t[next] <= minute) next++;
    int left;
    if (next == 6) {                                 // after Isha: tomorrow's Fajr
        int tm[6];
        prayerTimes(day + 1, city, adj, tm);
        next = 0;
        left = tm[0] + 1440 - minute;
    } else {
        left = t[next] - minute;
    }

    centre(*CITY[city], 120, 64, C_INK);
    if (timeValid) {
        snprintf(a, sizeof a, "%d:%02d", left / 60, left % 60);
        Part r[3] = {{next == 1 ? &T_REMAIN_SUN : &T_REMAIN, nullptr}, {PRAYER[next], nullptr}, {nullptr, a}};
        rtlLine(r, 3, 120, 87, FONT_M, C_DEEP, 6);
    } else {
        centre(T_SETTIME, 120, 87, C_WARN);
    }

    for (int i = 0; i < 6; i++) {
        int y = 102 + i * 28;
        bool isNext = timeValid && i == next;
        box({10, (int16_t)y, 220, 26}, isNext ? C_DEEP : C_BLUE, 6);
        uint16_t ink = isNext ? C_GREEN : C_WHITE;
        blit(PRAYER[i], 220 - PRAYER[i]->w, y + 13 - PRAYER[i]->h / 2, ink);
        centre(*PRAYER_ICON[i], 122, y + 13, ink);
        int h12 = (t[i] / 60) % 12;
        snprintf(a, sizeof a, "%02d:%02d", h12 ? h12 : 12, t[i] % 60);
        centre(t[i] < 720 ? T_AM : T_PM, 25, y + 13, ink);
        number(a, 39, y + 13, FONT_M, ink);
    }
    navBar();
}

constexpr Rect R_PICK   = {10,  46, 220, 36};
constexpr Rect R_CARD   = {20,  88, 200, 132};
constexpr Rect R_RESET  = {162, 228, 68,  38};
constexpr Rect R_TARGET = {70,  228, 86,  38};
constexpr Rect R_MINUS  = {10,  228, 54,  38};

void drawTasbeeh() {
    header(T_TASBEEH);
    box(R_PICK, C_LIGHT);
    centre(*DHIKR[dhikr], 120, R_PICK.y + 18, C_DEEP);
    blit(&I_LEFT, 18, R_PICK.y + 8, C_BLUE);
    blit(&I_RIGHT, 202, R_PICK.y + 8, C_BLUE);

    uint32_t n = counts[dhikr];
    uint16_t target = TARGETS[targetIdx];
    bool reached = target && n && n % target == 0;
    box(R_CARD, reached ? tft.color565(30, 150, 110) : C_BLUE, 18);
    char s[24];
    snprintf(s, sizeof s, "%lu", (unsigned long)n);
    numberC(s, 120, 148, textWidth(s, FONT_X) <= 184 ? FONT_X : FONT_L, C_WHITE);
    if (!target) {
        centre(T_NOLIMIT, 120, 204, C_WHITE);
    } else if (reached) {
        snprintf(s, sizeof s, "%lu", (unsigned long)(n / target));
        Part p[2] = {{&T_DONE, nullptr}, {nullptr, s}};
        rtlLine(p, 2, 120, 204, FONT_S, C_WHITE);
    } else {
        snprintf(s, sizeof s, "%lu / %u", (unsigned long)(n % target), target);
        numberC(s, 120, 204, FONT_S, C_WHITE);
    }

    button(R_RESET, resetArmed ? T_SURE : T_RESET, resetArmed ? C_WARN : C_LIGHT, resetArmed ? C_WHITE : C_DEEP);
    box(R_TARGET, C_LIGHT);
    snprintf(s, sizeof s, "%u", target);
    Part p[2] = {{&T_GOAL, nullptr}, {target ? nullptr : &T_NOLIMIT, s}};
    rtlLine(p, 2, R_TARGET.x + R_TARGET.w / 2, R_TARGET.y + 19, FONT_S, C_DEEP);
    box(R_MINUS, C_LIGHT);
    numberC("-", R_MINUS.x + 27, R_MINUS.y + 18, FONT_L, C_DEEP);
    navBar();
}

constexpr Rect R_MORNING = {16, 56, 208, 96};
constexpr Rect R_EVENING = {16, 164, 208, 96};

void drawMenu() {
    header(T_ADHKAR);
    box(R_MORNING, C_BLUE, 14);
    centre(I_SUN_BIG, 120, R_MORNING.y + 32, C_WHITE);
    centre(T_MORNING, 120, R_MORNING.y + 72, C_WHITE);
    box(R_EVENING, C_DEEP, 14);
    centre(I_MOON_BIG, 120, R_EVENING.y + 32, C_WHITE);
    centre(T_EVENING, 120, R_EVENING.y + 72, C_WHITE);
    navBar();
}

constexpr Rect R_RBACK = {190, 0, 50, 40};
constexpr Rect R_TEXT  = {0, 40, 240, 206};
constexpr Rect R_PREV  = {176, 256, 56, 56};
constexpr Rect R_COUNT = {76, 250, 88, 68};
constexpr Rect R_NEXT  = {8, 256, 56, 56};
constexpr int  LINES_PER_PAGE = 5;

const Dhikr *list() { return evening ? EVENING : MORNING; }
int listSize()      { return evening ? N_EVENING : N_MORNING; }
int pageCount() {
    int lines = list()[item].img->h / ADHKAR_LINE;
    return (lines + LINES_PER_PAGE - 1) / LINES_PER_PAGE;
}

void drawReader() {
    header(evening ? T_EVENING : T_MORNING);
    blit(&I_RIGHT, 208, 10, C_WHITE);
    char s[16];
    snprintf(s, sizeof s, "%d/%d", item + 1, listSize());
    number(s, 8, 20, FONT_S, C_WHITE);
    if (finished) {
        centre(I_MOSQUE, 120, 120, C_BLUE);
        centre(T_FINISHED, 120, 170, C_DEEP);
        button({70, 250, 100, 44}, T_BACK, C_BLUE, C_WHITE);
        return;
    }
    const Img *im = list()[item].img;
    int pageH = LINES_PER_PAGE * ADHKAR_LINE;
    int shown = pageCount() > 1 ? pageH : im->h;
    blit(im, (240 - im->w) / 2, 48 + (pageH - shown) / 2, C_INK, pageNo * pageH, pageH);
    if (pageCount() > 1) {
        snprintf(s, sizeof s, "%d/%d", pageNo + 1, pageCount());
        Part p[2] = {{&T_MORE, nullptr}, {nullptr, s}};
        rtlLine(p, 2, 120, 232, FONT_S, C_BLUE, 8);
    }
    cv.fillRect(0, 246, 240, 2, C_LIGHT);
    box(R_PREV, C_LIGHT, 12);
    centre(I_RIGHT, R_PREV.x + 28, R_PREV.y + 28, C_BLUE);
    box(R_NEXT, C_LIGHT, 12);
    centre(I_LEFT, R_NEXT.x + 28, R_NEXT.y + 28, C_BLUE);
    box(R_COUNT, C_BLUE, 24);
    snprintf(s, sizeof s, "%d/%d", done, list()[item].times);
    numberC(s, 120, 275, FONT_L, C_WHITE);
    centre(T_TAP, 120, 303, C_WHITE);
}

constexpr int SET_Y = 45, SET_STEP = 37;
void drawSettings() {
    header(T_SETTINGS);
    for (int i = 0; i < 6; i++) {
        int y = SET_Y + i * SET_STEP;
        box({10, (int16_t)y, 220, 34}, C_LIGHT);
        blit(SET[i], 218 - SET[i]->w, y + 17 - SET[i]->h / 2, C_DEEP);
        if (i == 0) blit(CITY[city], 22, y + 17 - CITY[city]->h / 2, C_BLUE);
        else if (i == 4) {
            char s[8];
            snprintf(s, sizeof s, "%s%d", hijriAdj > 0 ? "+" : "", hijriAdj);
            number(s, 24, y + 17, FONT_M, C_BLUE);
        } else blit(&I_LEFT, 18, y + 7, C_BLUE);
    }
    navBar();
}

constexpr Rect R_SAVE = {16, 268, 96, 44};
constexpr Rect R_BACK = {128, 268, 96, 44};
constexpr int TIME_Y = 46, TIME_STEP = 43;

void drawSetTime() {
    header(*SET[1]);
    for (int i = 0; i < 5; i++) {
        int y = TIME_Y + i * TIME_STEP;
        box({10, (int16_t)y, 46, 38}, C_BLUE);
        numberC("-", 33, y + 18, FONT_L, C_WHITE);
        box({112, (int16_t)y, 46, 38}, C_BLUE);
        numberC("+", 135, y + 19, FONT_L, C_WHITE);
        char s[8];
        snprintf(s, sizeof s, i < 3 ? "%d" : "%02d", edit[i]);
        numberC(s, 84, y + 19, FONT_M, C_INK);
        blit(FIELD[i], 228 - FIELD[i]->w, y + 19 - FIELD[i]->h / 2, C_DEEP);
    }
    button(R_SAVE, T_SAVE, C_BLUE, C_WHITE);
    button(R_BACK, T_BACK, C_LIGHT, C_DEEP);
}

constexpr int ADJ_Y = 45, ADJ_STEP = 36;
void drawAdjust() {
    header(*SET[3]);
    for (int i = 0; i < 6; i++) {
        int y = ADJ_Y + i * ADJ_STEP;
        box({10, (int16_t)y, 46, 33}, C_BLUE);
        numberC("-", 33, y + 15, FONT_L, C_WHITE);
        box({112, (int16_t)y, 46, 33}, C_BLUE);
        numberC("+", 135, y + 16, FONT_L, C_WHITE);
        char s[8];
        snprintf(s, sizeof s, "%s%d", adj[i] > 0 ? "+" : "", adj[i]);
        numberC(s, 84, y + 16, FONT_M, C_INK);
        blit(PRAYER[i], 228 - PRAYER[i]->w, y + 16 - PRAYER[i]->h / 2, C_DEEP);
    }
    button({70, 268, 100, 44}, T_BACK, C_LIGHT, C_DEEP);
}

void drawSync() {
    header(*SET[2]);
    if (synced) {
        centre(I_MOSQUE, 120, 110, C_BLUE);
        centre(T_SYNCOK, 120, 170, C_DEEP);
    } else {
        centre(T_SYNC1, 120, 76, C_INK);
        box({20, 94, 200, 40}, C_LIGHT);
        centre(T_SSID, 120, 114, C_BLUE);
        centre(T_SYNC2, 120, 164, C_INK);
        box({20, 182, 200, 40}, C_LIGHT);
        centre(T_URL, 120, 202, C_BLUE);
    }
    button({70, 268, 100, 44}, T_BACK, C_BLUE, C_WHITE);
}

void drawAlert() {
    gradientBar(0, 320);
    centre(I_MOSQUE, 120, 90, C_WHITE);
    centre(T_TIMENOW, 120, 160, C_WHITE);
    centre(*PRAYER[alertPrayer], 120, 195, C_GREEN);
    centre(*CITY[city], 120, 240, C_WHITE);
}

void render() {
    cv.fillSprite(C_WHITE);
    switch (screen) {
        case HOME:     drawHome(); break;
        case TASBEEH:  drawTasbeeh(); break;
        case MENU:     drawMenu(); break;
        case READER:   drawReader(); break;
        case SETTINGS: drawSettings(); break;
        case SETTIME:  drawSetTime(); break;
        case ADJUST:   drawAdjust(); break;
        case SYNC:     drawSync(); break;
        case ALERT:    drawAlert(); break;
    }
    cv.pushSprite(0, 0);
}

// ---------------- Phone time sync (own hotspot, no internet needed) ----------------
const char PAGE[] =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<body dir=rtl style='font-family:sans-serif;text-align:center;color:#2860c8;padding-top:60px'>"
    "<h2 id=m>جاري ضبط الوقت...</h2><script>"
    "var t=Math.floor(Date.now()/1000)-new Date().getTimezoneOffset()*60;"
    "fetch('/t?v='+t).then(r=>{if(!r.ok)throw 0;m.textContent='تم ضبط الوقت'})"
    ".catch(()=>{m.textContent='تعذر الضبط'})</script>";

void startSync() {
    synced = false;
    WiFi.mode(WIFI_AP);
    WiFi.softAP("Tasbeeh-HMI");
    static bool routes = false;
    if (!routes) {
        server.on("/", []() { server.send(200, "text/html; charset=utf-8", PAGE); });
        server.on("/t", []() {
            long t = atol(server.arg("v").c_str());
            if (t < 1767225600L) { server.send(400, "text/plain", "bad"); return; }
            setClock(t);
            synced = true;
            server.send(200, "text/plain", "ok");
            render();
        });
        routes = true;
    }
    server.begin();
}
void stopSync() {
    server.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
}

// ---------------- Touch calibration ----------------
void toScreen(int rawX, int rawY, int &x, int &y) {
    int h = cal.swap ? rawY : rawX;
    int v = cal.swap ? rawX : rawY;
    x = constrain(map(h, cal.h0, cal.h1, 20, 219), 0, 239);
    y = constrain(map(v, cal.v0, cal.v1, 20, 299), 0, 319);
}

bool sampleTarget(int tx, int ty, int &rx, int &ry) {
    cv.fillSprite(C_WHITE);
    centre(T_TOUCH, 120, 160, C_DEEP);
    cv.fillRect(tx - 10, ty - 1, 21, 3, C_BLUE);
    cv.fillRect(tx - 1, ty - 10, 3, 21, C_BLUE);
    cv.pushSprite(0, 0);

    uint32_t start = millis();
    while (millis() - start < 15000) {
        if (digitalRead(T_IRQ) == LOW) {
            delay(60);
            long sx = 0, sy = 0;
            int n = 0;
            while (n < 16 && touch.pressed()) {
                sx += touch.RawX();
                sy += touch.RawY();
                n++;
                delay(5);
            }
            while (digitalRead(T_IRQ) == LOW) delay(10);
            delay(250);
            if (n >= 4) { rx = sx / n; ry = sy / n; return true; }
        }
        delay(10);
    }
    return false;                                    // timeout: keep old calibration
}

void calibrate() {
    int ax, ay, bx, by, cx, cy;
    if (sampleTarget(20, 20, ax, ay) && sampleTarget(219, 20, bx, by) && sampleTarget(20, 299, cx, cy)) {
        Cal c;
        c.swap = abs(by - ay) > abs(bx - ax);
        c.h0 = c.swap ? ay : ax;
        c.h1 = c.swap ? by : bx;
        c.v0 = c.swap ? ax : ay;
        c.v1 = c.swap ? cx : cy;
        if (abs(c.h1 - c.h0) > 500 && abs(c.v1 - c.v0) > 500) {
            cal = c;
            prefs.putBytes("cal", &cal, sizeof(Cal));
        }
    }
    render();
}

// ---------------- Actions ----------------
void openSetTime() {
    long now = nowLocal();
    if (!timeValid) now = prefs.getUInt("last", 1796900400UL);   // 10 Dec 2026
    civilFromDays(now / 86400, edit[0], edit[1], edit[2]);
    edit[3] = (now % 86400) / 3600;
    edit[4] = (now % 3600) / 60;
    screen = SETTIME;
}

int daysInMonth(int y, int m) {
    return daysFromCivil(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - daysFromCivil(y, m, 1);
}

void stepField(int i, int d) {
    int lo[5] = {2026, 1, 1, 0, 0};
    int hi[5] = {2060, 12, daysInMonth(edit[0], edit[1]), 23, 59};
    edit[i] += d;
    if (edit[i] > hi[i]) edit[i] = lo[i];
    if (edit[i] < lo[i]) edit[i] = hi[i];
    edit[2] = min(edit[2], daysInMonth(edit[0], edit[1]));
}

void saveCount() { prefs.putUInt(KEYS[dhikr], counts[dhikr]); }

void tapTasbeeh(int x, int y) {
    if (inside(R_RESET, x, y)) {                     // two taps, to avoid accidents
        if (resetArmed) { counts[dhikr] = 0; saveCount(); resetArmed = false; }
        else { resetArmed = true; resetArmedAt = millis(); }
        return;
    }
    resetArmed = false;
    if (inside(R_CARD, x, y)) {
        if (counts[dhikr] < MAX_COUNT) counts[dhikr]++;
        saveCount();
    } else if (inside(R_MINUS, x, y)) {
        if (counts[dhikr]) counts[dhikr]--;
        saveCount();
    } else if (inside(R_PICK, x, y)) {
        dhikr = (dhikr + (x < 120 ? 1 : 3)) % 4;
        prefs.putUChar("dhikr", dhikr);
    } else if (inside(R_TARGET, x, y)) {
        targetIdx = (targetIdx + 1) % 3;
        prefs.putUChar("target", targetIdx);
    }
}

void goItem(int i) {
    if (i >= listSize()) { finished = true; return; }
    item = max(i, 0);
    done = 0;
    pageNo = 0;
}

void openReader(bool isEvening) {
    evening = isEvening;
    finished = false;
    goItem(0);
    screen = READER;
}

void countDhikr() {
    done++;
    if (done >= list()[item].times) {
        render();                                    // show the full count briefly
        delay(350);
        goItem(item + 1);
    }
}

void tapReader(int x, int y) {
    if (inside(R_RBACK, x, y)) { screen = MENU; return; }
    if (finished) { if (y > 240) screen = MENU; return; }
    if (inside(R_TEXT, x, y)) {
        if (pageCount() > 1) pageNo = (pageNo + 1) % pageCount();
        else countDhikr();
    } else if (inside(R_COUNT, x, y)) countDhikr();
    else if (inside(R_PREV, x, y)) goItem(item - 1);
    else if (inside(R_NEXT, x, y)) goItem(item + 1);
}

void handleTap(int x, int y) {
    bool nav = screen == HOME || screen == TASBEEH || screen == MENU || screen == SETTINGS;
    if (nav && y >= NAV_Y) {
        const Screen tabs[4] = {HOME, TASBEEH, MENU, SETTINGS};
        screen = tabs[constrain((239 - x) / 60, 0, 3)];
        resetArmed = false;
        render();
        return;
    }
    switch (screen) {
        case HOME:
            if (!timeValid && y < 100) openSetTime();
            break;
        case TASBEEH: tapTasbeeh(x, y); break;
        case MENU:
            if (inside(R_MORNING, x, y)) openReader(false);
            else if (inside(R_EVENING, x, y)) openReader(true);
            break;
        case READER: tapReader(x, y); break;
        case SETTINGS: {
            if (y < SET_Y) break;
            int row = (y - SET_Y) / SET_STEP;
            if (row == 0) { city = (city + 1) % N_CITIES; prefs.putUChar("city", city); }
            else if (row == 1) openSetTime();
            else if (row == 2) { screen = SYNC; startSync(); }
            else if (row == 3) screen = ADJUST;
            else if (row == 4) { hijriAdj = hijriAdj >= 2 ? -2 : hijriAdj + 1; prefs.putChar("hijri", hijriAdj); }
            else if (row == 5) { calibrate(); return; }
            break;
        }
        case SETTIME: {
            if (inside(R_BACK, x, y)) screen = SETTINGS;
            else if (inside(R_SAVE, x, y)) {
                setClock(daysFromCivil(edit[0], edit[1], edit[2]) * 86400L + edit[3] * 3600L + edit[4] * 60L);
                screen = HOME;
            } else if (y >= TIME_Y && y < TIME_Y + 5 * TIME_STEP) {
                int row = (y - TIME_Y) / TIME_STEP;
                if (x < 70) stepField(row, -1);
                else if (x >= 100 && x < 175) stepField(row, +1);
            }
            break;
        }
        case ADJUST: {
            if (y >= 264) screen = SETTINGS;
            else if (y >= ADJ_Y && y < ADJ_Y + 6 * ADJ_STEP) {
                int row = (y - ADJ_Y) / ADJ_STEP;
                if (x < 70 && adj[row] > -30) adj[row]--;
                else if (x >= 100 && x < 175 && adj[row] < 30) adj[row]++;
                prefs.putBytes("adj", adj, sizeof adj);
            }
            break;
        }
        case SYNC:
            if (y >= 264) { stopSync(); screen = SETTINGS; }
            break;
        case ALERT: screen = beforeAlert; break;
    }
    render();
}

// Returns true once per finger press
bool readTap(int &x, int &y) {
    static bool down = false;
    static uint32_t lastContact = 0;
    if (digitalRead(T_IRQ) == LOW) {
        lastContact = millis();
        if (down) return false;
        delay(15);                                   // let the resistive panel settle
        if (!touch.pressed()) return false;
        down = true;
        toScreen(touch.RawX(), touch.RawY(), x, y);
        return true;
    }
    if (down && millis() - lastContact > 50) down = false;
    return false;
}

// Once per new minute: refresh the home screen and show the prayer alert
void tick() {
    static long lastMinute = -1;
    long now = nowLocal(), m = now / 60;
    if (m == lastMinute) return;
    lastMinute = m;
    if (timeValid) {
        if (m % 10 == 0) prefs.putUInt("last", (uint32_t)now);
        int t[6];
        prayerTimes(now / 86400, city, adj, t);
        int minute = (now % 86400) / 60;
        for (int i = 0; i < 6; i++) {
            if (i == 1 || t[i] != minute || lastAlertKey == m || screen == SYNC || screen == SETTIME) continue;
            lastAlertKey = m;
            alertPrayer = i;
            alertAt = millis();
            if (screen != ALERT) beforeAlert = screen;
            screen = ALERT;
            render();
            return;
        }
    }
    if (screen == HOME) render();
}

// ---------------- Arduino ----------------
void loadState() {
    prefs.begin("tasbeeh", false);
    for (int i = 0; i < 4; i++) counts[i] = prefs.getUInt(KEYS[i], 0);
    dhikr     = prefs.getUChar("dhikr", 0) % 4;
    targetIdx = prefs.getUChar("target", 0) % 3;
    city      = prefs.getUChar("city", 0) % N_CITIES;
    hijriAdj  = prefs.getChar("hijri", 0);
    if (prefs.getBytesLength("adj") == sizeof adj) prefs.getBytes("adj", adj, sizeof adj);
    if (prefs.getBytesLength("cal") == sizeof(Cal)) prefs.getBytes("cal", &cal, sizeof(Cal));
}

void setup() {
    pinMode(PIN_PWR_EN, OUTPUT);
    digitalWrite(PIN_PWR_EN, HIGH);                  // first: keeps the board alive on battery
    pinMode(PIN_PWR_ON, OUTPUT);
    digitalWrite(PIN_PWR_ON, HIGH);
    pinMode(PIN_BOOT, INPUT_PULLUP);

    loadState();
    timeValid = nowLocal() >= 1767225600L;           // survives a reset, not a power cut

    SPI.begin(T_SCLK, T_MISO, T_MOSI);
    touch.begin(240, 320);
    tft.begin();
    tft.setRotation(0);

    C_WHITE = tft.color565(255, 255, 255);
    C_BLUE  = tft.color565(58, 118, 232);
    C_DEEP  = tft.color565(34, 70, 150);
    C_LIGHT = tft.color565(230, 238, 255);
    C_INK   = tft.color565(18, 24, 40);
    C_GREEN = tft.color565(170, 245, 70);
    C_WARN  = tft.color565(225, 90, 60);

    cv.setColorDepth(16);
    cv.createSprite(240, 320);
    if (!timeValid) openSetTime();                   // ask for the time at power-on
    render();
    pinMode(PIN_BL, OUTPUT);
    digitalWrite(PIN_BL, HIGH);
}

void loop() {
    int x, y;
    if (readTap(x, y)) handleTap(x, y);
    if (screen == SYNC) server.handleClient();
    tick();
    if (resetArmed && millis() - resetArmedAt > 2500) { resetArmed = false; if (screen == TASBEEH) render(); }
    if (screen == ALERT && millis() - alertAt > 300000UL) { screen = beforeAlert; render(); }

    static uint32_t bootSince = 0;
    if (digitalRead(PIN_BOOT) == LOW) {
        if (!bootSince) bootSince = millis();
        else if (millis() - bootSince > 2000) { calibrate(); bootSince = 0; }
    } else {
        bootSince = 0;
    }
    delay(5);
}
