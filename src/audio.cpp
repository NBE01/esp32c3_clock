#include "controls.h"
#include <Arduino.h>
#include <esp_timer.h>
#include <algorithm>

namespace {
constexpr int kSine[] = {0, 25, 49, 71, 90, 106, 117, 125,
    127, 125, 117, 106, 90, 71, 49, 25,
    0, -25, -49, -71, -90, -106, -117, -125,
    -127, -125, -117, -106, -90, -71, -49, -25};
constexpr int kBias = 1 << (kAudioPwmBits - 1);
constexpr int kEnvelopeSamples = 96;  // 12 ms to raise or lower the bias.
portMUX_TYPE audioLock = portMUX_INITIALIZER_UNLOCKED;
esp_timer_handle_t sampler;
bool running;
int envelope, duty;
uint8_t targetVolume;
AudioPattern currentPattern;
int64_t patternEpoch;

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

void sample(void *) {
    const auto now = esp_timer_get_time();
    portENTER_CRITICAL(&audioLock);
    if (digitalRead(kUsbSensePin) == LOW) {
        // The sampler can observe a falling supply while the main loop is servicing Wi-Fi.
        targetVolume = 0;
        envelope = 0;
    }
    envelope = targetVolume ? std::min(envelope + 1, kEnvelopeSamples) : std::max(envelope - 1, 0);
    int output = kBias * envelope / kEnvelopeSamples;
    if (targetVolume) {
        const auto shape = burst(currentPattern, static_cast<uint32_t>((now - patternEpoch) / 1000));
        if (shape.age < shape.length) {
            const auto phase = static_cast<uint32_t>(now % 1000000);
            const int wave = kSine[(phase * shape.hz * uint64_t(32) / 1000000) % 32];
            const auto edge = std::min({shape.age, shape.length - shape.age, 10U});
            const int swing = (kMaxAudioSwing * targetVolume + 50) / 100;
            output += wave * swing * static_cast<int>(edge) * envelope / (127 * 10 * kEnvelopeSamples);
        }
    }
    if (output != duty) {
        ledcWrite(kAudioChannel, output);
        duty = output;
    }
    portEXIT_CRITICAL(&audioLock);
}
}

void beginAudio() {
    digitalWrite(kAudioPin, LOW);
    pinMode(kAudioPin, OUTPUT);
    if (!ledcSetup(kAudioChannel, kAudioPwmHz, kAudioPwmBits)) return;
    esp_timer_create_args_t args{};
    args.callback = sample;
    args.name = "clock-audio";
    args.skip_unhandled_events = true;
    if (esp_timer_create(&args, &sampler) != ESP_OK) return;
    ledcWrite(kAudioChannel, 0);
    ledcAttachPin(kAudioPin, kAudioChannel);
}

void setAudio(AudioPattern pattern, uint8_t volume, uint32_t elapsed) {
    if (!sampler || (!running && !volume)) return;
    const auto now = esp_timer_get_time();
    portENTER_CRITICAL(&audioLock);
    const auto epoch = now - int64_t(elapsed) * 1000;
    if (!targetVolume || currentPattern != pattern ||
        epoch > patternEpoch + 1200000 || epoch < patternEpoch - 1200000) patternEpoch = epoch;
    targetVolume = std::min<uint8_t>(volume, 100);
    currentPattern = pattern;
    const bool silent = !envelope && !volume;
    portEXIT_CRITICAL(&audioLock);
    if (!running) {
        running = esp_timer_start_periodic(sampler, kAudioSampleUs) == ESP_OK;
    } else if (silent) {
        stopAudio();
    }
}

void stopAudio() {
    if (running) esp_timer_stop(sampler);
    running = false;
    portENTER_CRITICAL(&audioLock);
    targetVolume = 0;
    envelope = 0;
    if (duty) ledcWrite(kAudioChannel, 0);
    duty = 0;
    portEXIT_CRITICAL(&audioLock);
}

bool audioOn() {
    portENTER_CRITICAL(&audioLock);
    const bool on = targetVolume > 0 && running;
    portEXIT_CRITICAL(&audioLock);
    return on;
}
