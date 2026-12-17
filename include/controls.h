#pragma once

#include "alarm.h"

enum class Press { None, Short, Long };
void beginButton();
Press pollButton(uint32_t ms);
void beginOutputs();
void tickOutputs(const Alarm &alarm, int64_t now, uint32_t ms);
void testBuzzer(const AlarmSettings &settings, uint32_t ms);
void testLed(const AlarmSettings &settings, uint32_t ms);
void testRgb(const RgbSettings &settings, uint32_t ms);
void stopTests();
bool buzzerOn();
bool ledOn();
bool rgbOn();
