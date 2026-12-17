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
constexpr int kRgbRPin = 21;   // D6, also UART0 TX (boot ROM may briefly drive it)
constexpr int kRgbGPin = 20;   // D7, also UART0 RX
constexpr int kRgbBPin = 10;   // D10
// The selected PlatformIO board (seeed_xiao_esp32c3) passes
// -DARDUINO_USB_MODE=1 and -DARDUINO_USB_CDC_ON_BOOT=1, so Serial is native
// USB CDC rather than UART0 on GPIO20/21 (used here for RGB PWM).
#if defined(ARDUINO_ARCH_ESP32) && (ARDUINO_USB_CDC_ON_BOOT != 1)
#error "RGB PWM requires native USB CDC Serial (ARDUINO_USB_CDC_ON_BOOT=1)."
#endif
constexpr unsigned kI2cHz = 100000;
constexpr unsigned kBuzzerHz = 2000;
constexpr unsigned kLedHz = 1000;
constexpr unsigned kRgbHz = 1000;
// Arduino-ESP32 2.x LEDC channels share a timer in pairs: ch0/1 timer0
// (buzzer 2000 Hz), ch2/3 timer1 (LED and RGB R, both 1000 Hz/8-bit),
// ch4/5 timer2 (RGB G and B, both 1000 Hz/8-bit).
constexpr unsigned kBuzzerChannel = 0;
constexpr unsigned kLedChannel = 2;
constexpr unsigned kRgbRChannel = 3;
constexpr unsigned kRgbGChannel = 4;
constexpr unsigned kRgbBChannel = 5;
constexpr unsigned kPwmBits = 8;
constexpr unsigned kButtonDebounceMs = 30;
constexpr unsigned kButtonLongMs = 3000;
constexpr unsigned kBuzzerTestMs = 3000;
constexpr unsigned kLedTestMs = 5000;
constexpr unsigned kRgbTestMs = 5000;
constexpr unsigned kConfigTimeoutMs = 300000;
constexpr const char *kFirmwareVersion = "1.0.0";
