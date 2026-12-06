#pragma once

#include <stdint.h>

extern bool clockValid;
void beginClock();
void readCommands();
bool setClock(int64_t epoch);
