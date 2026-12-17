#include "rgb_control.h"

uint8_t rgbDuty(uint8_t color, uint8_t brightnessPercent) {
    const unsigned duty = (static_cast<unsigned>(color) * brightnessPercent + 50) / 100;
    return duty > 255 ? 255 : static_cast<uint8_t>(duty);
}

uint8_t rgbPatternPercent(const RgbSettings &rgb, uint32_t elapsed) {
    switch (rgb.pattern) {
        case LedPattern::Steady: return rgb.brightness;
        case LedPattern::Blink:
            return static_cast<uint8_t>(elapsed % 1000 < 500 ? rgb.brightness : 0);
        case LedPattern::Fade: {
            const uint32_t phase = elapsed % 2000;
            const uint32_t factor = phase < 2000 - phase ? phase : 2000 - phase;
            return static_cast<uint8_t>(
                static_cast<unsigned>(rgb.brightness) * factor / 1000);
        }
    }
    return 0;
}

uint8_t rgbPrePercent(const RgbSettings &rgb, int64_t now, int64_t at) {
    if (!rgb.enabled || !rgb.preEnabled || !rgb.preMinutes) return 0;
    const int64_t duration = static_cast<int64_t>(rgb.preMinutes) * 60;
    int64_t progress = duration - (at - now);
    if (progress < 0) progress = 0;
    if (progress > duration) progress = duration;
    return static_cast<uint8_t>(
        static_cast<int64_t>(rgb.brightness) * progress / duration);
}
