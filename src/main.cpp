#include "alarm.h"
#include "clock.h"
#include "controls.h"
#include "display.h"
#include "network.h"
#include "storage.h"
#include "web_server.h"
#include <Arduino.h>

namespace {
Settings settings;
Alarm alarmController(settings, saveSettings);
AlarmEditor editor;
bool showNext;
uint32_t nextStarted, noticeStarted;
const char *notice;

void showNotice(const char *label, uint32_t ms) {
    notice = label;
    noticeStarted = ms;
    Serial.println(label);
}

void nextPreview(uint32_t ms) {
    showNext = true;
    nextStarted = ms;
}

void handleButton(ButtonEvent event, int64_t now, uint32_t ms) {
    if (event.press == Press::None) return;
    const auto state = alarmController.state();
    if (state != AlarmState::Idle) {
        editor.close();
        if (event.button != Button::Plus) {
            if (!alarmController.stop()) showNotice("NVS!", ms);
        } else if (state == AlarmState::Snooze) {
            nextPreview(ms);
        } else if (!alarmController.snooze(ms)) {
            showNotice("NVS!", ms);
        }
        return;
    }
    if (!usbPowered()) return;
    notice = nullptr;
    showNext = false;
    if (wifiState == WifiState::Config) {
        if (event.button == Button::Set) {
            if (event.press == Press::Long) {
                stopWeb();
                endConfig();
            } else {
                startPortalScroll(ms);
                configActivity(ms);
            }
        }
    } else if (editor.open()) {
        if (event.button != Button::Set) {
            editor.adjust(event.button == Button::Plus ? 1 : -1);
        } else if (event.press == Press::Short) {
            editor.advance();
        } else if (editor.draft().weekly && !editor.draft().days) {
            showNotice("DAYS?", ms);
        } else if (saveRegistration(settings, alarmController, editor.draft(), clockValid, now, saveSettings)) {
            editor.close();
            showNotice("SAVED", ms);
        } else {
            showNotice(editor.draft().enabled && !editor.draft().weekly && !clockValid ? "TIME?" : "NVS!", ms);
        }
    } else if (event.button == Button::Plus) {
        nextPreview(ms);
    } else if (event.button == Button::Minus) {
        AlarmRegistration a = settings.alarm;
        a.enabled = !a.enabled;
        if (saveRegistration(settings, alarmController, a, clockValid, now, saveSettings))
            showNotice(a.enabled ? "ON" : "OFF", ms);
        else showNotice(!a.weekly && a.enabled && !clockValid ? "TIME?" : "NVS!", ms);
    } else if (event.press == Press::Short) {
        editor.begin(settings.alarm);
    } else if (beginConfig()) {
        startPortalScroll(millis());
    } else {
        showNotice("AP ERR", ms);
    }
}
}

void setup() {
    beginDisplay();
    beginAudio();
    beginPower();
    beginButtons();
    Serial.begin(115200);
    beginClock();
    settings = loadSettings();
    beginNetwork();
}

void loop() {
    auto ms = millis();
    tickPower(ms);
    readCommands();
    auto now = time(nullptr);
    alarmController.update(now, clockValid, ms);
    if (!usbPowered() || alarmController.state() != AlarmState::Idle) editor.close();
    handleButton(pollButtons(ms, alarmController.state() != AlarmState::Idle), now, ms);
    if (usbPowered()) {
        tickNetwork(settings, millis());
        tickWeb(settings, alarmController, millis());
        ms = millis();
        tickPower(ms);
        if (usbPowered()) {
            now = time(nullptr);
            alarmController.update(now, clockValid, ms);
            tickAudio(alarmController, now, ms);
            if (showNext && ms - nextStarted >= 5000) showNext = false;
            if (notice && ms - noticeStarted >= 1300) notice = nullptr;
            updateDisplay(settings, alarmController, editor, now, ms, notice, showNext);
        }
    }
    // Give the idle task CPU time, including while USB is disconnected.
    vTaskDelay(1);
}
