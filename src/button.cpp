#include "controls.h"
#include "config.h"
#include <Arduino.h>

namespace {
bool raw, stable, armed, longReported;
uint32_t changed, pressed;
}

void beginButton() {
    pinMode(kButtonPin, INPUT_PULLUP);
    raw = stable = digitalRead(kButtonPin) == LOW;
    armed = !stable;
    changed = millis();
}

Press pollButton(uint32_t ms) {
    const bool down = digitalRead(kButtonPin) == LOW;
    if (down != raw) {
        raw = down;
        changed = ms;
    }
    if (stable != raw && ms - changed >= kButtonDebounceMs) {
        stable = raw;
        if (stable) {
            pressed = ms;
            longReported = false;
        } else {
            const bool shortPress = armed && !longReported;
            armed = true;
            if (shortPress) return Press::Short;
        }
    }
    if (stable && raw && armed && !longReported && ms - pressed >= kButtonLongMs) {
        longReported = true;
        return Press::Long;
    }
    return Press::None;
}
