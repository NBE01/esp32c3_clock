#include "alarm.h"
#include "clock.h"
#include "config.h"
#include "controls.h"
#include "display.h"
#include "network.h"
#include "storage.h"
#include "web_server.h"
#include <Arduino.h>

namespace {
Settings settings;
Alarm alarmController(settings, saveSettings);
bool showPortal, showNext;
uint32_t nextStarted;

void handleButton(Press press, uint32_t ms) {
    if (press == Press::None) return;
    const auto state = alarmController.state();
    if (state != AlarmState::Idle) {
        if (press == Press::Long) {
            if (!alarmController.stop()) Serial.println("NVS: could not save alarm cancellation");
        } else if (state == AlarmState::Ringing) {
            alarmController.snooze(ms);
        } else if (state == AlarmState::PreAlarm) {
            nextStarted = ms;
            showNext = true;
        }
        return;  // Snooze already shows the remaining time.
    }
    if (wifiState == WifiState::Config) {
        if (press == Press::Long) {
            stopWeb();
            endConfig();
        } else {
            showPortal = !showPortal;
            showNext = false;
            configActivity(ms);
        }
    } else if (press == Press::Long) {
        showPortal = beginConfig();
        showNext = false;
    } else {
        nextStarted = ms;
        showNext = true;
    }
}
}

void setup() {
    beginOutputs();
    beginButton();
    Serial.begin(115200);
    beginClock();
    settings = loadSettings();
    beginDisplay();
    beginNetwork();
}

void loop() {
    readCommands();
    tickNetwork(settings, millis());
    auto ms = millis();
    auto now = time(nullptr);
    alarmController.update(now, clockValid, ms);
    handleButton(pollButton(ms), ms);
    tickWeb(settings, alarmController, millis());
    ms = millis();
    now = time(nullptr);
    alarmController.update(now, clockValid, ms);
    tickOutputs(alarmController, now, ms);
    if (showNext && ms - nextStarted >= 5000) showNext = false;
    updateDisplay(settings, alarmController, now, ms, showPortal, showNext);
    delay(1);
}
