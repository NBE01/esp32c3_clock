#include "Arduino.h"
#include "MD_MAX72xx.h"
#include "esp_timer.h"
#include "display.h"
#include "network.h"
#include <algorithm>
#include <cassert>
#include <iterator>

bool clockValid = true;
WifiState wifiState = WifiState::Off;
char apSsid[15] = {};
char apPassword[13] = {};

namespace {
int modes[22] = {}, pins[22] = {};
unsigned matrixBegins, scanWrites, webStops, wifiStops, syncRequests;
bool matrixOff;
int intensity;
uint8_t columns[kMatrixModules * 8] = {};
unsigned pwmDuty, samplePeriod;
int64_t nowUs = 1000000;
esp_timer_create_args_t timerConfig{};

bool save(const Settings &) { return true; }

void runSamples(unsigned count) {
    assert(samplePeriod == kAudioSampleUs);
    for (unsigned i = 0; i < count; ++i) {
        nowUs += samplePeriod;
        timerConfig.callback(nullptr);
    }
}

struct ToneStats {
    unsigned high, low, cycles;
};

ToneStats measureTone(uint8_t volume) {
    nowUs = 1000000;
    setAudio(AudioPattern::Pulse, volume, 0);
    runSamples(160);
    ToneStats result{0, 256, 0};
    bool positive = false;
    for (unsigned i = 0; i < 800; ++i) {
        runSamples(1);
        result.high = std::max(result.high, pwmDuty);
        result.low = std::min(result.low, pwmDuty);
        if (!positive && pwmDuty > 128) ++result.cycles;
        positive = pwmDuty > 128;
    }
    stopAudio();
    return result;
}
}

void pinMode(int pin, int mode) { modes[pin] = mode; }
int digitalRead(int pin) { return pins[pin]; }
void digitalWrite(int pin, int level) { pins[pin] = level; }
void stopWeb() { ++webStops; }
void suspendNetwork() { ++wifiStops; }
void requestSync() { ++syncRequests; }

unsigned ledcSetup(unsigned channel, unsigned frequency, unsigned bits) {
    assert(channel == kAudioChannel && frequency == kAudioPwmHz && bits == kAudioPwmBits);
    return frequency;
}
void ledcAttachPin(int pin, unsigned channel) {
    assert(pin == kAudioPin && channel == kAudioChannel && !pwmDuty);
}
void ledcWrite(unsigned channel, unsigned duty) {
    assert(channel == kAudioChannel && duty < 256);
    pwmDuty = duty;
}

int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out) {
    timerConfig = *args;
    *out = &timerConfig;
    return ESP_OK;
}
int esp_timer_start_periodic(esp_timer_handle_t timer, unsigned us) {
    assert(timer == &timerConfig && !samplePeriod);
    samplePeriod = us;
    return ESP_OK;
}
int esp_timer_stop(esp_timer_handle_t timer) {
    assert(timer == &timerConfig && samplePeriod);
    samplePeriod = 0;
    return ESP_OK;
}
int64_t esp_timer_get_time() { return nowUs; }

MD_MAX72XX::MD_MAX72XX(moduleType_t type, int data, int clock, int cs, unsigned count) {
    assert(type == FC16_HW && data == 21 && clock == 20 && cs == 10 && count == 4);
}
bool MD_MAX72XX::begin() {
    assert(digitalRead(kTranslatorOePin) == HIGH);
    ++matrixBegins;
    return true;
}
void MD_MAX72XX::control(controlRequest_t mode, int value) {
    assert(digitalRead(kTranslatorOePin) == LOW);
    if (mode == SCANLIMIT) {
        assert(value == 7);
        ++scanWrites;
    }
    if (mode == SHUTDOWN) matrixOff = value == ON;
    if (mode == INTENSITY) intensity = value;
}
void MD_MAX72XX::clear() { memset(columns, 0, sizeof columns); }
void MD_MAX72XX::setColumn(int column, uint8_t bits) { columns[column] = bits; }

void hardwareLogic() {
    beginDisplay();
    beginPower();
    beginAudio();
    assert(pins[kTranslatorOePin] == HIGH && modes[kUsbSensePin] == INPUT && modes[kMatrixCsPin] == INPUT);
    assert(!pwmDuty && !samplePeriod);
    setAudio(AudioPattern::Pulse, 0, 0);
    assert(!pwmDuty && !samplePeriod);

    pins[kUsbSensePin] = HIGH;
    const auto quiet = measureTone(25);
    const auto loud = measureTone(100);
    assert(loud.high - loud.low == 2 * kMaxAudioSwing);
    assert(quiet.high - quiet.low < loud.high - loud.low);
    assert(quiet.cycles == loud.cycles && loud.cycles >= 67 && loud.cycles <= 69);

    Settings settings;
    Alarm alarm(settings, save);
    AlarmEditor editor;
    constexpr int64_t due = 1767218400;  // 2026-01-01 07:00 JST.
    settings.alarm.enabled = 1;
    settings.alarm.onceAt = due;
    settings.alarm.brightness = kMaxIntensity;
    settings.alarm.audioPreEnabled = 1;
    settings.alarm.audioPreMinutes = 10;
    settings.alarm.volume = 100;

    pins[kUsbSensePin] = HIGH;
    tickPower(0);
    tickPower(249);
    assert(!usbPowered() && !matrixBegins);
    tickPower(250);
    assert(usbPowered() && matrixBegins == 1 && scanWrites == 1 && syncRequests == 1 && matrixOff);
    alarm.update(due - 450, true, 250);
    updateDisplay(settings, alarm, editor, due - 450, 250, nullptr, false);
    assert(!matrixOff && intensity == 0);
    assert(std::all_of(std::begin(columns), std::end(columns), [](uint8_t x) { return x == 255; }));
    tickAudio(alarm, due - 450, 250);
    runSamples(160);
    assert(pwmDuty && audioOn());
    pins[kUsbSensePin] = LOW;
    runSamples(1);
    assert(!pwmDuty);
    tickPower(260);
    assert(!usbPowered() && pins[kTranslatorOePin] == HIGH && modes[kMatrixDataPin] == INPUT);
    assert(!samplePeriod && !pwmDuty && !audioOn() && !webStops);
    tickPower(290);
    assert(webStops == 1 && wifiStops == 1);
    pins[kUsbSensePin] = HIGH;
    tickPower(300);
    tickPower(550);
    assert(usbPowered() && matrixBegins == 1 && scanWrites == 2 && syncRequests == 2 && matrixOff);
    alarm.update(due - 150, true, 550);
    updateDisplay(settings, alarm, editor, due - 150, 550, nullptr, false);
    assert(!matrixOff && intensity == 2);
    tickAudio(alarm, due - 150, 550);
    runSamples(96);
    assert(audioOn());

    assert(alarm.stop());
    tickAudio(alarm, due - 150, 551);
    runSamples(96);
    tickAudio(alarm, due - 150, 563);
    assert(!samplePeriod && !pwmDuty);
    updateDisplay(settings, alarm, editor, due - 150, 563, nullptr, false);
    assert(matrixOff);
    settings.displayEnabled = 1;
    updateDisplay(settings, alarm, editor, due - 150, 564, nullptr, false);
    assert(!matrixOff && intensity == settings.displayBrightness);

    pins[kUsbSensePin] = LOW;
    tickPower(570);
    pins[kUsbSensePin] = HIGH;
    tickPower(571);
    tickPower(820);
    assert(!usbPowered() && pins[kTranslatorOePin] == HIGH && webStops == 1);
    tickPower(821);
    assert(usbPowered() && scanWrites == 3 && matrixBegins == 1 && wifiStops == 1 && syncRequests == 2);
}
