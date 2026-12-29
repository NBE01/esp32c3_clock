#pragma once

constexpr int kTranslatorOePin = 2;  // D0, active low; external pull-up to VA
constexpr int kSetPin = 3;           // D1
constexpr int kPlusPin = 4;          // D2
constexpr int kMinusPin = 5;         // D3
constexpr int kAudioPin = 6;         // D4
constexpr int kUsbSensePin = 7;      // D5
constexpr int kMatrixDataPin = 21;   // D6
constexpr int kMatrixClockPin = 20;  // D7
constexpr int kMatrixCsPin = 10;     // D10
constexpr unsigned kMatrixModules = 4;
constexpr bool kMatrixRotate180 = false;
constexpr bool kMatrixReverseColumns = true;
constexpr int kMatrixTextOffset = 0;

// Provisional ceilings pending current and waveform measurements.
constexpr unsigned kMaxIntensity = 3;
constexpr unsigned kAudioPwmHz = 62500;
constexpr unsigned kAudioChannel = 0;
constexpr unsigned kAudioPwmBits = 10;
constexpr unsigned kMaxAudioSwing = 48;  // Peak PWM counts out of 1024
constexpr unsigned kAudioSampleUs = 125;
constexpr unsigned kAudioIdleSampleUs = 1000;
constexpr unsigned kUsbStableMs = 250;
constexpr unsigned kUsbLossMs = 30;
constexpr unsigned kButtonDebounceMs = 30;
constexpr unsigned kButtonLongMs = 3000;
constexpr unsigned kAudioTestMs = 3000;
constexpr unsigned kLedTestMs = 5000;
constexpr unsigned kConfigTimeoutMs = 300000;
constexpr const char *kTimezone = "JST-9";
constexpr const char *kFirmwareVersion = "2.0.0";

constexpr int kUsedGpio[] = {kTranslatorOePin, kSetPin, kPlusPin, kMinusPin, kAudioPin,
    kUsbSensePin, kMatrixDataPin, kMatrixClockPin, kMatrixCsPin};

constexpr bool uniqueGpio(unsigned index = 0, unsigned used = 0) {
    return index == sizeof kUsedGpio / sizeof *kUsedGpio ||
        (!(used & (1U << kUsedGpio[index])) &&
         uniqueGpio(index + 1, used | (1U << kUsedGpio[index])));
}
static_assert(uniqueGpio(), "GPIO assignments must be unique");
static_assert(kMaxIntensity <= 15, "Invalid intensity ceiling");
static_assert(kMaxAudioSwing * 256 <= 12 * (1U << kAudioPwmBits), "Audio ceiling exceeds the original swing");
