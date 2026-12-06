#include "display.h"
#include "clock.h"
#include "config.h"
#include "network.h"
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

namespace {
#if OLED_MODEL == 0
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, kSclPin, kSdaPin);
#elif OLED_MODEL == 1
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, kSclPin, kSdaPin);
#elif OLED_MODEL == 2
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, kSclPin, kSdaPin);
#else
#error Unsupported OLED_MODEL
#endif


bool displayReady = false;
}

void beginDisplay() {
    Wire.begin(kSdaPin, kSclPin);
    Wire.setClock(kI2cHz);
    uint8_t selected = 0;
    for (uint8_t address = 1; address < 127; ++address) {
        Wire.beginTransmission(address);
        if (Wire.endTransmission() == 0) {
            Serial.printf("I2C device: 0x%02X\n", address);
            if (kOledAddress ? address == kOledAddress :
                (!selected && (address == 0x3C || address == 0x3D))) selected = address;
        }
    }
    Serial.println("I2C scan complete.");
    if (selected) {
        oled.setI2CAddress(selected << 1);
        oled.setBusClock(kI2cHz);
        Serial.printf("OLED init start (model=%d, address=0x%02X).\n", OLED_MODEL, selected);
        // U8g2 configures the GPIOs before starting Wire. Release the scanner's
        // bus so Wire.begin() restores the hardware I2C pin configuration.
        Wire.end();
        Serial.println("Scanner I2C bus released.");
        // Same steps as oled.begin(), with logs to locate initialization stalls.
        oled.initDisplay();
        Serial.println("OLED init commands complete.");
        oled.clearDisplay();
        Serial.println("OLED clear complete.");
        oled.setPowerSave(0);
        Serial.println("OLED init complete.");
        displayReady = true;
    } else {
        Serial.println("OLED not found. Check power, GND, SDA=D4, SCL=D5; then reset.");
    }

}

void updateDisplay(const Settings &s, const Alarm &alarm, int64_t now,
                   uint32_t ms, bool showPortal, bool showNext) {
    static uint32_t sampled = 0;
    if (ms - sampled < 40) return;
    sampled = ms;
    static int64_t previous = 0;
    const auto epoch = static_cast<time_t>(now);
    tm local = {};
    localtime_r(&epoch, &local);
    char date[16], clock[16];
    strftime(date, sizeof date, "%Y-%m-%d", &local);
    strftime(clock, sizeof clock, "%H:%M:%S", &local);
    if (now != previous) {
        previous = now;
        Serial.printf("%s %s JST%s\n", date, clock, clockValid ? "" : " (time unconfirmed)");
    }
    if (!displayReady) return;

    char lines[4][24] = {};
    const bool large = oled.getDisplayHeight() >= 64;
    bool bigClock = false;
    const auto state = alarm.state();
    if (state == AlarmState::Ringing) {
        snprintf(lines[0], sizeof lines[0], "ALARM  %s", clock);
        strcpy(lines[1], "Long: Stop");
        const auto &a = alarm.active();
        strcpy(lines[2], a.snoozeEnabled && a.snoozeMinutes && alarm.snoozeCount() < kMaxSnoozes ?
            "Short: Snooze" : "Short: Stop");
    } else if (state == AlarmState::Snooze) {
        const auto seconds = alarm.snoozeSeconds(ms);
        snprintf(lines[0], sizeof lines[0], "SNOOZE %u/5", unsigned(alarm.snoozeCount()));
        snprintf(lines[1], sizeof lines[1], "Remaining %02u:%02u", unsigned(seconds / 60), unsigned(seconds % 60));
        strcpy(lines[2], "Long: Stop");
    } else if (showPortal && state == AlarmState::Idle && wifiState == WifiState::Config) {
        snprintf(lines[0], sizeof lines[0], "AP %s", apSsid);
        strcpy(lines[1], kPortalHost);
        snprintf(lines[2], sizeof lines[2], "Key: %s", apPassword);
        if (large) strcpy(lines[3], "Short: Clock");
    } else {
        const auto at = static_cast<time_t>(alarm.next(now, clockValid));
        char next[16] = {};
        if (at) {
            tm nextLocal = {};
            localtime_r(&at, &nextLocal);
            strftime(next, sizeof next, "%m/%d %H:%M", &nextLocal);
        }
        const char *label = state == AlarmState::PreAlarm ? "PRE" : "ALARM";
        if (showNext) {
            snprintf(lines[0], sizeof lines[0], "%s %s", label, s.alarm.enabled ? "ON" : "OFF");
            if (at) snprintf(lines[1], sizeof lines[1], "Next %s", next);
            else strcpy(lines[1], clockValid ? "No scheduled alarm" : "TIME UNCONFIRMED");
            strcpy(lines[2], clock);
        } else {
            snprintf(lines[0], sizeof lines[0], "%s JST", date);
            strcpy(lines[1], clock);
            if (at) snprintf(lines[2], sizeof lines[2], "%s %s", label, next);
            else snprintf(lines[2], sizeof lines[2], "ALARM %s%s", s.alarm.enabled ? "ON" : "OFF",
                large || clockValid ? "" : " / TIME?");
            if (large && !clockValid) strcpy(lines[3], "TIME UNCONFIRMED");
            if (large && clockValid && lastNtpSync) strcpy(lines[3], "NTP / INTERNAL CLOCK");
            bigClock = large;
        }
    }
    if (large && alarm.storageError()) strcpy(lines[3], "NVS SAVE FAILED");
    static char previousLines[sizeof lines] = {};
    static bool previousBig = false;
    if (previousBig == bigClock && memcmp(lines, previousLines, sizeof lines) == 0) return;
    memcpy(previousLines, lines, sizeof lines);
    previousBig = bigClock;

    oled.clearBuffer();
    oled.setFont(u8g2_font_6x10_tf);
    if (bigClock) {
        oled.drawStr(0, 10, lines[0]);
        oled.setFont(u8g2_font_logisoso16_tn);
        oled.drawStr((128 - oled.getStrWidth(lines[1])) / 2, 36, lines[1]);
        oled.setFont(u8g2_font_6x10_tf);
        oled.drawStr(0, 49, lines[2]);
        oled.drawStr(0, 62, lines[3]);
    } else {
        const int step = large ? 15 : 10;
        for (int i = 0; i < (large ? 4 : 3); ++i) oled.drawStr(0, 10 + i * step, lines[i]);
    }
    oled.sendBuffer();
}


