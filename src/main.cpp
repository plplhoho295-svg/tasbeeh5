// Digital Tasbeeh for LILYGO T-HMI (portrait 240x320)
#include <Arduino.h>
#include <SPI.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <xpt2046.h>

// ---------------- Pins ----------------
constexpr int PIN_PWR_EN = 10;   // must be HIGH to run on battery
constexpr int PIN_PWR_ON = 14;   // power latch (as in LILYGO factory firmware)
constexpr int PIN_BL     = 38;
constexpr int PIN_BOOT   = 0;    // hold 2 s while running = touch calibration
constexpr int T_SCLK = 1, T_MISO = 4, T_MOSI = 3, T_CS = 2, T_IRQ = 9;

TFT_eSPI    tft;
TFT_eSprite card(&tft);
XPT2046     touch(SPI, T_CS, T_IRQ);
Preferences prefs;

// ---------------- Data ----------------
const char *const DHIKR[] = {"SubhanAllah", "Alhamdulillah", "Allahu Akbar", "Astaghfirullah"};
const char *const KEYS[]  = {"c0", "c1", "c2", "c3"};
constexpr int      N_DHIKR = 4;
constexpr uint16_t TARGETS[] = {33, 99, 0};   // 0 = infinity
constexpr uint32_t MAX_COUNT = 999999;

uint32_t counts[N_DHIKR] = {0, 0, 0, 0};
uint8_t  dhikr = 0;
uint8_t  targetIdx = 0;

// Touch calibration: raw values measured at screen x=20/219 and y=20/299
struct Cal { int16_t h0, h1, v0, v1; bool swap; };
Cal cal = {1663, 417, 1779, 414, false};     // defaults from LILYGO examples

// ---------------- Layout ----------------
struct Rect { int16_t x, y, w, h; };
constexpr Rect R_CARD   = {18,  14, 204, 172};
constexpr Rect R_DHIKR  = {18, 193, 204,  34};
constexpr Rect R_PLUS   = {18, 233,  98,  37};
constexpr Rect R_MINUS  = {124, 233, 98,  37};
constexpr Rect R_TARGET = {18, 276,  98,  34};
constexpr Rect R_RESET  = {124, 276, 98,  34};

uint16_t C_BG, C_PANEL, C_BTN, C_INK, C_WARN;
bool     resetArmed = false;
uint32_t resetArmedAt = 0;

static bool inside(const Rect &r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// ---------------- Drawing ----------------
// Gradient from orange-yellow (bottom-left) through yellow to green (top-right)
static uint16_t gradient(float t, bool done) {
    static const uint8_t normal[3][3] = {{255, 219, 133}, {253, 242, 108}, {203, 255, 112}};
    static const uint8_t reached[3][3] = {{120, 224, 160}, {160, 240, 140}, {203, 255, 112}};
    const uint8_t (*s)[3] = done ? reached : normal;
    int i = t < 0.5f ? 0 : 1;
    float f = (t - i * 0.5f) * 2.0f;
    uint8_t c[3];
    for (int k = 0; k < 3; k++) c[k] = s[i][k] + (s[i + 1][k] - s[i][k]) * f;
    return tft.color565(c[0], c[1], c[2]);
}

void drawCard() {
    const int w = R_CARD.w, h = R_CARD.h, r = 14;
    const uint32_t n = counts[dhikr];
    const uint16_t target = TARGETS[targetIdx];
    const bool done = target && n && (n % target == 0);

    card.fillSprite(C_PANEL);
    for (int y = 0; y < h; y++) {
        int inset = 0;   // rounded corners
        int dy = y < r ? r - y : (y >= h - r ? y - (h - r - 1) : 0);
        if (dy) inset = r - (int)sqrtf((float)(r * r - dy * dy));
        for (int x = inset; x < w - inset; x += 2) {
            float t = (x / (float)(w - 1) + (h - 1 - y) / (float)(h - 1)) * 0.5f;
            card.drawFastHLine(x, y, min(2, w - inset - x), gradient(t, done));
        }
    }

    card.setTextColor(C_INK);
    card.setTextDatum(MC_DATUM);

    char buf[32];
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)n);
    card.drawString(buf, w / 2, h / 2 - 4, strlen(buf) <= 3 ? 8 : 6);

    card.setFreeFont(&FreeSans9pt7b);
    if (target) {
        if (done) snprintf(buf, sizeof(buf), "Complete x%lu", (unsigned long)(n / target));
        else      snprintf(buf, sizeof(buf), "%lu / %u", (unsigned long)(n % target), target);
    } else {
        snprintf(buf, sizeof(buf), "No limit");
    }
    card.drawString(buf, w / 2, h - 19, 1);

    card.pushSprite(R_CARD.x, R_CARD.y);
}

void drawButton(const Rect &r, const char *label, uint16_t fill) {
    tft.fillRoundRect(r.x, r.y, r.w, r.h, 8, fill);
    tft.setFreeFont(&FreeSans9pt7b);
    tft.setTextColor(C_INK);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(label, r.x + r.w / 2, r.y + r.h / 2 - 1, 1);
}

void drawSign(const Rect &r, bool plus) {
    tft.fillRoundRect(r.x, r.y, r.w, r.h, 8, C_BTN);
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    tft.fillRect(cx - 9, cy - 1, 19, 2, C_INK);
    if (plus) tft.fillRect(cx - 1, cy - 9, 2, 19, C_INK);
}

void drawDhikrButton() {
    drawButton(R_DHIKR, DHIKR[dhikr], C_BTN);
    tft.drawString(">", R_DHIKR.x + R_DHIKR.w - 16, R_DHIKR.y + R_DHIKR.h / 2 - 1, 1);
}

void drawTargetButton() {
    static const char *const L[] = {"Goal: 33", "Goal: 99", "Goal: Inf"};
    drawButton(R_TARGET, L[targetIdx], C_BTN);
}

void drawResetButton() {
    drawButton(R_RESET, resetArmed ? "Sure?" : "Reset", resetArmed ? C_WARN : C_BTN);
}

void drawAll() {
    tft.fillScreen(C_BG);
    tft.fillRoundRect(6, 4, 228, 312, 10, C_PANEL);
    drawCard();
    drawDhikrButton();
    drawSign(R_PLUS, true);
    drawSign(R_MINUS, false);
    drawTargetButton();
    drawResetButton();
}

// ---------------- Storage ----------------
void loadState() {
    prefs.begin("tasbeeh", false);
    for (int i = 0; i < N_DHIKR; i++) counts[i] = prefs.getUInt(KEYS[i], 0);
    dhikr     = prefs.getUChar("dhikr", 0) % N_DHIKR;
    targetIdx = prefs.getUChar("target", 0) % 3;
    if (prefs.getBytesLength("cal") == sizeof(Cal)) prefs.getBytes("cal", &cal, sizeof(Cal));
}

void saveCount() { prefs.putUInt(KEYS[dhikr], counts[dhikr]); }

// ---------------- Actions ----------------
void disarmReset() {
    if (!resetArmed) return;
    resetArmed = false;
    drawResetButton();
}

void changeCount(int delta) {
    if (delta > 0 && counts[dhikr] < MAX_COUNT) counts[dhikr]++;
    else if (delta < 0 && counts[dhikr] > 0)    counts[dhikr]--;
    else return;
    saveCount();
    drawCard();
}

void handleTap(int x, int y) {
    if (inside(R_RESET, x, y)) {          // two taps, to avoid accidental reset
        if (resetArmed) {
            resetArmed = false;
            counts[dhikr] = 0;
            saveCount();
            drawCard();
        } else {
            resetArmed = true;
            resetArmedAt = millis();
        }
        drawResetButton();
        return;
    }
    disarmReset();

    if (inside(R_CARD, x, y) || inside(R_PLUS, x, y)) {
        changeCount(+1);
    } else if (inside(R_MINUS, x, y)) {
        changeCount(-1);
    } else if (inside(R_DHIKR, x, y)) {
        dhikr = (dhikr + 1) % N_DHIKR;
        prefs.putUChar("dhikr", dhikr);
        drawDhikrButton();
        drawCard();
    } else if (inside(R_TARGET, x, y)) {
        targetIdx = (targetIdx + 1) % 3;
        prefs.putUChar("target", targetIdx);
        drawTargetButton();
        drawCard();
    }
}

// ---------------- Touch ----------------
void toScreen(int rawX, int rawY, int &x, int &y) {
    int h = cal.swap ? rawY : rawX;
    int v = cal.swap ? rawX : rawY;
    x = constrain(map(h, cal.h0, cal.h1, 20, 219), 0, 239);
    y = constrain(map(v, cal.v0, cal.v1, 20, 299), 0, 319);
}

// Returns true once per finger press
bool readTap(int &x, int &y) {
    static bool down = false;
    static uint32_t lastContact = 0;

    if (digitalRead(T_IRQ) == LOW) {
        lastContact = millis();
        if (down) return false;
        delay(15);                       // let the resistive panel settle
        if (!touch.pressed()) return false;
        down = true;
        toScreen(touch.RawX(), touch.RawY(), x, y);
        return true;
    }
    if (down && millis() - lastContact > 50) down = false;   // debounced release
    return false;
}

// ---------------- Calibration ----------------
bool sampleTarget(int tx, int ty, int &rx, int &ry) {
    tft.fillScreen(TFT_BLACK);
    tft.setFreeFont(&FreeSans9pt7b);
    tft.setTextColor(TFT_WHITE);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("Touch the cross", 120, 160, 1);
    tft.drawFastHLine(tx - 10, ty, 21, TFT_GREEN);
    tft.drawFastVLine(tx, ty - 10, 21, TFT_GREEN);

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
    return false;                        // timeout: keep old calibration
}

void calibrate() {
    int ax, ay, bx, by, cx, cy;
    if (sampleTarget(20, 20, ax, ay) && sampleTarget(219, 20, bx, by) &&
        sampleTarget(20, 299, cx, cy)) {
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
    drawAll();
}

// ---------------- Arduino ----------------
void setup() {
    pinMode(PIN_PWR_EN, OUTPUT);
    digitalWrite(PIN_PWR_EN, HIGH);      // first: keeps the board alive on battery
    pinMode(PIN_PWR_ON, OUTPUT);
    digitalWrite(PIN_PWR_ON, HIGH);
    pinMode(PIN_BOOT, INPUT_PULLUP);

    loadState();

    SPI.begin(T_SCLK, T_MISO, T_MOSI);
    touch.begin(240, 320);

    tft.begin();
    tft.setRotation(0);

    C_BG    = tft.color565(234, 241, 255);
    C_PANEL = tft.color565(248, 254, 255);
    C_BTN   = tft.color565(232, 240, 255);
    C_INK   = tft.color565(16, 16, 16);
    C_WARN  = tft.color565(255, 180, 160);

    card.setColorDepth(16);
    card.createSprite(R_CARD.w, R_CARD.h);

    drawAll();
    pinMode(PIN_BL, OUTPUT);
    digitalWrite(PIN_BL, HIGH);          // backlight on after the first frame
}

void loop() {
    int x, y;
    if (readTap(x, y)) handleTap(x, y);

    if (resetArmed && millis() - resetArmedAt > 2500) disarmReset();

    static uint32_t bootSince = 0;
    if (digitalRead(PIN_BOOT) == LOW) {
        if (!bootSince) bootSince = millis();
        else if (millis() - bootSince > 2000) { calibrate(); bootSince = 0; }
    } else {
        bootSince = 0;
    }
    delay(5);
}
