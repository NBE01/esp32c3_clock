#include "controls.h"
#include "config.h"
#include <Arduino.h>

namespace {
static_assert(kBuzzerChannel / 2 != kLedChannel / 2, "LEDC timers must be independent");
constexpr unsigned kDutyMax = (1U << kPwmBits) - 1;
constexpr unsigned kNormalCycle = 1000, kNormalOn = 500;
constexpr unsigned kIntermittentCycle = 1500, kIntermittentBurst = 600;
constexpr unsigned kIntermittentPeriod = 200, kIntermittentOn = 100;
constexpr unsigned kEscalateStepMs = 15000;
constexpr unsigned kEscalatePeriods[] = {1400, 1000, 700, 450, 250};
constexpr unsigned kFadeCycle = 2000;
bool buzzTesting, ledTesting;
uint32_t buzzStarted, ledStarted;
AlarmSettings buzzTestSettings, ledTestSettings;
unsigned buzzDuty, ledDuty;

bool buzzerPulse(BuzzerPattern pattern, uint32_t elapsed) {
    switch (pattern) {
        case BuzzerPattern::Normal:
            return elapsed % kNormalCycle < kNormalOn;
        case BuzzerPattern::Intermittent: {
            const auto phase = elapsed % kIntermittentCycle;
            return phase < kIntermittentBurst && phase % kIntermittentPeriod < kIntermittentOn;
        }
        case BuzzerPattern::Escalating: {
            const auto step = min(elapsed / kEscalateStepMs, uint32_t(4));
            return (elapsed - step * kEscalateStepMs) % kEscalatePeriods[step] < 125;
        }
    }
    return false;
}

unsigned ledPercent(const AlarmSettings &settings, uint32_t elapsed) {
    switch (settings.led) {
        case LedPattern::Steady: return settings.brightness;
        case LedPattern::Blink: return elapsed % 1000 < 500 ? settings.brightness : 0;
        case LedPattern::Fade: {
            const auto phase = elapsed % kFadeCycle;
            return settings.brightness * min(phase, kFadeCycle - phase) / (kFadeCycle / 2);
        }
    }
    return 0;
}
}

void beginOutputs() {
    pinMode(kBuzzerPin, OUTPUT);
    pinMode(kLedPin, OUTPUT);
    digitalWrite(kBuzzerPin, LOW);
    digitalWrite(kLedPin, LOW);
    ledcSetup(kBuzzerChannel, kBuzzerHz, kPwmBits);
    ledcSetup(kLedChannel, kLedHz, kPwmBits);
    ledcWrite(kBuzzerChannel, 0);
    ledcWrite(kLedChannel, 0);
    ledcAttachPin(kBuzzerPin, kBuzzerChannel);
    ledcAttachPin(kLedPin, kLedChannel);
}

void testBuzzer(const AlarmSettings &s, uint32_t ms) {
    buzzTestSettings = s;
    buzzStarted = ms;
    buzzTesting = true;
}

void testLed(const AlarmSettings &s, uint32_t ms) {
    ledTestSettings = s;
    ledStarted = ms;
    ledTesting = true;
}

void stopTests() { buzzTesting = ledTesting = false; }

bool buzzerOn() { return buzzDuty != 0; }
bool ledOn() { return ledDuty != 0; }

void tickOutputs(const Alarm &alarm, int64_t now, uint32_t ms) {
    if (ms - buzzStarted >= kBuzzerTestMs) buzzTesting = false;
    if (ms - ledStarted >= kLedTestMs) ledTesting = false;

    bool buzz = false;
    unsigned brightness = 0;
    switch (alarm.state()) {
        case AlarmState::Ringing:
            stopTests();
            buzz = buzzerPulse(alarm.active().buzzer, alarm.elapsed(ms));
            if (alarm.active().ledEnabled) brightness = ledPercent(alarm.active(), alarm.elapsed(ms));
            break;
        case AlarmState::PreAlarm:
            stopTests();
            brightness = alarm.preBrightness(now);
            break;
        case AlarmState::Snooze:
            stopTests();
            break;
        case AlarmState::Idle:
            if (buzzTesting) buzz = buzzerPulse(buzzTestSettings.buzzer, ms - buzzStarted);
            if (ledTesting) brightness = ledPercent(ledTestSettings, ms - ledStarted);
            break;
    }
    const auto newBuzz = buzz ? kDutyMax / 2 : 0;
    const auto newLed = brightness * kDutyMax / 100;
    if (newBuzz != buzzDuty) ledcWrite(kBuzzerChannel, buzzDuty = newBuzz);
    if (newLed != ledDuty) ledcWrite(kLedChannel, ledDuty = newLed);
}
