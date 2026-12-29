#pragma once

#include "config.h"
#include <stddef.h>
#include <stdint.h>

enum class AudioPattern : uint8_t { Pulse, DoublePulse, Rising };

constexpr int64_t kMinManualEpoch = 1704034800;  // 2024-01-01 00:00 JST
constexpr int64_t kEndManualEpoch = 2145884400;  // 2038-01-01 00:00 JST
constexpr uint32_t kMinuteMs = 60000;
constexpr uint8_t kMaxSnoozes = 5;
constexpr uint32_t kSettingsVersion = 2;

struct AlarmRegistration {
    int64_t onceAt = 0;
    uint8_t enabled = 0;
    uint8_t hour = 7;
    uint8_t minute = 0;
    uint8_t weekly = 0;
    uint8_t days = 0x3e;  // Monday to Friday, Sunday is bit 0.
};

struct AlarmSettings : AlarmRegistration {
    uint8_t snoozeEnabled = 1;
    uint8_t snoozeMinutes = 5;
    uint8_t ringMinutes = 5;
    uint8_t ledEnabled = 1;
    uint8_t brightness = kMaxIntensity ? 1 : 0;  // Zero intensity is minimum, not off.
    uint8_t preEnabled = 1;
    uint8_t preMinutes = 10;
    uint8_t audioEnabled = 1;
    uint8_t volume = 25;     // Percent of the firmware amplitude ceiling.
    AudioPattern audio = AudioPattern::Pulse;
    uint8_t audioPreEnabled = 1;
    uint8_t audioPreMinutes = 5;
};

struct Settings {
    uint32_t version = kSettingsVersion;
    AlarmSettings alarm;
    int64_t handledThrough = 0;
    char ssid[33] = {};
    char password[65] = {};
    char ntp[254] = {};
    uint8_t displayEnabled = 0;
    uint8_t displayBrightness = 0;
};

bool validSettings(const Settings &settings);
bool validNtpHost(const char *host);
bool validWifiPassword(const char *password);
bool decodeSettings(const void *data, size_t size, Settings &settings);

struct StoredSettings {
    Settings settings;
    uint32_t checksum;
};
void encodeSettings(const Settings &settings, StoredSettings &record);
Settings resetWebSettings(const Settings &current, const Settings &defaults);
