#include "controls.h"

namespace {
bool audioTesting, ledTesting;
uint32_t audioStarted, ledStarted;
AlarmSettings audioTestSettings, ledTestSettings;
}

void testAudio(const AlarmSettings &s, uint32_t ms) {
    audioTestSettings = s;
    audioStarted = ms;
    audioTesting = true;
}

void testLed(const AlarmSettings &s, uint32_t ms) {
    ledTestSettings = s;
    ledStarted = ms;
    ledTesting = true;
}

void stopTests() { audioTesting = ledTesting = false; }

void tickAudio(const Alarm &alarm, int64_t now, uint32_t ms) {
    if (alarm.state() != AlarmState::Idle) stopTests();
    if (audioTesting && ms - audioStarted >= kAudioTestMs) audioTesting = false;
    if (audioTesting) {
        setAudio(audioTestSettings.audio, audioTestSettings.volume, ms - audioStarted);
    } else {
        const auto elapsed = alarm.state() == AlarmState::PreAlarm ? alarm.preElapsedMs(now) : alarm.elapsed(ms);
        setAudio(alarm.active().audio, alarm.volume(now), elapsed);
    }
}

int lightLevel(const Alarm &alarm, int64_t now, uint32_t ms) {
    if (ledTesting && ms - ledStarted >= kLedTestMs) ledTesting = false;
    return ledTesting && alarm.state() == AlarmState::Idle ? ledTestSettings.brightness : alarm.brightness(now);
}
