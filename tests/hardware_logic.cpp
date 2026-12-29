#include "Arduino.h"
#include "MD_MAX72xx.h"
#include "esp_timer.h"
#include "display.h"
#include "network.h"
#include <driver/ledc.h>
#include <algorithm>
#include <cassert>
#include <iterator>

bool clockValid = true;
WifiState wifiState = WifiState::Off;
char apSsid[15] = {};
char apPassword[13] = {};

static_assert(kTranslatorOePin == 2 && kSetPin == 3 && kPlusPin == 4 && kMinusPin == 5 &&
    kAudioPin == 6 && kUsbSensePin == 7 && kMatrixDataPin == 21 && kMatrixClockPin == 20 &&
    kMatrixCsPin == 10, "The soldered board pinout must be preserved");

namespace {
int modes[22] = {}, pins[22] = {};
unsigned matrixBegins, scanWrites, webStops, wifiStops, syncRequests;
bool matrixOff;
int intensity;
uint8_t columns[kMatrixModules * 8] = {};
unsigned pwmDuty, samplePeriod;
constexpr unsigned kBias = 1U << (kAudioPwmBits - 1);
int64_t nowUs = 1000000;
esp_timer_create_args_t timerConfig{};

bool save(const Settings &) { return true; }

void runSamples(unsigned count) {
    assert(samplePeriod);
    for (unsigned i = 0; i < count; ++i) {
        nowUs += samplePeriod;
        timerConfig.callback(nullptr);
    }
}

struct ToneStats {
    unsigned high, low, cycles;
};

ToneStats measureTone(uint16_t level) {
    nowUs = 1000000;
    startAudioPower();
    setAudio(AudioPattern::Pulse, level, 0);
    runSamples(800);
    ToneStats result{0, 2 * kBias, 0};
    bool positive = false;
    for (unsigned i = 0; i < 800; ++i) {
        runSamples(1);
        result.high = std::max(result.high, pwmDuty);
        result.low = std::min(result.low, pwmDuty);
        if (!positive && pwmDuty > kBias) ++result.cycles;
        positive = pwmDuty > kBias;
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

int ledc_timer_config(const ledc_timer_config_t *timer) {
    assert(timer->speed_mode == LEDC_LOW_SPEED_MODE && timer->timer_num == LEDC_TIMER_0);
    assert(timer->freq_hz == 62500 && timer->duty_resolution == LEDC_TIMER_10_BIT);
    assert(timer->clk_cfg == LEDC_USE_APB_CLK);
    return ESP_OK;
}
int ledc_channel_config(const ledc_channel_config_t *channel) {
    assert(channel->gpio_num == 6 && channel->channel == LEDC_CHANNEL_0 && !pwmDuty);
    assert(channel->speed_mode == LEDC_LOW_SPEED_MODE && channel->timer_sel == LEDC_TIMER_0);
    return ESP_OK;
}
int ledc_set_duty(ledc_mode_t mode, ledc_channel_t channel, unsigned duty) {
    assert(mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_0);
    assert(duty <= kBias + kMaxAudioSwing);
    pwmDuty = duty;
    return ESP_OK;
}
int ledc_update_duty(ledc_mode_t mode, ledc_channel_t channel) {
    assert(mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_0);
    return ESP_OK;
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
    const auto mute = measureTone(0);
    const auto veryQuiet = measureTone(kAudioLevelPerPercent);
    const auto quiet = measureTone(25 * kAudioLevelPerPercent);
    const auto loud = measureTone(UINT16_MAX);  // Even out-of-range callers cannot raise the ceiling.
    assert(mute.high == kBias && mute.low == kBias);
    assert(veryQuiet.high > kBias && veryQuiet.low < kBias);
    assert(veryQuiet.high - veryQuiet.low <= 2);
    assert(loud.high == kBias + kMaxAudioSwing && loud.low == kBias - kMaxAudioSwing);
    assert(quiet.high - quiet.low == kMaxAudioSwing / 2);
    assert(quiet.cycles == loud.cycles && loud.cycles >= 67 && loud.cycles <= 69);

    startAudioPower();
    setAudio(AudioPattern::Pulse, kMaxAudioLevel, 0);
    runSamples(800);
    setAudio(AudioPattern::DoublePulse, kMaxAudioLevel, 0);
    runSamples(192);  // Old tone faded to the center before the new one begins.
    assert(pwmDuty == kBias && audioOn());
    runSamples(192);
    assert(pwmDuty != kBias);
    setAudio(AudioPattern::DoublePulse, 0, 48);
    runSamples(192);
    setAudio(AudioPattern::DoublePulse, 0, 72);
    assert(pwmDuty == kBias && !audioOn() && samplePeriod == kAudioIdleSampleUs);
    stopAudio();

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
    runSamples(800);
    assert(pwmDuty && audioOn() && samplePeriod == kAudioSampleUs);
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
    runSamples(800);
    assert(audioOn());

    assert(alarm.stop());
    tickAudio(alarm, due - 150, 551);
    runSamples(192);
    tickAudio(alarm, due - 150, 563);
    assert(samplePeriod == kAudioIdleSampleUs && pwmDuty == kBias && !audioOn());
    updateDisplay(settings, alarm, editor, due - 150, 563, nullptr, false);
    assert(matrixOff);
    settings.displayEnabled = 1;
    updateDisplay(settings, alarm, editor, due - 150, 564, nullptr, false);
    assert(!matrixOff && intensity == settings.displayBrightness);

    pins[kUsbSensePin] = LOW;
    runSamples(1);  // A dip caught only by the idle sampler also forces requalification.
    assert(audioPowerLost() && !pwmDuty);
    pins[kUsbSensePin] = HIGH;
    runSamples(1);
    assert(!pwmDuty);
    tickPower(570);
    tickPower(571);
    tickPower(820);
    assert(!usbPowered() && pins[kTranslatorOePin] == HIGH && webStops == 1);
    tickPower(821);
    assert(usbPowered() && scanWrites == 3 && matrixBegins == 1 && wifiStops == 1 && syncRequests == 2);

    // A natural pre-alarm to ringing transition keeps the same audio phase at the deadline.
    constexpr auto nextDue = due + 86400;
    settings.alarm.enabled = 1;
    settings.alarm.onceAt = nextDue;
    alarm.update(nextDue - 1, true, 1000);
    nowUs = 2000000;
    tickAudio(alarm, nextDue - 1, 1000);
    runSamples(8000);
    alarm.update(nextDue, true, 2000);
    tickAudio(alarm, nextDue, 2000);
    unsigned peak = 0;
    for (unsigned i = 0; i < 128; ++i) {
        runSamples(1);
        peak = std::max(peak, pwmDuty);
    }
    assert(alarm.state() == AlarmState::Ringing && peak == kBias + kMaxAudioSwing);
    stopAudio();
}
