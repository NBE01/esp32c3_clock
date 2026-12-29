#include "controls.h"
#include "display.h"
#include "network.h"
#include "web_server.h"
#include <Arduino.h>

namespace {
UsbPower usb;
bool lowTiming, networkSuspended = true;
uint32_t lowStarted;
}

void beginPower() { pinMode(kUsbSensePin, INPUT); }

bool usbPowered() { return usb.present(); }

void tickPower(uint32_t ms) {
    const bool high = digitalRead(kUsbSensePin) == HIGH && !audioPowerLost();
    if (usb.update(high, ms)) {
        if (usbPowered()) {
            startAudioPower();
            enableDisplay();
            if (networkSuspended) requestSync();
            networkSuspended = false;
        } else {
            disableDisplay();
            stopAudio();
            stopTests();
        }
    }
    if (high) {
        lowTiming = false;
    } else if (!lowTiming) {
        lowStarted = ms;
        lowTiming = true;
    } else if (!networkSuspended && ms - lowStarted >= kUsbLossMs) {
        stopWeb();
        suspendNetwork();
        networkSuspended = true;
    }
}
