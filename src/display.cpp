#include "display.h"
#include "clock.h"
#include "network.h"
#include <Arduino.h>
#include <MD_MAX72xx.h>
#include <algorithm>

namespace {
constexpr int kWidth = kMatrixModules * 8;
constexpr int kHeight = 8;
constexpr uint16_t kDigits[] = {0x7b6f, 0x2492, 0x73e7, 0x73cf, 0x5bc9,
    0x79cf, 0x79ef, 0x7249, 0x7bef, 0x7bcf};
MD_MAX72XX matrix(MD_MAX72XX::FC16_HW, kMatrixDataPin, kMatrixClockPin, kMatrixCsPin, kMatrixModules);
bool allocated, attempted, enabled;
uint8_t previous[kWidth];
int previousLevel = -1;
uint32_t portalStarted;
char portal[64];

void setOutput(int pin, int level) {
    digitalWrite(pin, level);
    pinMode(pin, OUTPUT);
}
void spiHiZ() {
    for (int pin : {kMatrixDataPin, kMatrixClockPin, kMatrixCsPin}) pinMode(pin, INPUT);
}

void sendFrame(const uint8_t (&frame)[kWidth], int level) {
    if (level < 0) {
        if (previousLevel >= 0) matrix.control(MD_MAX72XX::SHUTDOWN, MD_MAX72XX::ON);
        previousLevel = -1;
        return;
    }
    level = std::min(level, static_cast<int>(kMaxIntensity));
    if (memcmp(previous, frame, sizeof frame) != 0) {
        for (int x = 0; x < kWidth; ++x) {
            int col = kMatrixReverseColumns != kMatrixRotate180 ? kWidth - 1 - x : x;
            auto bits = frame[x];
            if (kMatrixRotate180) {
                uint8_t reversed = 0;
                for (int row = 0; row < kHeight; ++row)
                    if (bits & (1U << row)) reversed |= 1U << (kHeight - 1 - row);
                bits = reversed;
            }
            matrix.setColumn(col, bits);
        }
        matrix.update();
        memcpy(previous, frame, sizeof frame);
    }
    if (previousLevel != level) matrix.control(MD_MAX72XX::INTENSITY, level);
    if (previousLevel < 0) matrix.control(MD_MAX72XX::SHUTDOWN, MD_MAX72XX::OFF);
    previousLevel = level;
}

void column(uint8_t *frame, int x, uint8_t data) {
    x += kMatrixTextOffset;
    if (x >= 0 && x < kWidth) frame[x] |= data;
}

void text(uint8_t *frame, const char *label, int start, uint32_t scroll = 0) {
    int x = start;
    for (const char *p = label; *p; ++p) {
        uint8_t glyph[8];
        x += matrix.getChar(*p, sizeof glyph, glyph) + 1;
    }
    if (scroll) start -= scroll % (x - start + kWidth);
    for (const char *p = label; *p && start < kWidth - kMatrixTextOffset; ++p) {
        uint8_t glyph[8];
        const auto width = matrix.getChar(*p, sizeof glyph, glyph);
        for (unsigned i = 0; i < width; ++i) column(frame, start++, glyph[i]);
        ++start;
    }
}

void digit(uint8_t *frame, unsigned number, int x) {
    const auto bitmap = kDigits[number];
    for (int col = 0; col < 3; ++col) {
        uint8_t bits = 0;
        for (int row = 0; row < 5; ++row)
            if (bitmap & (1U << (14 - row * 3 - col))) bits |= 1U << (row + 1);
        column(frame, x + col, bits);
    }
}

void showTime(uint8_t *frame, unsigned h, unsigned m, int x, bool hours = true, bool minutes = true) {
    if (hours) {
        digit(frame, h / 10, x);
        digit(frame, h % 10, x + 4);
    }
    column(frame, x + 8, 0x14);
    if (minutes) {
        digit(frame, m / 10, x + 10);
        digit(frame, m % 10, x + 14);
    }
}

void showEditor(uint8_t *frame, const AlarmEditor &editor, uint32_t ms) {
    const auto &a = editor.draft();
    const auto field = editor.field();
    const bool visible = (ms / 400) % 2 == 0;
    showTime(frame, a.hour, a.minute, 0, visible || field != 0, visible || field != 1);
    for (int x = 0; x < 17; ++x) column(frame, x, 0x80);
    if (field < 2) text(frame, "E", 21);
    else if (visible && field == 2) text(frame, a.weekly ? "W" : "1", 21);
    else if (visible) {
        const unsigned day = field - 3;
        digit(frame, day + 1, 21);
        text(frame, a.days & (1U << day) ? "+" : "-", 26);
    }
}
}

void beginDisplay() {
    setOutput(kTranslatorOePin, HIGH);
    spiHiZ();
}

void enableDisplay() {
    if (!attempted) {
        attempted = true;
        // Allocate the library buffers once, while the translator is still disabled.
        allocated = matrix.begin();
    }
    if (!allocated) { spiHiZ(); return; }
    setOutput(kMatrixDataPin, LOW);
    setOutput(kMatrixClockPin, LOW);
    setOutput(kMatrixCsPin, HIGH);
    if (digitalRead(kUsbSensePin) == LOW) { spiHiZ(); return; }
    digitalWrite(kTranslatorOePin, LOW);
    matrix.control(MD_MAX72XX::SHUTDOWN, MD_MAX72XX::ON);
    matrix.control(MD_MAX72XX::TEST, MD_MAX72XX::OFF);
    matrix.control(MD_MAX72XX::DECODE, MD_MAX72XX::OFF);
    matrix.control(MD_MAX72XX::SCANLIMIT, 7);
    matrix.control(MD_MAX72XX::INTENSITY, 0);
    matrix.clear();
    matrix.update();
    matrix.update(MD_MAX72XX::OFF);
    memset(previous, 0, sizeof previous);
    previousLevel = -1;
    enabled = true;
}

void disableDisplay() {
    digitalWrite(kTranslatorOePin, HIGH);
    spiHiZ();
    enabled = false;
}

void startPortalScroll(uint32_t ms) {
    portalStarted = ms;
    snprintf(portal, sizeof portal, "SSID %s  PASS %s", apSsid, apPassword);
}

void updateDisplay(const Settings &settings, const Alarm &alarm, const AlarmEditor &editor,
    int64_t now, uint32_t ms, const char *notice, bool showNext) {
    if (!enabled) return;
    uint8_t frame[kWidth] = {};
    const int light = lightLevel(alarm, now, ms);
    if (light >= 0) {
        memset(frame, 0xff, sizeof frame);
        sendFrame(frame, light);
        return;
    }
    if (alarm.state() == AlarmState::Ringing || alarm.state() == AlarmState::PreAlarm) {
        sendFrame(frame, -1);
        return;
    }
    if (notice) {
        text(frame, notice, 0);
    } else if (editor.open()) {
        showEditor(frame, editor, ms);
    } else if (showNext && alarm.state() == AlarmState::Snooze) {
        const auto seconds = alarm.snoozeSeconds(ms);
        showTime(frame, seconds / 60, seconds % 60, 7);
    } else if (showNext) {
        const time_t at = alarm.next(now, clockValid);
        if (at) {
            tm local{};
            localtime_r(&at, &local);
            showTime(frame, local.tm_hour, local.tm_min, 7);
        } else text(frame, settings.alarm.enabled && !clockValid ? "TIME?" : "OFF", 0);
    } else if (wifiState == WifiState::Config && alarm.state() == AlarmState::Idle) {
        text(frame, portal, kWidth, (ms - portalStarted) / 105);
    } else if (settings.displayEnabled && alarm.state() == AlarmState::Idle) {
        if (clockValid) {
            const time_t epoch = now;
            tm local{};
            localtime_r(&epoch, &local);
            showTime(frame, local.tm_hour, local.tm_min, 7);
        } else text(frame, "TIME?", 0);
    } else {
        sendFrame(frame, -1);
        return;
    }
    sendFrame(frame, settings.displayBrightness);
}
