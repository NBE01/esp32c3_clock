#include "controls.h"
#include <Arduino.h>
#include <driver/ledc.h>
#include <esp_timer.h>
#include <algorithm>

namespace {
constexpr int kSine[] = {0, 25, 49, 71, 90, 106, 117, 125,
    127, 125, 117, 106, 90, 71, 49, 25,
    0, -25, -49, -71, -90, -106, -117, -125,
    -127, -125, -117, -106, -90, -71, -49, -25};
constexpr int kBias = 1 << (kAudioPwmBits - 1);
constexpr int kBiasRampSamples = 512;  // 64 ms, once per stable USB connection.
constexpr int kDutyScale = 256;      // Fractional duty retained through the waveform multiply.
constexpr int kGainStep = 64;        // At most 24 ms for a full-scale gain change.
constexpr auto kChannel = static_cast<ledc_channel_t>(kAudioChannel);
constexpr auto kSpeedMode = LEDC_LOW_SPEED_MODE;
portMUX_TYPE audioLock = portMUX_INITIALIZER_UNLOCKED;
esp_timer_handle_t sampler;
unsigned samplePeriod;  // Owned by the main loop.
bool powered, powerLost;
int biasProgress, gain, duty, quantizationError;
struct Tone {
    AudioPattern pattern;
    int64_t epoch;
};
Tone requestedTone{}, playingTone{};
int requestedGain;

struct Burst {
    unsigned hz;
    unsigned age;
    unsigned length;
};

Burst burst(AudioPattern pattern, uint32_t elapsed) {
    switch (pattern) {
        case AudioPattern::Pulse: return {680, elapsed % 1000, 380};
        case AudioPattern::DoublePulse: {
            const auto phase = elapsed % 1000;
            return phase < 240 ? Burst{820, phase, 130} : Burst{820, phase - 240, 130};
        }
        case AudioPattern::Rising: {
            const auto phase = elapsed % 1500;
            return phase < 300 ? Burst{520, phase, 270} : Burst{940, phase - 300, 220};
        }
    }
    return {};
}

void writeDuty(int output) {
    if (output == duty) return;
    ledc_set_duty(kSpeedMode, kChannel, output);
    ledc_update_duty(kSpeedMode, kChannel);
    duty = output;
}

int waveformDuty() {
    if (!powered || powerLost) return 0;
    if (digitalRead(kUsbSensePin) == LOW) {
        // Keep the output low until the main loop qualifies USB again, even after a short dip.
        powerLost = true;
        return 0;
    }
    if (biasProgress < kBiasRampSamples) return kBias * ++biasProgress / kBiasRampSamples;
    if (!gain && !requestedGain) return kBias;

    // Fade the old waveform to zero before a pattern or phase change.
    if (!gain) playingTone = requestedTone;
    const bool same = playingTone.pattern == requestedTone.pattern && playingTone.epoch == requestedTone.epoch;
    const int target = same ? requestedGain : 0;
    gain += std::max(-kGainStep, std::min(kGainStep, target - gain));
    if (gain) {
        const auto now = esp_timer_get_time();
        const auto shape = burst(playingTone.pattern, static_cast<uint32_t>((now - playingTone.epoch) / 1000));
        if (shape.age < shape.length) {
            const auto phase = static_cast<uint32_t>(now % 1000000);
            const auto cycle = (phase * shape.hz) % 1000000;
            const int wave = kSine[cycle * 32 / 1000000];
            const auto edge = std::min({shape.age, shape.length - shape.age, 10U});
            const int fractional = wave * gain * static_cast<int>(edge) / (127 * 10);
            // Carry the rounding residual to the next sample. Even a sub-count gain can produce a tone.
            const int sample = fractional + quantizationError;
            const int rounded = (sample + (sample < 0 ? -kDutyScale / 2 : kDutyScale / 2)) / kDutyScale;
            const int swing = static_cast<int>(kMaxAudioSwing);
            const int offset = std::max(-swing, std::min(swing, rounded));
            quantizationError = sample - offset * kDutyScale;
            return kBias + offset;
        }
    }
    quantizationError = 0;
    return kBias;
}

void sample(void *) {
    portENTER_CRITICAL(&audioLock);
    writeDuty(waveformDuty());
    portEXIT_CRITICAL(&audioLock);
}

void setSamplePeriod(unsigned period) {
    if (period == samplePeriod) return;
    if (samplePeriod) esp_timer_stop(sampler);
    samplePeriod = 0;
    if (period && esp_timer_start_periodic(sampler, period) == ESP_OK) samplePeriod = period;
}
}

void beginAudio() {
    digitalWrite(kAudioPin, LOW);
    pinMode(kAudioPin, OUTPUT);
    // Arduino-ESP32 2.x selects the 40 MHz crystal on C3. 10 bits at 62.5 kHz
    // requires at least 64 MHz, so configure the 80 MHz APB clock explicitly.
    ledc_timer_config_t timer{};
    timer.speed_mode = kSpeedMode;
    timer.duty_resolution = static_cast<ledc_timer_bit_t>(kAudioPwmBits);
    timer.timer_num = LEDC_TIMER_0;
    timer.freq_hz = kAudioPwmHz;
    timer.clk_cfg = LEDC_USE_APB_CLK;
    if (ledc_timer_config(&timer) != ESP_OK) return;
    ledc_channel_config_t channel{};
    channel.gpio_num = kAudioPin;
    channel.speed_mode = kSpeedMode;
    channel.channel = kChannel;
    channel.timer_sel = LEDC_TIMER_0;
    if (ledc_channel_config(&channel) != ESP_OK) return;
    esp_timer_create_args_t args{};
    args.callback = sample;
    args.name = "clock-audio";
    args.skip_unhandled_events = true;
    esp_timer_create(&args, &sampler);
}

void startAudioPower() {
    if (!sampler) return;
    portENTER_CRITICAL(&audioLock);
    powered = true;
    portEXIT_CRITICAL(&audioLock);
    setSamplePeriod(kAudioSampleUs);
}

bool audioPowerLost() {
    portENTER_CRITICAL(&audioLock);
    const bool lost = powerLost;
    portEXIT_CRITICAL(&audioLock);
    return lost;
}

void setAudio(AudioPattern pattern, uint16_t level, uint32_t elapsed) {
    if (!sampler) return;
    const auto epoch = level ? esp_timer_get_time() - int64_t(elapsed) * 1000 : 0;
    const auto nextGain = (kMaxAudioSwing * kDutyScale * std::min(level, kMaxAudioLevel) +
        kMaxAudioLevel / 2) / kMaxAudioLevel;
    portENTER_CRITICAL(&audioLock);
    const bool enabled = powered && !powerLost;
    if (enabled) {
        if (nextGain && (!requestedGain || requestedTone.pattern != pattern ||
            epoch > requestedTone.epoch + 1200000 || epoch < requestedTone.epoch - 1200000)) {
            requestedTone = {pattern, epoch};
        }
        requestedGain = static_cast<int>(nextGain);
    }
    const bool fast = biasProgress < kBiasRampSamples || gain || requestedGain;
    portEXIT_CRITICAL(&audioLock);
    if (enabled) setSamplePeriod(fast ? kAudioSampleUs : kAudioIdleSampleUs);
}

void stopAudio() {
    portENTER_CRITICAL(&audioLock);
    powered = powerLost = false;
    requestedGain = gain = 0;
    biasProgress = quantizationError = 0;
    writeDuty(0);
    portEXIT_CRITICAL(&audioLock);
    setSamplePeriod(0);
}

bool audioOn() {
    portENTER_CRITICAL(&audioLock);
    const bool on = powered && !powerLost && (requestedGain || gain);
    portEXIT_CRITICAL(&audioLock);
    return on;
}
