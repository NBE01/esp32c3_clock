#pragma once

#include "settings.h"

uint8_t rgbDuty(uint8_t color, uint8_t brightnessPercent);
uint8_t rgbPatternPercent(const RgbSettings &rgb, uint32_t elapsed);
uint8_t rgbPrePercent(const RgbSettings &rgb, int64_t now, int64_t at);
