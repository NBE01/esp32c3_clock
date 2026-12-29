#include "controls.h"
#include <Arduino.h>

namespace {
Buttons buttons;
constexpr int pins[] = {kSetPin, kPlusPin, kMinusPin};

uint8_t readButtons() {
    uint8_t mask = 0;
    for (unsigned i = 0; i < 3; ++i)
        if (digitalRead(pins[i]) == LOW) mask |= 1U << i;
    return mask;
}
}

void beginButtons() {
    for (int pin : pins) pinMode(pin, INPUT_PULLUP);
    buttons.begin(readButtons());
}

ButtonEvent pollButtons(uint32_t ms, bool alarmActive) { return buttons.poll(readButtons(), ms, alarmActive); }
