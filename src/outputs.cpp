#include "controls.h"
#include "config.h"
#include "rgb_control.h"
#include <Arduino.h>

namespace {
static_assert(kBuzzerChannel / 2 != kLedChannel / 2, "LEDC timers must be independent");
static_assert(kBuzzerChannel == 0 && kLedChannel == 2 &&
    kRgbRChannel == 3 && kRgbGChannel == 4 && kRgbBChannel == 5,
    "LEDC channel assignments must remain unchanged");
static_assert(kLedChannel / 2 == kRgbRChannel / 2,
    "LED and RGB R share timer1 and must use the same Hz/bit depth");
static_assert(kRgbGChannel / 2 == kRgbBChannel / 2,
    "RGB G and RGB B share timer2 and must use the same Hz/bit depth");
static_assert(kRgbGChannel / 2 != kLedChannel / 2,
    "RGB G/B timer must differ from the LED/R timer");
static_assert(kLedHz == kRgbHz, "LED and RGB channels share a timer frequency");
constexpr unsigned kDutyMax = (1U << kPwmBits) - 1;
constexpr unsigned kNormalCycle = 1000, kNormalOn = 500;
constexpr unsigned kIntermittentCycle = 1500, kIntermittentBurst = 600;
constexpr unsigned kIntermittentPeriod = 200, kIntermittentOn = 100;
constexpr unsigned kEscalateStepMs = 15000;
constexpr unsigned kEscalatePeriods[] = {1400, 1000, 700, 450, 250};
constexpr unsigned kFadeCycle = 2000;
bool buzzTesting, ledTesting, rgbTesting;
uint32_t buzzStarted, ledStarted, rgbStarted;
AlarmSettings buzzTestSettings, ledTestSettings;
RgbSettings rgbTestSettings;
unsigned buzzDuty, ledDuty;
uint8_t rgbRedDuty, rgbGreenDuty, rgbBlueDuty;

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
    pinMode(kRgbRPin, OUTPUT);
    pinMode(kRgbGPin, OUTPUT);
    pinMode(kRgbBPin, OUTPUT);
    digitalWrite(kRgbRPin, LOW);
    digitalWrite(kRgbGPin, LOW);
    digitalWrite(kRgbBPin, LOW);
    ledcSetup(kRgbRChannel, kRgbHz, kPwmBits);
    ledcSetup(kRgbGChannel, kRgbHz, kPwmBits);
    ledcSetup(kRgbBChannel, kRgbHz, kPwmBits);
    ledcWrite(kRgbRChannel, 0);
    ledcWrite(kRgbGChannel, 0);
    ledcWrite(kRgbBChannel, 0);
    ledcAttachPin(kRgbRPin, kRgbRChannel);
    ledcAttachPin(kRgbGPin, kRgbGChannel);
    ledcAttachPin(kRgbBPin, kRgbBChannel);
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

void testRgb(const RgbSettings &s, uint32_t ms) {
    rgbTestSettings = s;
    rgbStarted = ms;
    rgbTesting = true;
}

void stopTests() { buzzTesting = ledTesting = rgbTesting = false; }

bool buzzerOn() { return buzzDuty != 0; }
bool ledOn() { return ledDuty != 0; }
bool rgbOn() { return rgbRedDuty != 0 || rgbGreenDuty != 0 || rgbBlueDuty != 0; }

void tickOutputs(const Alarm &alarm, int64_t now, uint32_t ms) {
    if (ms - buzzStarted >= kBuzzerTestMs) buzzTesting = false;
    if (ms - ledStarted >= kLedTestMs) ledTesting = false;
    if (ms - rgbStarted >= kRgbTestMs) rgbTesting = false;

    bool buzz = false;
    unsigned brightness = 0;
    uint8_t rgbPercent = 0;
    const RgbSettings *rgbConfig = &alarm.rgb();
    switch (alarm.state()) {
        case AlarmState::Ringing:
            stopTests();
            buzz = buzzerPulse(alarm.active().buzzer, alarm.elapsed(ms));
            if (alarm.active().ledEnabled) brightness = ledPercent(alarm.active(), alarm.elapsed(ms));
            // RGB uses current settings; active() snapshot does not include RGB.
            if (alarm.rgb().enabled) rgbPercent = rgbPatternPercent(alarm.rgb(), alarm.elapsed(ms));
            break;
        case AlarmState::PreAlarm:
            stopTests();
            brightness = alarm.preBrightness(now);
            rgbPercent = alarm.rgbPreBrightness(now);
            break;
        case AlarmState::Snooze:
            stopTests();
            break;
        case AlarmState::Idle:
            if (buzzTesting) buzz = buzzerPulse(buzzTestSettings.buzzer, ms - buzzStarted);
            if (ledTesting) brightness = ledPercent(ledTestSettings, ms - ledStarted);
            if (rgbTesting) {
                rgbPercent = rgbPatternPercent(rgbTestSettings, ms - rgbStarted);
                rgbConfig = &rgbTestSettings;
            }
            break;
    }
    const auto newBuzz = buzz ? kDutyMax / 2 : 0;
    const auto newLed = brightness * kDutyMax / 100;
    const uint8_t newRed = rgbDuty(rgbConfig->red, rgbPercent);
    const uint8_t newGreen = rgbDuty(rgbConfig->green, rgbPercent);
    const uint8_t newBlue = rgbDuty(rgbConfig->blue, rgbPercent);
    if (newBuzz != buzzDuty) ledcWrite(kBuzzerChannel, buzzDuty = newBuzz);
    if (newLed != ledDuty) ledcWrite(kLedChannel, ledDuty = newLed);
    if (newRed != rgbRedDuty) ledcWrite(kRgbRChannel, rgbRedDuty = newRed);
    if (newGreen != rgbGreenDuty) ledcWrite(kRgbGChannel, rgbGreenDuty = newGreen);
    if (newBlue != rgbBlueDuty) ledcWrite(kRgbBChannel, rgbBlueDuty = newBlue);
}
