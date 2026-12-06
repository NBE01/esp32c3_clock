#pragma once

#include "alarm.h"

void beginDisplay();
void updateDisplay(const Settings &settings, const Alarm &alarm, int64_t now,
                   uint32_t ms, bool showPortal, bool showNext);
