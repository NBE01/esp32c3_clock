#pragma once

#include "controls.h"

void beginDisplay();
void enableDisplay();
void disableDisplay();
void startPortalScroll(uint32_t ms);
void updateDisplay(const Settings &settings, const Alarm &alarm, const AlarmEditor &editor,
    int64_t now, uint32_t ms, const char *notice, bool showNext);
