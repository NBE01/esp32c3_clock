#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <initializer_list>

enum { LOW, HIGH, INPUT, OUTPUT, INPUT_PULLUP };
void pinMode(int pin, int mode);
int digitalRead(int pin);
void digitalWrite(int pin, int state);
unsigned ledcSetup(unsigned channel, unsigned frequency, unsigned bits);
void ledcAttachPin(int pin, unsigned channel);
void ledcWrite(unsigned channel, unsigned duty);

using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
inline void portENTER_CRITICAL(portMUX_TYPE *) {}
inline void portEXIT_CRITICAL(portMUX_TYPE *) {}

#ifdef _WIN32
inline void localtime_r(const time_t *at, tm *out) { localtime_s(out, at); }
#endif
