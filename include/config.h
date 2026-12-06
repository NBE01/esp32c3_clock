#pragma once

constexpr int kSdaPin = 6;  // XIAO D4
constexpr int kSclPin = 7;  // XIAO D5
// 0: SSD1306 128x64, 1: SH1106 128x64, 2: SSD1306 128x32
#define OLED_MODEL 0
// 0 automatically selects 0x3C or 0x3D; otherwise specify a 7-bit address.
constexpr unsigned char kOledAddress = 0;
constexpr const char *kTimezone = "JST-9";

constexpr int kBuzzerPin = 3;  // D1
constexpr int kLedPin = 4;     // D2
constexpr int kButtonPin = 5;  // D3
constexpr unsigned kI2cHz = 100000;
constexpr unsigned kBuzzerHz = 2000;
constexpr unsigned kLedHz = 1000;
// Arduino-ESP32 2.x LEDC channels share a timer in pairs.
constexpr unsigned kBuzzerChannel = 0;
constexpr unsigned kLedChannel = 2;
constexpr unsigned kPwmBits = 8;
constexpr unsigned kButtonDebounceMs = 30;
constexpr unsigned kButtonLongMs = 3000;
constexpr unsigned kBuzzerTestMs = 3000;
constexpr unsigned kLedTestMs = 5000;
constexpr unsigned kConfigTimeoutMs = 300000;
constexpr const char *kFirmwareVersion = "1.0.0";
